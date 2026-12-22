"""The startup firmware picked over USB (config.startup), as the menu's Firmware page picks it: config.get
reports it at once, config.json's base has it once written, and nothing else changes now (the default, the content,
no job): the next boot does the rest. A firmware marked for deletion is refused, as knob 2 refuses it, with prepare
too. The firmware that ran can be deleted once another is the startup one: the plan switches first, then deletes
it. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import contextlib
import io
import json
import shutil
import struct
import time
import unittest
from unittest import mock

import pytest
import test_sim_firmware_delete as F
import test_sim_pack_import as I

from xy_forever import bounds, device_jobs, menu_log, native_json, transport
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host

SLOT = F.SLOT
STOP = xyf_host.KEYS['stop']
STOCK = 'opxy-121'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class Startup(I.PackSetup):
    seeded = F.FirmwareDelete.seeded

    def pick(self, entry, prepare=0):
        return self.dev.call(ids.STARTUP, struct.pack('<II', 1, prepare) + entry.encode() + b'\0')[0]

    def written(self, want):
        """config.json's base, once the device wrote it (its quiet moment)."""
        path = self.root / I.CONFIG
        deadline = time.monotonic() + bounds.WAIT_S
        while True:
            base = native_json.config_read(path.read_bytes())['desired']['base'] if path.exists() else None
            if base == want:
                return
            self.assertLess(time.monotonic(), deadline, (base, want))
            self.sim.advance(100)

    def untouched(self):
        """What a pick must leave as it is: the default's state slots and /yaffs2/content/."""
        files = sorted(self.root.glob('xy-forever/state-*.json')) + sorted((self.root / 'content').rglob('*'))
        return {p.relative_to(self.root).as_posix(): p.read_bytes() if p.is_file() else None for p in files}

    def test_saved_only_and_a_marked_firmware_refused(self):
        before = self.untouched()
        out = io.StringIO()
        with contextlib.redirect_stdout(out):  # xyf-host startup, as a developer picks it
            self.assertEqual(xyf_host.main(['--sim', self.sim.address, 'startup', SLOT]), 0)
        self.assertIn('startup: ok (%s starts the next time the OP-XY starts)' % SLOT, out.getvalue())
        self.dev = self.connect()  # the tool's own connection took the simulator's
        self.assertEqual(packs.saved(self.dev)[1]['base'], SLOT)  # at once
        self.written(SLOT)
        self.assertEqual(self.untouched(), before)
        self.assertEqual(
            [line for line in menu_log.live(self.dev)[3] if 'content switch' in line], []
        )  # its write only
        self.assertEqual(self.pick(STOCK), ids.S_OK)  # back
        self.written(STOCK)
        # marked for deletion: refused, as knob 2 refuses it; an id no entry has: not found
        self.assertEqual(self.change('delete', SLOT), ids.S_OK)
        marked = self.untouched()
        for prepare in (0, 1):  # prepared too, before anything is written
            self.assertEqual(self.pick(SLOT, prepare), ids.S_STATE)
            self.assertEqual(self.pick('conformance-missing', prepare), ids.S_NOT_FOUND)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)
        self.assertEqual(self.untouched(), marked)

    def test_xyf_host_get_waits_for_the_save_of_a_pick(self):
        """xyf-host get right after a startup pick, while the OP-XY's own job saves it (the clock held, A's answers
        50 ms late: a file command answers busy all along): the tool sends it again until the save ends, and copies
        the file."""
        self.sim.set('a_slow_ms', 50)
        self.addCleanup(self.sim.set, 'a_slow_ms', 0)
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        job = lambda: (self.held(lambda: device_jobs.job_status(self.dev))[1] or {}).get('job')
        before = job()
        self.assertEqual(self.held(lambda: self.pick(SLOT)), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while job() == before:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(20)
        remote, local = '/yaffs2/' + I.CONFIG, self.root.parent / 'config.json'
        self.assertEqual(self.held(lambda: self.dev.read_file(remote))[0], ids.S_BUSY)  # the save runs
        self.dev.t.close()  # the tool's connection takes the simulator's
        read = transport.TcpPort.read

        def stepped(port, timeout):  # as self.held, for the tool's own connection
            data = read(port, 0)
            if not data:
                self.sim.advance(1)
            return data

        with mock.patch.object(transport.TcpPort, 'read', stepped), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(xyf_host.main(['--sim', self.sim.address, 'get', remote, str(local)]), 0)
        self.assertEqual(local.read_bytes(), (self.root / I.CONFIG).read_bytes())
        self.assertEqual(native_json.config_read(local.read_bytes())['desired']['base'], SLOT)

    def test_a_marked_firmware_is_not_booted_once(self):
        """A firmware marked for deletion is refused for a boot once too (menu.converge mode 2; library.boot's
        sequence is the same), as for the startup: the plan would delete it before its boot. Nothing starts; it stays,
        marked."""
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        self.assertEqual(device_jobs.converge(self.dev, device_jobs.ONCE, SLOT)[0], ids.S_STATE)
        self.assertEqual(device_jobs.converge(self.dev, device_jobs.REPORT)[1]['state'], 0)  # no sequence
        self.assertTrue((self.root / 'xy-forever/firmware' / SLOT / 'os.ldr').exists())
        self.assertEqual(self.saved()[1], SLOT)

    def test_delete_startup_without_replacement_then_pick(self):
        self.assertEqual(self.pick(SLOT), ids.S_OK)
        self.written(SLOT)
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        deadline = time.monotonic() + bounds.WAIT_S
        while (code := device_jobs.converge(self.dev, device_jobs.SAVED)[0]) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(20)
        self.assertEqual(code, ids.S_OK)
        while (report := device_jobs.converge(self.dev, device_jobs.REPORT)[1]) is None or report['state'] == 1:
            self.assertLess(time.monotonic(), deadline, report)
            self.sim.advance(50)
        self.assertEqual(report['state'], 0, report)
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertEqual(json.loads((self.root / I.CONFIG).read_bytes())['desired']['base'], '')
        self.assertEqual(self.pick(STOCK), ids.S_OK)
        while json.loads((self.root / I.CONFIG).read_bytes())['desired']['base'] != STOCK:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)

    def test_a_startup_firmware_that_cannot_boot_is_named(self):
        """A plain power-on whose startup firmware fails its check opens the menu, and its line names the firmware as
        the menu does (its name and version), never by its library id."""
        image = self.root / 'xy-forever/firmware' / STOCK / 'os.ldr'
        data = bytearray(image.read_bytes())
        data[-1] ^= 0xFF  # its size stays, its CRC no longer matches its manifest
        image.write_bytes(bytes(data))
        self.dev.t.close()
        self.sim.control('power plain')
        self.sim.wait_listening(30.0)
        marker = 'menu (home): Startup '
        lines = lambda: [
            line.split(marker, 1)[1]
            for line in self.log_path.read_text(errors='replace').splitlines()
            if marker in line
        ]
        self.sim.until(lines, 'the menu line', 5000)
        # the simulator's seed names the entry "OP-XY 1.2.1" (a device's: "OP-XY"), then its version
        self.assertEqual(lines()[-1], 'OP-XY 1.2.1 1.2.1: size/CRC differ from manifest.json')


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class RanDeleted(I.PackSetup):
    """Development A is the default (it ran last); OP-XY 1.2.1 is picked and A marked for deletion."""

    pick, written = Startup.pick, Startup.written

    def seeded(self):
        F.FirmwareDelete.seeded(self)
        (self.root / 'xy-forever/state-a.json').write_bytes(sim.slot_text(SLOT, 1))

    @pytest.mark.gate  # a boot
    def test_the_firmware_that_ran_is_deleted_after_the_switch(self):
        """The plan saves 1.2.1 as the default first (its content is in place already: no install step), then deletes A
        and frees its space, and the OS starts."""
        self.assertEqual(self.pick(STOCK), ids.S_OK)
        self.written(STOCK)
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        self.assertEqual(
            self.boot(),
            [(1, 3, 'Saving settings'), (2, 3, 'Deleting Development A'), (3, 3, 'Freeing space')],
        )
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertFalse(self.blob.exists())
        self.assertEqual(self.saved()[1], None)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)

    def marked(self, armed=lambda: None):
        """1.2.1 picked, A marked; then menu.converge mode 1 with the clock held. Held, each request goes through
        self.held: B may be in a wait on device time when it comes, so it moves the clock until the reply."""
        self.assertEqual(self.pick(STOCK), ids.S_OK)
        self.written(STOCK)
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        armed()
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        deadline = time.monotonic() + bounds.WAIT_S
        while (code := self.held(lambda: device_jobs.converge(self.dev, 1))[0]) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)

    def ran_marked(self):
        """marked, until the plan saves the settings (the record, before A's delete)."""
        self.marked()
        deadline = time.monotonic() + bounds.WAIT_S
        while (f := self.status()) is None or f['plan_label'] != 'Saving settings':
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(1)

    def status(self):
        return self.held(lambda: device_jobs.job_status(self.dev))[1]

    def deleted_next(self, plan):
        """The next boot's plan deletes A as any marked firmware (no longer the default), then saves its mark cleared."""
        self.assertEqual(plan, [(1, 3, 'Deleting Development A'), (2, 3, 'Freeing space'), (3, 3, 'Saving settings')])
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertEqual(self.saved()[1], None)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)

    def test_a_stop_before_its_delete_keeps_its_mark(self):
        """STOP while the plan saves the settings: the switch is saved, A stays in the library still marked (the
        record kept its mark), and the next boot deletes it."""
        self.ran_marked()
        for pressed in (1, 0):
            self.assertEqual(self.held(lambda: self.dev.call(ids.KEY, struct.pack('<II', STOP, pressed)))[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while (f := self.held(lambda: device_jobs.converge(self.dev, 0))[1]) is None or f['state'] == 1:
            self.assertLess(time.monotonic(), deadline, f)
            self.sim.advance(20)
        self.assertNotEqual(f['state'], 3, f)  # the menu stays
        self.assertTrue((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertEqual(self.saved()[1], SLOT)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)
        self.sim.set('hold_clock', 0)
        self.deleted_next(self.boot())

    def test_a_cut_before_its_delete_keeps_its_mark(self):
        """The power cut once the settings are saved, before A's delete: the record kept A's mark, so the power-on's
        plan deletes it. The cut comes right after the plan's eighth rename, whatever the host's pace: the four the
        content's facts are put with, the record's two (config.json kept as config.json.old, the new one in its
        place), the save-time log's, then workspace-state.json's, the last of the step (A's delete renames next)."""
        self.marked(lambda: (self.sim.set('rename_fault_kind', 2), self.sim.set('rename_fault', 8)))
        deadline = time.monotonic() + bounds.WAIT_S
        while not self.sim.status()['cuts']:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(10)
        self.dev.t.close()
        self.sim.set('hold_clock', 0)
        self.assertTrue((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.assertEqual(self.saved()[1], SLOT)
        self.deleted_next(self.boot())

    def slots(self, root=None):
        """The state slots on the disk that read whole: (sequence, default, file), the oldest first."""
        read = [
            (native_json.parse_state_slot(p.read_bytes()), p)
            for p in (root or self.root).glob('xy-forever/state-*.json')
        ]
        return sorted((slot['seq'], slot['default'], path) for slot, path in read if slot)

    @pytest.mark.gate  # a boot for each case
    def test_the_firmware_that_ran_stays_unless_the_new_default_is_confirmed(self):
        """Kept: the firmware that ran is deleted only once A's own scan has the new default, able to boot. While the
        plan saves the settings, 1.2.1's image goes missing or the write window's close fails: the plan stops, A stays,
        and once that is put right the next plan ends it."""
        image = self.root / 'xy-forever/firmware' / STOCK / 'os.ldr'
        aside = self.root.parent / 'os.ldr'
        cases = {
            'image gone': (lambda: image.rename(aside), lambda: aside.rename(image)),
            'close fails': (lambda: self.sim.set('fail_unmount', 1), lambda: self.sim.set('fail_unmount', 0)),
        }
        seed = self.root.parent / 'seed'
        shutil.copytree(self.root, seed, symlinks=True)
        for name, (fault, mend) in cases.items():
            with self.subTest(name):
                self.again(seed)
                self.ran_marked()
                fault()
                deadline = time.monotonic() + bounds.WAIT_S
                while (f := self.held(lambda: device_jobs.converge(self.dev, 0))[1]) is None or f['state'] == 1:
                    self.assertLess(time.monotonic(), deadline, f)
                    self.sim.advance(20)
                mend()
                self.assertEqual(f['state'], 2, f)
                self.assertTrue((self.root / 'xy-forever/firmware' / SLOT / 'os.ldr').exists())
                self.assertEqual(self.saved()[1], SLOT)
                self.sim.set('hold_clock', 0)
                self.dev.t.close()  # after a failed close A's storage answers again from the next power-on
                self.sim.control('power play')
                self.menu()
                self.boot()
                self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
                self.assertEqual(self.slots()[-1][1], STOCK)

    def again(self, seed):
        """The disk as seed, from a power-on holding PLAY."""
        self.sim.set('cut_after', 0)
        self.sim.set('cut_off', 1)
        self.dev.t.close()
        self.sim.control('cut')
        shutil.rmtree(self.root)
        shutil.copytree(seed, self.root, symlinks=True)
        self.sim.control('power play')
        self.menu()

    def menu(self):
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.sim.settle()  # its own menu log write is in

    @pytest.mark.sweep  # a serial chain of simulator restarts
    def test_a_cut_after_each_odd_operation_of_a_plan_that_deletes(self):
        self.cut_after_each(1)

    @pytest.mark.sweep  # as above
    def test_a_cut_after_each_even_operation_of_a_plan_that_deletes(self):
        self.cut_after_each(2)

    def cut_after_each(self, first):
        """A power cut after every second storage operation, by its number from first on, of a plan that turns a pack
        off, makes 1.2.1 the default and deletes the firmware that ran, on to the menu log's last line. At each cut the
        default's image is there, and the firmware that ran is touched only once another is the default. Then the next
        plan ends it all. So it does from a state slot cut short."""
        ran = self.root / 'xy-forever/state-a.json'

        def default(entry, sequence):
            ran.write_bytes(sim.slot_text(entry, sequence))
            self.dev.t.close()
            self.sim.control('power play')
            self.menu()

        default(STOCK, 2)  # the pack imported by 1.2.1 (A's content set would have to be switched first)
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        self.boot()
        default(SLOT, 9)
        self.save('disable', 'fixture', ('', None))
        self.assertEqual(self.pick(STOCK), ids.S_OK)
        self.written(STOCK)
        self.save('delete', SLOT, ('', SLOT))
        self.sim.settle()
        seed, torn = self.root.parent / 'seed', self.root.parent / 'torn'
        shutil.copytree(self.root, seed, symlinks=True)
        firmware = self.root / 'xy-forever/firmware'
        whole = sorted(p.relative_to(firmware / SLOT) for p in (firmware / SLOT).rglob('*'))
        running = lambda: set(map(self.sim.status().get, 'ab')) == {'os'}
        for at in range(first, 1000, 2):
            self.again(seed)
            cuts = self.sim.status()['cuts']
            self.sim.set('cut_after', at)
            with contextlib.suppress(OSError):  # an early cut may take its answer
                self.plan()
            self.sim.until(lambda: self.sim.status()['cuts'] > cuts or running(), 'the cut or the OS', 60000)
            if self.sim.status()['cuts'] == cuts:
                break
            default = self.slots()[-1][1]
            self.assertTrue((firmware / default / 'os.ldr').exists(), at)
            if default == SLOT:
                left = sorted(p.relative_to(firmware / SLOT) for p in (firmware / SLOT).rglob('*'))
                self.assertEqual(left, whole, at)
            elif not torn.exists():
                shutil.copytree(self.root, torn, symlinks=True)
                slot = self.slots(torn)[-1][2]
                slot.write_bytes(slot.read_bytes()[: slot.stat().st_size // 2])
                self.assertEqual(self.slots(torn)[-1][1], SLOT)
            self.dev.t.close()
            self.sim.control('power play')
            self.menu()
            self.ended(at)
        self.assertGreater(at, 40)  # every step was cut
        self.again(torn)
        self.ended('torn')

    def plan(self):
        while (code := device_jobs.converge(self.dev, 1)[0]) == ids.S_BUSY:
            self.sim.advance(20)
        self.assertEqual(code, ids.S_OK)

    def ended(self, at):
        """The next plan ends in the OS, everything asked for done."""
        self.plan()
        self.sim.until(lambda: set(map(self.sim.status().get, 'ab')) == {'os'}, 'the OS after %s' % at, 60000)
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists(), at)
        self.assertFalse(self.live.exists(), at)
        self.assertEqual((self.slots()[-1][1], self.saved()), (STOCK, ('', None)), at)
