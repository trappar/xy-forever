"""Offline Bluetooth recovery sweep. Uses only a disposable board, never a serial port.

uv run python scripts/dev/ble_sweep.py [--official] [--adapter] [--owner]
uv run python scripts/dev/ble_sweep.py --packages
uv run python scripts/dev/ble_sweep.py --durability [--owner]
"""

import argparse
import hashlib
import os
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

import xyf_hosttest

from xyf_dev import paths, sim

OFFICIAL = paths.DECRYPTED / 'opxy_firmware_1_2_5/firmware/ble/bin/ble.bin'
SHA256 = '5a713c93a5e5ccd1af4ceb5e21d8cfd2a1f37cf6d9b197da96f70f62234052fe'


def from_menu(board, cut):
    """A fresh owner approval via the buttons, without a BLE control command."""

    def press(key, hold=100):
        for down in (1, 0):
            if not board.control(f'realkey {key} {down}')['ok']:
                raise RuntimeError(f'key {key} refused')
            board.advance(hold if down else 150)

    if not board.control('power play')['ok']:
        raise RuntimeError('cannot start at the menu')
    board.advance(8000)
    for clicks in (4, 0, 4, 2, 0):
        if clicks:
            board.control(f'knob 1 2 {clicks}')
            board.advance(200)
        else:
            press(10)
    press(7)
    board.set('ble_cut', cut)
    press(7, 1550)


def packages():
    """From an intact official .tfw, through normal startup, to both kinds of menu confirmation."""
    fields = sim.otp_fields()
    if not fields:
        raise RuntimeError('private simulator fixtures unavailable')
    for release in ('1_2_5', '1_2_6'):
        source = paths.FIRMWARE / 'official' / f'opxy_firmware_{release}.tfw'
        with TemporaryDirectory(prefix='xyf-ble-import-') as tmp:
            folder = Path(tmp)
            root = sim.seed(folder / 'yaffs2')
            base = root / 'xy-forever'
            inbox = base / 'inbox'
            inbox.mkdir(exist_ok=True)
            upload = inbox / 'official.tfw'
            shutil.copyfile(source, upload)
            log = folder / 'board.log'
            chip = folder / 'bootpart.ble-chip'
            job = base / 'bluetooth.job'
            with sim.Simulator(root, folder / 'bootpart', otp=fields, log=log, deadline_s=600, play=False) as board:
                board.until(lambda: board.status()['b'] == 'os', 'factory import and boot', 1200000, 3000)
                image = (base / 'bluetooth-102.bin').read_bytes()
                if upload.exists() or len(image) != 244816 or hashlib.sha256(image).hexdigest() != SHA256:
                    raise RuntimeError('firmware import failed to stage the pinned application')
                if chip.exists() or job.exists():
                    raise RuntimeError('an import started an update')
                board.set('ble_trial', 1)
                from_menu(board, 0)
                board.advance(12000)
                if 'Rehearsal passed, chip unchanged' not in log.read_text(errors='replace'):
                    raise RuntimeError('transfer rehearsal did not complete')
                if chip.exists() or job.exists() or (base / 'bluetooth.trial').exists():
                    raise RuntimeError('a rehearsal touched the chip or left a job')
                board.set('ble_trial', 0)
                from_menu(board, 0)
                board.advance(12000)
                result = board.control('ble status')
                if (
                    result['result'] != 2
                    or result['chunks'] != 988
                    or result['marker']
                    or board.status()['boot_writes']
                ):
                    raise RuntimeError(f'owner update failed: {result}')
                if chip.read_bytes()[16 : 16 + len(image)] != image or job.read_bytes()[4:6] != bytes((2, 3)):
                    raise RuntimeError('wrong simulated application or missing receipt')
            print(f'{source.name} passed import, transfer rehearsal and simulated update', flush=True)


def sweep(folder, official, cuts, adapter=False, owner=False):
    root = folder / 'yaffs2'
    partition = folder / 'bootpart'
    ticket = folder / ('bootpart.ble-compared' if owner else 'bootpart.ble-job')
    backup = folder / 'bootpart.ble-original'
    job = root / 'xy-forever/bluetooth.job' if adapter else ticket
    command = (
        ('ble staged' if official else 'ble adapter') if adapter else ('ble official' if official else 'ble update')
    )
    chip = folder / 'bootpart.ble-chip'
    sim.seed(root)
    if official:
        data = OFFICIAL.read_bytes()
        if hashlib.sha256(data).hexdigest() != SHA256:
            raise ValueError('wrong Bluetooth application')
        target = root / 'xy-forever/bluetooth-102.bin' if owner else folder / 'bootpart.ble-input'
        target.write_bytes(data)
    else:
        data = bytes((i * 37 + (i >> 8)) & 255 for i in range(244816))
    reviewed = []
    with sim.Simulator(root, partition, log=folder / 'board.log', deadline_s=600, ble_harness=not owner) as board:
        board.advance(3000)
        for idx, cut in enumerate(cuts, 1):
            # The board is idle at the menu. Reset the simulated chip and job files
            # between independent cases, never between the fault and the recovery.
            job.unlink(missing_ok=True)
            if adapter:
                ticket.unlink(missing_ok=True)
                backup.unlink(missing_ok=True)
                (folder / 'bootpart.ble-card').unlink(missing_ok=True)
            chip.unlink(missing_ok=True)
            if owner:
                from_menu(board, cut)
            else:
                board.set('ble_cut', cut)
                if not board.control(command)['ok']:
                    raise RuntimeError(f'cut {cut}: board not ready')
            board.advance(12000 if adapter else 4000)
            result = board.control('ble status')
            state = board.status()
            if (
                state['cuts'] != idx
                or not state['listening']
                or (not owner and result['marker'])
                or state['boot_writes']
            ):
                raise RuntimeError(f'cut {cut}: missing reset, marker or boot write: {state}, {result}')
            # The normal owner flow starts 1.0.1 to take the identity before the first write.
            if cut in (-1, -2) or (owner and cut in (-14, -15)):
                if result['result'] or job.exists() or chip.read_bytes()[8] != 1:
                    raise RuntimeError('write before journal publication')
                continue
            if owner:
                if result['prepares'] or result['chunks'] or result['exits']:
                    raise RuntimeError(f'cut {cut}: unsolicited write or launch')
                if result['result'] == 10 and cut in (-10, -11, -22, -23):
                    # A torn version may be a newer application. No automatic or requested transition.
                    if ticket.exists():
                        raise RuntimeError('ambiguous state reported complete')
                    reviewed.append(cut)
                    continue
                if result['result'] in (16, 18):
                    launch = result['result'] == 18
                    from_menu(board, 0)  # a fresh decision after the interrupted one
                    board.advance(12000)
                    result = board.control('ble status')
                    if result['result'] != 2 or result['prepares'] != int(not launch):
                        raise RuntimeError(f'cut {cut}: fresh decision did not recover: {result}')
                elif result['result'] != 0:
                    raise RuntimeError(f'cut {cut}: unexpected state: {result}')
                if not backup.is_file():
                    raise RuntimeError('missing backup')
            if (
                result['result'] not in (0, 2)
                or job.stat().st_size != (96 if owner else 64)
                or (adapter and ticket.read_bytes() != job.read_bytes())
                or (owner and (job.read_bytes()[4] != 2 or job.read_bytes()[6] != 1 or b'serial:' in job.read_bytes()))
                or job.read_bytes()[5] != 3
                or chip.read_bytes()[16 : 16 + len(data)] != data
            ):
                raise RuntimeError(f'cut {cut}: incomplete recovery: {result}')
        if not board.control('power plain')['ok']:
            raise RuntimeError('plain power-on refused')
        board.advance(5000)
        if not all(board.status()[cpu] == 'os' for cpu in ('a', 'b')):
            raise RuntimeError('boot still blocked after successful recovery')
    return len(cuts), reviewed


def durability(owner, parts):
    """Each store boundary as both a power cut and a failed operation, plus every card protocol fault."""
    cases = [
        (name, 100 * phase + step)
        for phase in ((1, 4, 3) if owner else (1, 3))
        for step in range(1, 13)
        for name in ('ble_store_cut', 'ble_store_fail')
    ]
    cases.extend(('ble_flush_fault', n) for n in range(1, 8))
    binary = sim.build()

    def one(case):
        name, value = case
        with TemporaryDirectory(prefix='xyf-ble-storage-') as tmp:
            folder = Path(tmp)
            root = sim.seed(folder / 'yaffs2')
            base = root / 'xy-forever'
            if owner:
                shutil.copyfile(OFFICIAL, base / 'bluetooth-102.bin')
            with sim.Simulator(
                root, folder / 'bootpart', binary=binary, log=folder / 'board.log', ble_harness=not owner
            ) as board:
                board.advance(3000)
                board.set(name, value)
                if owner:
                    from_menu(board, 0)
                elif not board.control('ble adapter')['ok']:
                    raise RuntimeError(f'{case}: no adapter')
                board.advance(15000)
                if name != 'ble_store_cut':
                    failed = board.control('ble status')
                    if failed['result'] != 3 or not failed['uncertain'] or (value < 200 and failed['prepares']):
                        raise RuntimeError(f'{case}: error was not latched: {failed}')
                    board.set(name, 0)
                    board.control('power play')
                    board.advance(15000)
                elif board.status()['cuts'] != 1:
                    raise RuntimeError(f'{case}: cut missed')
                result = board.control('ble status')
                if owner:
                    if result['prepares'] or result['chunks'] or result['exits']:
                        raise RuntimeError(f'{case}: automatic erase or launch')
                    receipt = 308 <= value <= 310
                    expected = (
                        0 if receipt else 18 if value >= 300 else 16 if value in (106, 107, 108, 109, 110, 112) else 3
                    )
                    if result['result'] != expected or not board.status()['listening'] or board.status()['boot_writes']:
                        raise RuntimeError(f'{case}: unexpected owner recovery: {result}')
                    if not receipt:
                        from_menu(board, 0)
                        board.advance(12000)
                        result = board.control('ble status')
                        if result['result'] != 2 or result['prepares'] != int(expected != 18):
                            raise RuntimeError(f'{case}: fresh decision failed: {result}')
                    job = (base / 'bluetooth.job').read_bytes()
                    if (
                        len(job) != 96
                        or job[5:7] != bytes((3, 1))
                        or job != (folder / 'bootpart.ble-compared').read_bytes()
                    ):
                        raise RuntimeError(f'{case}: invalid verified identity evidence')
                    return
                first = value < 200
                issued = 8 <= value % 100 <= 10
                blocked = first and not issued
                expected = 3 if blocked else 0 if 300 < value < 400 and issued else 2
                if result['result'] != expected or result['prepares'] != int(first and issued):
                    raise RuntimeError(f'{case}: unexpected recovery: {result}')
                if not board.status()['listening'] or board.status()['boot_writes']:
                    raise RuntimeError(f'{case}: boot interlock failed')
                if not blocked:
                    receipt = (base / 'bluetooth.job').read_bytes()
                    grant = (folder / 'bootpart.ble-job').read_bytes()
                    if len(receipt) != 64 or grant[:64] != receipt or receipt[5] != 3 or receipt[6] != 1 + int(first):
                        raise RuntimeError(f'{case}: invalid completion')

    with ThreadPoolExecutor(parts) as pool:
        list(pool.map(one, cases))
    print(f'{len(cases)} storage interruption and card failure scenarios passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--official', action='store_true', help='use the private stock 1.2.5 application')
    parser.add_argument('--adapter', action='store_true', help='use both processors for journal and UART')
    parser.add_argument('--owner', action='store_true', help='confirm the pinned update in the simulated menu')
    parser.add_argument(
        '--packages', action='store_true', help='run both complete private firmware imports and menu flows'
    )
    parser.add_argument('--durability', action='store_true', help='journal publication, recovery and card faults')
    args = parser.parse_args()
    if args.packages:
        return packages()
    if args.owner:
        args.official = args.adapter = True
    tool = str(xyf_hosttest.program('ble_cuts'))
    image = [str(OFFICIAL)] if args.official else []
    cuts = [*range(-1, -24, -1), *range(1, 989)]
    if args.adapter:
        # POSIX journal boundaries belong to the sidecar sweep. The two-volume publication gap
        # intentionally blocks automatic retry and has its own test.
        cuts = [cut for cut in cuts if cut not in (-1, -2, -3, -16, -17, -18)]
    parts = max(2, min(8, (os.cpu_count() or 2) - 2))

    if args.durability:
        return durability(args.owner, parts)

    def native(part):
        subprocess.run(
            [tool, '--all', str(part), str(parts), *image], check=True, timeout=600, stdout=subprocess.DEVNULL
        )

    def board(part):
        with TemporaryDirectory(prefix='xyf-ble-') as tmp:
            return sweep(Path(tmp), args.official, cuts[part::parts], args.adapter, args.owner)

    with ThreadPoolExecutor(parts) as pool:
        if not args.adapter:
            list(pool.map(native, range(parts)))
            print('every cut of the model passed', flush=True)
        totals = list(pool.map(board, range(parts)))
        review = sorted(cut for _, stopped in totals for cut in stopped)
        print(f'{sum(n for n, _ in totals)} board cuts passed, every board booted after its last clean recovery')
        if review:
            print('Ambiguous versions held for review at cuts', review)


if __name__ == '__main__':
    main()
