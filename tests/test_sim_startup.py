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
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import pytest
import test_sim_firmware_delete as F
import test_sim_pack_import as I

from xy_forever import device_jobs, menu_log, native_json, transport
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
        base = lambda: path.exists() and native_json.config_read(path.read_bytes())['desired']['base']
        self.until(lambda: base() == want, 'base %s written' % want, 100)

    def untouched(self):
        """What a pick must leave as it is: the default's state slots and /yaffs2/content/."""
        files = sorted(self.root.glob('xy-forever/state-*.json')) + sorted((self.root / 'content').rglob('*'))
        return {p.relative_to(self.root).as_posix(): p.read_bytes() if p.is_file() else None for p in files}

    def test_saved_only_and_a_marked_firmware_refused(self):
        self.assertNotIn("1.2.1's content is checked", self.log_path.read_text(errors='replace'))  # sim.seed's own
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
        self.until(lambda: job() != before, 'the save')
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
        self.assertEqual(self.taken(lambda: device_jobs.converge(self.dev, device_jobs.SAVED)[0]), ids.S_OK)
        report = self.plan_ended()
        self.assertEqual(report['state'], 0, report)
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertEqual(json.loads((self.root / I.CONFIG).read_bytes())['desired']['base'], '')
        self.sim.settle()  # home shows the plan's end: m4 on the row from before it boots nothing and says nothing
        ended = lambda: self.lines('menu: plan ended, the menu stays: ')
        before = len(ended())
        refused = lambda: self.lines('menu: line: Choose a startup firmware.')
        self.press(F.M4)
        self.until(refused, 'm4 with no startup firmware', 100)
        self.assertEqual(len(ended()), before)
        # a plain power-on opens the menu and says why
        before = len(ended())
        self.dev.t.close()
        self.sim.control('power plain')
        self.sim.wait_listening(30.0)
        self.until(lambda: len(ended()) > before, 'the plain power-on', 100)
        self.assertEqual(ended()[-1], 'Choose a startup firmware.')
        # a later start, nothing left to apply: home's row asks for one, m4 boots nothing, knob 2 picks there
        # workspaces off: else m4 has the workspace to swap first
        (self.root / 'xy-forever/settings.json').write_bytes(sim.settings_text(confirm=False, workspaces=False))
        self.menu_again()
        row = lambda: self.lines('menu: home row: ')[-1].split(';')[0]
        self.assertEqual(row(), 'choose a firmware pending=0')
        self.press(F.M4)
        self.until(refused, 'm4 with nothing to apply', 100)
        self.press(xyf_host.KEYS['knob2+'])
        self.written(STOCK)

    def test_a_knob_turned_under_the_usb_question_changes_nothing(self):
        """While the question shows, knob 2 (on Home: the startup firmware) and knob 1 move nothing on the page it
        covers; once it is answered they do."""
        self.dev.t.close()
        self.sim.stop()
        (self.root / 'xy-forever/settings.json').write_bytes(sim.settings_text(confirm=True, workspaces=False))
        self.sim.ask = True
        self.sim.start()
        self.dev = self.connect()
        picked = lambda: self.lines('frame: home firmware ')[-1]
        real = lambda key: [self.sim.control('realkey %d %d' % (key, down)) for down in (1, 0)]
        before, row = picked(), self.lines('menu: screen 0')[-1:]
        self.assertEqual(self.dev.once(ids.JOB_STATUS, struct.pack('<I', 0))[0], ids.S_WAITING)
        for knob in 'knob 2 2', 'knob 1 2':
            self.assertTrue(self.sim.control(knob).get('ok'))
            self.sim.advance(300)
        self.until(lambda: self.lines('trust: its keys count'), 'the question read', 5)
        real(F.M4)
        self.until(lambda: self.lines('trust: answer allowed'), 'the answer', 5)
        self.sim.advance(3000)
        self.assertEqual((picked(), self.lines('menu: screen 0')[-1:]), (before, row))
        self.sim.control('knob 2 2')
        self.until(lambda: picked() != before, 'the other firmware', 5)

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
        lines = lambda: [line for line in self.lines('menu (home): ') if "can't start" in line]
        self.sim.until(lines, 'the menu line', 5000)
        # the simulator's seed names the entry "OP-XY 1.2.1" (a device's: "OP-XY"), then its version
        self.assertEqual(lines()[-1], "OP-XY 1.2.1 1.2.1 can't start: its file is damaged")


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class PreparedDisk(unittest.TestCase):
    def test_it_is_what_the_menus_first_start_makes(self):
        """sim.seed's disk with the content list, which most simulator tests start from, against a plain one after
        a start: the same files and folders, same bytes (the menu's log aside)."""

        def disk(root):
            paths = sorted(p for p in root.rglob('*') if p.parent.name != 'log')
            return {
                p.relative_to(root).as_posix(): sim.sha256_hex(p.read_bytes()) if p.is_file() else None for p in paths
            }

        with tempfile.TemporaryDirectory() as folder:
            prepared, root = sim.seed(Path(folder) / 'prepared'), sim.seed(Path(folder) / 'plain', listed=False)
            self.assertNotEqual(disk(prepared), disk(root))
            log = Path(folder) / 'log.txt'
            board = sim.Simulator(root, Path(folder) / 'bootpart.bin', log=log).start()
            self.addCleanup(board.stop)
            board.until(lambda: "1.2.1's content is checked" in log.read_text(errors='replace'))
            board.settle()
            board.stop()
            self.assertEqual(disk(prepared), disk(root))


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class RanDeleted(I.PackSetup):
    """Development A is the default (it ran last); OP-XY 1.2.1 is picked and A marked for deletion."""

    pick, written = Startup.pick, Startup.written
    content_listed = False  # its cut counts the list's renames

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
        """1.2.1 picked, A marked; then m4 on home (the boot) with the clock held."""
        self.assertEqual(self.pick(STOCK), ids.S_OK)
        self.written(STOCK)
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        armed()
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.real_press(xyf_host.KEYS['m4'])

    def real_press(self, key):
        """The key itself, no USB request: one moves the clock (self.held), on a slow host past the settings step, a few
        ms long."""
        for pressed in 1, 0:
            self.assertTrue(self.sim.control('realkey %d %d' % (key, pressed)).get('ok'))

    def ran_marked(self):
        """marked, until the plan saves the settings (the record, before A's delete), seen in the simulator's log."""
        shown = lambda: len(self.lines(' title=Saving settings'))
        before = shown()
        self.marked()
        self.until(lambda: shown() > before, 'the settings step', 1)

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
        self.real_press(STOP)
        f = self.plan_ended()
        self.assertNotEqual(f['state'], 3, f)  # the menu stays
        self.assertTrue((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertEqual(self.saved()[1], SLOT)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)
        self.sim.set('hold_clock', 0)
        self.deleted_next(self.boot())

    def test_a_cut_before_its_delete_keeps_its_mark(self):
        """The power cut once the settings are saved, before A's delete: the record kept A's mark, so the power-on's
        plan deletes it. The cut comes right after the plan's seventh rename, whatever the host's pace: the four the
        content's facts are put with, the record's, the save-time log's, then workspace-state.json's, the last of the
        step (A's delete renames next)."""
        self.marked(lambda: (self.sim.set('rename_fault_kind', 2), self.sim.set('rename_fault', 7)))
        self.until(lambda: self.sim.status()['cuts'], 'the cut', 10)
        self.dev.t.close()
        self.sim.set('hold_clock', 0)
        self.assertTrue((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.reconnect()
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
                f = self.plan_ended()
                mend()
                self.assertEqual(f['state'], 2, f)
                self.assertTrue((self.root / 'xy-forever/firmware' / SLOT / 'os.ldr').exists())
                self.assertEqual(self.saved()[1], SLOT)
                self.sim.set('hold_clock', 0)
                self.dev.t.close()  # after a failed close A's storage answers again from the next power-on
                self.menu_again()
                self.boot()
                self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
                self.assertEqual(self.slots()[-1][1], STOCK)

    def again(self, seed):
        """The disk as seed, from a power-on holding PLAY."""
        self.dev.t.close()
        self.sim.stop()
        shutil.rmtree(self.root)
        shutil.copytree(seed, self.root, symlinks=True)
        self.sim.start()
        self.reconnect()
        self.sim.settle()  # its own menu log write is in
