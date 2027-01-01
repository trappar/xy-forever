"""Offline Bluetooth recovery sweep. Uses only a disposable board, never a serial port.

uv run python scripts/dev/ble_sweep.py [--official] [--adapter] [--owner]
"""

import argparse
import hashlib
import os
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


def sweep(folder, official, cuts, adapter=False, owner=False):
    root = folder / 'yaffs2'
    partition = folder / 'bootpart'
    ticket = folder / ('bootpart.ble-owner' if owner else 'bootpart.ble-job')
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
    with sim.Simulator(root, partition, log=folder / 'board.log', deadline_s=600) as board:
        board.advance(3000)
        for idx, cut in enumerate(cuts, 1):
            # The board is idle at the menu. Reset only the two simulated persistent objects
            # between independent cases, never between the fault and the recovery.
            job.unlink(missing_ok=True)
            if adapter:
                ticket.unlink(missing_ok=True)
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
            if state['cuts'] != idx or not state['listening'] or result['marker'] or state['boot_writes']:
                raise RuntimeError(f'cut {cut}: missing reset, marker or boot write: {state}, {result}')
            # The normal owner flow starts 1.0.1 to take the identity before the first write.
            if cut in (-1, -2) or (owner and cut in (-14, -15)):
                if result['result'] or job.exists() or chip.read_bytes()[8] != 1:
                    raise RuntimeError('write before journal publication')
            elif (
                result['result'] not in (0, 2)
                or job.stat().st_size != 64
                or (adapter and ticket.read_bytes()[:64] != job.read_bytes())
                or (owner and (job.read_bytes()[4] != 2 or b'sw_version:1.0.1+0;' not in ticket.read_bytes()[64:]))
                or job.read_bytes()[5] != 3
                or chip.read_bytes()[16 : 16 + len(data)] != data
            ):
                raise RuntimeError(f'cut {cut}: incomplete recovery: {result}')
        if not board.control('power plain')['ok']:
            raise RuntimeError('plain power-on refused')
        board.advance(5000)
        if not all(board.status()[cpu] == 'os' for cpu in ('a', 'b')):
            raise RuntimeError('boot still blocked after successful recovery')
    return len(cuts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--official', action='store_true', help='use the private stock 1.2.5 application')
    parser.add_argument('--adapter', action='store_true', help='use both processors for journal and UART')
    parser.add_argument('--owner', action='store_true', help='confirm the pinned update in the simulated menu')
    args = parser.parse_args()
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
        print(f'{sum(pool.map(board, range(parts)))} board cuts passed, and every board booted')


if __name__ == '__main__':
    main()
