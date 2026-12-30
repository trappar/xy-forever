"""In the simulator: the workspaces XY Forever up to 0.7 set aside for each firmware become ordinary projects at the
first start (usb_menu_parked.cpp), whatever its record says and wherever a cut left them. No device access."""

import tempfile
import unittest
from pathlib import Path

import pytest
import test_sim_pack_import as I
import test_simulator as S
from sim_base import Driver

from xy_forever import host_write, native_json
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document
from xyf_dev import sim

MINE, GONE, BASE = 'mine', 'gone', 'opxy-121'
LIVE, USER, ROOT = '/fat32/projects', '/fat32/projects/user', '/fat32/xy-forever'
PARKED = ROOT + '/workspaces'
STOCK = 'OP-XY 1-2-1 1-2-1'  # the seed's name has the version in it; the OS's file transfer hides a name with a dot
ENDS = ('.xy', '.oxy', '@players.oxy')


def a_set(who):
    return {end: ('%s%s' % (who, end)).encode() for end in ENDS}


@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class Parked(Driver, unittest.TestCase):
    connect = S.SimulatorTest.connect

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xyf-parked-')
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name)
        self.root = sim.seed(path / 'yaffs2')
        self.record = self.root / 'xy-forever/workspace-state.json'
        self.fat_image = path / 'bootpart.bin.fat32'
        image = sim.STOCK_OS.read_bytes()
        entry = self.root / 'xy-forever/firmware' / MINE
        entry.mkdir(parents=True)
        (entry / 'os.ldr').write_bytes(image)
        (entry / 'manifest.json').write_bytes(firmware_document('My: build', '', 'custom', image))
        self.sim = sim.Simulator(self.root, path / 'bootpart.bin', otp=I.OTP, log=path / 'sim.log').start()
        self.addCleanup(self.sim.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])
        self.dev = self.connect()
        self.sim.settle()

    def put(self, base, files):
        """The files base + end on /fat32: {end: bytes}, the others absent."""
        for end in ENDS:
            if end in files:
                self.assertEqual(host_write.write_stream(self.dev, base + end, files[end])[0], ids.S_OK)
            else:
                self.assertIn(self.dev.change(ids.DELETE_FILE, base + end)[0], (ids.S_OK, ids.S_NOT_FOUND))

    def files(self, base):
        read = {end: self.dev.read_file(base + end) for end in ENDS}
        return {end: data for end, (code, data) in read.items() if code == ids.S_OK}

    def names(self, path):
        code, entries = self.dev.list_dir(path)
        return None if code == ids.S_NOT_FOUND else sorted(name.decode() for _, _, name in entries)

    def left_by_07(self, **fields):
        self.record.write_bytes(native_json.record('xy-forever.workspace-state', fields))

    def power_plain(self):
        self.dev.t.close()
        self.sim.control('power plain')
        self.os_runs()

    def doubts(self):
        return self.lines('menu: power-on converge: doubt ')

    def rescued(self):
        self.until(lambda: not self.record.exists(), 'the parked workspaces saved')
        self.sim.settle()
        self.assertIsNone(self.names(ROOT))

    def test_a_plain_power_on_saves_them_as_projects_once(self):
        self.power_plain()  # the start-up check has its fingerprint
        self.menu_again()
        live, mine, gone, own = a_set('live'), a_set('mine'), {'.xy': b'gone'}, {'.xy': b'my own project'}
        self.put(LIVE + '/workspace', live)
        self.put(f'{PARKED}/{MINE}/workspace', mine)
        self.put(f'{PARKED}/{GONE}/workspace', gone)  # its firmware was deleted: by its id
        self.put(USER + '/My- build workspace', own)
        self.assertEqual(host_write.write_stream(self.dev, USER + '/gone workspace.openxy', b'own')[0], ids.S_OK)
        self.left_by_07(state='active', entry=BASE)
        doubts = len(self.doubts())
        self.power_plain()
        self.assertEqual([int(d) for d in self.doubts()[doubts:]], [512])
        self.assertFalse(self.record.exists())
        self.power_plain()  # nothing left to do: the OS at once
        self.assertEqual(len(self.doubts()), doubts + 1)
        self.menu_again()
        self.rescued()
        self.assertEqual(self.files(LIVE + '/workspace'), live)  # whatever the firmware
        self.assertEqual(self.files(USER + '/My- build workspace'), own)
        self.assertEqual(self.files(USER + '/My- build workspace 1'), mine)
        self.assertEqual(self.files(USER + '/gone workspace 1'), gone)

    @pytest.mark.gate  # a menu start for each case
    def test_a_swap_cut_anywhere_ends_live_or_named(self):
        """From MINE to BASE, cut after each rename of either half: the set that was live or becoming so is live."""
        mine, base = a_set('mine'), a_set('base')
        for phase in ('parking', 'restoring'):
            for done in range(len(ENDS) + 1):
                with self.subTest(phase=phase, done=done):
                    part = lambda files, ends: {end: files[end] for end in ends}
                    moved, left = ENDS[:done], ENDS[done:]
                    parking = phase == 'parking'
                    self.put(LIVE + '/workspace', part(mine, left) if parking else part(base, moved))
                    self.put(f'{PARKED}/{MINE}/workspace', part(mine, moved) if parking else mine)
                    self.put(f'{PARKED}/{BASE}/workspace', base if parking else part(base, left))
                    for name in ('My- build', STOCK):
                        self.put(f'{USER}/{name} workspace', {})
                    self.left_by_07(state=phase, **{'from': MINE, 'to': BASE})
                    self.menu_again()
                    self.rescued()
                    now, other, name = (mine, base, STOCK) if parking else (base, mine, 'My- build')
                    self.assertEqual(self.files(LIVE + '/workspace'), now)
                    self.assertEqual(self.files(f'{USER}/{name} workspace'), other)

    @pytest.mark.gate  # a menu start for each case
    def test_a_cut_of_its_own_is_finished_at_the_next_start(self):
        """The power cut after each storage operation of the start that saves them, the one before it cut mid-swap."""
        mine, base = a_set('mine'), a_set('base')
        for at in range(1, 100):
            with self.subTest(cut_after=at):
                self.put(LIVE + '/workspace', {'.xy': base['.xy']})
                self.put(f'{PARKED}/{MINE}/workspace', mine)
                self.put(f'{PARKED}/{BASE}/workspace', {end: base[end] for end in ENDS[1:]})
                self.put(USER + '/My- build workspace', {})
                self.left_by_07(state='restoring', **{'from': MINE, 'to': BASE})
                cuts = self.sim.status()['cuts']
                self.sim.set('cut_after', at)
                self.dev.t.close()
                self.sim.control('power play')
                self.until(lambda: self.sim.status()['cuts'] > cuts or not self.record.exists(), 'the cut or the end')
                cut = self.sim.status()['cuts'] > cuts
                self.sim.set('cut_after', 0)
                self.menu_again()
                self.rescued()
                self.assertEqual(self.files(LIVE + '/workspace'), base)
                self.assertEqual(self.files(USER + '/My- build workspace'), mine)
                self.assertEqual(self.files(USER + '/My- build workspace 1'), {})
            if not cut:
                break
        self.assertGreater(at, 10)

    @pytest.mark.gate  # two starts
    def test_storage_that_cannot_be_read_keeps_them_and_boots(self):
        self.fat_image.write_bytes(b'\x00' * 4096)
        self.left_by_07(state='active', entry=MINE)
        self.power_plain()
        self.assertTrue(self.record.exists())


if __name__ == '__main__':
    unittest.main()
