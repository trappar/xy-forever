"""/yaffs2/firmware.version, which the OS shows at its start, in the simulator: it says the version of the firmware that
starts there, for a switch, a boot once and the way back, a custom firmware and a file that was wrong or gone; a power-on
with nothing to change writes nothing; a power cut anywhere. No device access."""

import tempfile
import unittest
from pathlib import Path

import pytest
import sim_disks
import test_sim_content_switch as C
import test_sim_pack_import as I
import test_simulator as S
from sim_base import Driver

from xy_forever import device_jobs, native_json
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document
from xyf_dev import sim
from xyf_dev.host import xyf_host

BASE, NEW, MINE = 'opxy-121', 'opxy-125', 'mine'
V121, V125, NONE = b'1.2.1+0\n', b'1.2.5+0\n', b'0.0.0+0\n'


@pytest.mark.gate
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class OsVersion(Driver, unittest.TestCase):
    connect = S.SimulatorTest.connect
    held_disks, slot_default = C.SyntheticSwitch.held_disks, C.SyntheticSwitch.slot_default

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xyf-os-version-')
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name)
        self.root = sim.seed(path / 'yaffs2')
        self.file = self.root / 'firmware.version'
        image = sim.STOCK_OS.read_bytes()
        for entry_id, version, kind in ((NEW, '1.2.5', 'official'), (MINE, '', 'custom')):
            entry = self.root / 'xy-forever/firmware' / entry_id
            entry.mkdir(parents=True)
            (entry / 'os.ldr').write_bytes(image)
            (entry / 'manifest.json').write_bytes(firmware_document(entry_id, version, kind, image))
        settings = {'confirm': False, 'power_on': 'play', 'usb': 'mtp_serial', 'saver': '1', 'workspaces': False}
        (self.root / 'xy-forever/settings.json').write_bytes(native_json.record(native_json.SETTINGS_SCHEMA, settings))
        self.sim = sim.Simulator(self.root, path / 'bootpart.bin', otp=I.OTP, log=path / 'sim.log').start()
        self.addCleanup(self.sim.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])
        self.dev = self.connect()
        self.sim.settle()

    def power_plain(self):
        """A plain power-on, on to the OS: whether it converged first."""
        doubts = len(self.lines('menu: power-on converge: doubt '))
        self.dev.t.close()
        self.sim.control('power plain')
        self.os_runs()
        return len(self.lines('menu: power-on converge: doubt ')) > doubts

    def boot_once(self, entry):
        self.assertEqual(self.taken(lambda: device_jobs.converge(self.dev, 2, entry)[0]), ids.S_OK)
        self.os_runs()

    def switch(self, entry):
        self.assertEqual(self.dev.set_startup(entry), ids.S_OK)
        self.converge()
        self.os_runs()

    def test_a_wrong_or_missing_file_is_corrected_once(self):
        """As an OP-XY set up before the fingerprint had the version: the next plain power-on corrects the file."""
        self.power_plain()
        mark = self.root / 'xy-forever/converged.json'
        fields = native_json.parse(mark.read_bytes(), native_json.CONVERGED_SCHEMA)
        self.assertEqual(fields.pop('os_version'), '1.2.1+0')
        for wrong in (b'1.2.6+0\n', None):
            mark.write_bytes(
                native_json.record(native_json.CONVERGED_SCHEMA, {k: fields[k] for k in ('inputs', 'default')})
            )
            self.file.unlink()
            if wrong:
                self.file.write_bytes(wrong)
            self.assertTrue(self.power_plain())
            self.assertEqual(self.file.read_bytes(), V121)
            before = sim_disks.read(self.root)
            self.assertFalse(self.power_plain())
            self.assertEqual(sim_disks.read(self.root), before)  # and then a power-on writes nothing

    def test_a_switch_a_boot_once_and_the_ways_back(self):
        self.switch(NEW)
        self.assertEqual(self.file.read_bytes(), V125)
        self.assertFalse(self.power_plain())
        for entry, version in ((MINE, NONE), (BASE, V121)):  # a power-on puts the default's back
            self.menu_again()
            self.boot_once(entry)
            self.assertEqual(self.file.read_bytes(), version)
            self.assertTrue(self.power_plain())
            self.assertEqual(self.file.read_bytes(), V125)
            self.assertFalse(self.power_plain())
        self.menu_again()
        self.boot_once(MINE)
        self.menu_again()
        self.press(xyf_host.KEYS['track4'])  # so does the menu's own boot of the default
        self.os_runs()
        self.assertEqual(self.file.read_bytes(), V125)
        self.assertFalse(self.power_plain())

    @pytest.mark.sweep  # a serial chain of simulator restarts
    def test_a_power_cut_anywhere(self):
        """A switch, then a boot once: on the disk each storage operation leaves, the file is whole, and the next plain
        power-on has it say what starts."""
        self.power_plain()
        for once, entry, old, new in ((False, NEW, V121, V125), (True, MINE, V125, NONE)):
            self.menu_again()
            if not once:
                self.assertEqual(self.dev.set_startup(entry), ids.S_OK)
            self.sim.settle()
            self.plan = lambda once=once, entry=entry: self.taken(
                lambda: device_jobs.converge(self.dev, 2, entry)[0] if once else device_jobs.converge(self.dev, 1)[0]
            )
            disks = list(self.held_disks())
            self.assertGreater(len(disks), 5)
            for disk in disks:
                self.assertIn(disk['firmware.version'][2], (old, new))
            self.assertEqual(self.file.read_bytes(), new)
            after = sim_disks.read(self.root)
            for at, disk in enumerate(disks):
                self.sim.stop()
                sim_disks.restore(self.root, disk)
                self.sim.start()
                self.reconnect()
                self.power_plain()
                default = self.slot_default()
                self.assertEqual(self.file.read_bytes(), V121 if default == BASE else V125, (entry, at))
                self.assertFalse(self.power_plain(), (entry, at))
            self.sim.stop()
            sim_disks.restore(self.root, after)
            self.sim.start()
            self.reconnect()
