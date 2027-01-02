"""In the simulator: every picture of a start, as the OP-XY draws it, from the first one until nothing changes any more.
With a healthy setup none has anything red, whatever answers late or in another order; what is wrong shows as soon as it is
known. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import os
import shutil
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import pytest
import test_simulator as S
from sim_base import OTP, UNAVAILABLE, Driver, relabel_firmware
from test_sim_hand_over import version
from ui_preview import MODS, mod_package, mod_settings, mod_status

from xy_forever import native_json
from xy_forever import usb_proto as P
from xyf_dev import sim
from xyf_dev.host import xyf_host

RED = struct.pack('<H', 0xFB0C)  # frame.hpp tone::red
HALVES = 480 * 256  # a framebuffer's
BYTES = 8 + 2 * HALVES  # a picture's in the file (host/sim/key_ui.cpp keep_picture)
MINE = 'user-open-xy'
STARTED = {'tide': 0, 'paper': 0, 'quiet': 10}


def red_in(pixels):
    at = pixels.find(RED)
    while at % 2 and at > 0:  # across two pixels
        at = pixels.find(RED, at + 1)
    return at >= 0


@pytest.mark.sim  # what a start shows comes from both processors' order
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class StartPictures(Driver, unittest.TestCase):
    """One simulator a test: each start is a power cycle of it."""

    connect = S.SimulatorTest.connect

    def setUp(self):
        """An Open-XY that starts, three sound packs, nine mods."""
        path = Path(self.enterContext(tempfile.TemporaryDirectory(prefix='xyf-pictures-')))
        self.root = sim.seed(path / 'yaffs2')
        library = self.root / 'xy-forever/firmware'
        shutil.copytree(library / 'opxy-121', library / MINE)
        relabel_firmware(library / MINE, 'Open-XY', '0.9.5', 'open-xy', loader='yes')
        (self.root / 'xy-forever/state-a.json').write_bytes(sim.slot_text(MINE, 2))
        self.config = self.root / 'xy-forever/config.json'
        self.config.write_bytes(native_json.config_document({'base': MINE}))
        for name in ('one', 'two', 'three'):
            folder = self.root / 'content/dlc' / name
            folder.mkdir(parents=True)
            (folder / 'manifest.json').write_bytes(b'{"name":"%s"}' % name.encode())
        (self.root / 'open-xy/modules').mkdir(parents=True)
        (self.root / 'open-xy/logs').mkdir()
        (self.root / 'open-xy/settings.json').write_bytes(mod_settings(STARTED))
        (self.root / 'open-xy/logs/status-audio.json').write_bytes(mod_status(STARTED))
        for title, mod, kind in MODS:
            (self.root / 'open-xy/modules' / (mod + '.xymod')).write_bytes(mod_package(title, mod, kind))
        self.file = path / 'pictures.bin'
        self.enterContext(patch.dict(os.environ, {'XYF_SIM_PICTURES': str(self.file)}))
        self.sim = sim.Simulator(self.root, path / 'bootpart.bin', otp=OTP, log=path / 'log.txt').start()
        self.addCleanup(self.sim.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])

    def pictures(self, start='power play', late=(), ms=700, whole=False):
        """Each picture of a start, as (ms after the first, whether it has anything red). late: control lines, or ms
        of device time before the next one; then ms more, and whole: until home's last value is there."""
        self.file.unlink(missing_ok=True)
        logged = len(self.log())
        self.sim.set('hold_clock', 1)  # only what is asked for moves the device time
        if callable(start):
            start()
        else:
            self.sim.control(start)
        self.until(self.file.exists, 'the first picture', 1)
        for step in late:
            if isinstance(step, int):
                self.sim.advance(step)
            else:
                self.assertTrue(self.sim.control(step).get('ok'), step)
        self.sim.set('hold_clock', 0)
        self.sim.advance(ms)
        if whole:
            self.until(lambda: any('] mods: 9 read' in x for x in self.log()[logged:]), 'the mods', 200)
            self.sim.settle()
        lines = self.log()[logged:]
        self.screens = [x.split('] frame: ')[1].split()[0] for x in lines if '] frame: ' in x and ' at ' in x]
        self.packs = [x.split('] menu: home packs: ')[1] for x in lines if '] menu: home packs: ' in x]
        data = self.file.read_bytes()
        self.assertEqual(len(data) % BYTES, 0)
        out = []
        for at in range(0, len(data), BYTES):
            out.append((struct.unpack_from('<I', data, at)[0], red_in(data[at + 8 : at + BYTES])))
        return [(shown - out[0][0], red) for shown, red in out]

    def calm(self, *start, **more):
        shown = self.pictures(*start, whole=True, **more)
        self.assertGreater(len(shown), 3)
        self.assertEqual(self.screens, ['menu'])
        self.assertEqual([at for at, red in shown if red], [], shown)
        self.assertEqual(self.packs, ['-', '3 on'])  # never a count nobody read

    def test_a_healthy_start_shows_nothing_wrong(self):
        self.calm()
        self.dev = self.connect()
        self.calm(lambda: self.dev.call(P.REBOOT, struct.pack('<I', 2)))  # a computer's restart into the menu
        self.dev = self.connect()
        self.converge()
        self.os_runs()
        self.sim.control('os greet')
        self.calm('os reboot')
        for late, faults in (
            ((), {'a_slow_ms': 30}),
            ((), {'scan_ms': 6000}),
            ((), {'rw_mount_ms': 3000}),
            (('battery none', 1000, 'battery 80 300'), {}),
            (('battery 80 -300 1', 1500, 'battery 80 300'), {}),  # the port's role not agreed yet
            ((20, 'unplug'), {}),
        ):
            with self.subTest(late=late, **faults):
                for name, value in faults.items():
                    self.sim.set(name, value)
                self.calm(late=late)
                for name in faults:
                    self.sim.set(name, 0)

    def frames(self, start='power plain', menu=None):
        """Every screen drawn from a start on, until the OS runs (menu: until the log has that), what starts named."""
        logged, before = len(self.log()), self.sim.status()['power_ons']
        self.sim.control(start)
        self.until(lambda: self.sim.status()['power_ons'] > before, 'the power-on')
        if menu:
            self.until(lambda: any(menu in x for x in self.log()[logged:]), menu, 100)
        else:
            self.os_runs()
        self.new, shown = self.log()[logged:], []
        for line in self.new:
            if '] frame: ' in line and ' at ' in line:
                shown.append(line.split('] frame: ')[1].split()[0])
            elif '] menu: starting screen: ' in line:
                name = line.split('] menu: starting screen: ')[1].split(' |')[0]
                shown[-1] = ('starting ' + name) if name else 'logo'
        return shown

    def test_a_start_without_play_shows_the_logo_until_the_os(self):
        """Never Home on the way, whatever A doubts; the firmware by the menu's name for it."""
        plain = ['logo', 'starting Open-XY 0.9.5']
        doubts = lambda: [x.split('converge: ')[1] for x in self.new if '] menu: power-on converge: ' in x]
        self.assertEqual(self.frames(), plain)  # no fingerprint yet: a plan with nothing worth showing
        self.assertEqual(len(doubts()), 1)
        self.assertEqual(self.frames(), plain)  # nothing changed
        self.assertEqual(doubts(), [])
        self.assertEqual(sum("] display: the OS's" in x for x in self.new), 1)
        self.sim.set('a_slow_ms', 30)
        self.config.write_bytes(self.config.read_bytes().rstrip(b'\n') + b' \n')
        self.assertEqual(self.frames(), plain)
        self.assertEqual(len(doubts()), 1)
        self.sim.set('a_slow_ms', 0)
        # another firmware was picked: never the one it leaves; then real work, a pack to delete: its progress
        self.config.write_bytes(native_json.config_document({'base': 'opxy-121'}))
        self.assertEqual(self.frames(), ['logo', 'starting OP-XY 1.2.1'])
        self.config.write_bytes(native_json.config_document({'base': MINE, 'deleted': 'one'}))
        self.assertEqual(self.frames(), ['logo', 'progress', *plain[1:]])
        # a long storage check, and then a doubt: its screen stays until the firmware starts, here one without a version
        relabel_firmware(self.root / 'xy-forever/firmware' / MINE, 'Mine', '0123456789ab', 'custom')
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        dev = self.connect(startup_ready=True)  # a file just written as the power goes: no checkpoint
        self.assertEqual(dev.stage(b'new'), 0)
        written = dev.file_write('/yaffs2/xy-forever/log/w/cut.txt', hashlib.sha256(b'new').digest(), timeout=10.0)
        self.assertEqual(written[0], 0)
        self.sim.set('scan_ms', 6000)
        self.assertEqual(self.frames(), ['logo', 'checking', 'starting Mine'])
        self.assertEqual(len(doubts()), 1)

    def test_a_start_that_ends_in_the_menu(self):
        """The menu at once when its plan fails or the firmware can't start, with the reason; PLAY: no logo first."""
        self.frames()
        self.assertEqual(self.frames('power play', menu='] menu: home packs: 3 on'), ['menu'])
        config = self.config.read_bytes()
        self.config.write_bytes(config[:-9])
        self.assertEqual(self.frames(menu='] menu: line: The saved settings are damaged.'), ['logo', 'menu'])
        self.config.write_bytes(config)
        (self.root / 'xy-forever/firmware' / MINE / 'os.ldr').write_bytes(b'broken')
        self.assertEqual(self.frames(menu='] menu: home packs: 3 on'), ['logo', 'menu'])
        why = [x.split('] menu (home): ')[1] for x in self.new if '] menu (home): ' in x]
        self.assertEqual(why, ["user-open-xy can't start: its file is damaged"])

    def switched(self, slow=0, key=False):
        """A start without a restart, A taking each request slow ms late: what the version just installed logs until its
        first picture, and that picture's time after its menu began."""
        self.sim.set('a_slow_ms', 0)
        dev, data = self.connect(startup_ready=True), version('slow %d %d' % (slow, key))
        self.assertEqual(dev.stage(data), 0)
        self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (0, len(data)))
        logged = self.sim.log.stat().st_size

        def new():
            with open(self.sim.log, errors='replace') as log:
                log.seek(logged)
                return log.read().splitlines()

        self.sim.set('hold_clock', 1)
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        self.until(lambda: sum('cold entry (hand-over)' in x for x in new()) == 2, 'the new version', 50)
        self.file.unlink(missing_ok=True)
        self.sim.set('a_slow_ms', slow)
        self.until(lambda: any('] menu (home)' in x for x in new()), 'its menu', 10)
        if key:
            self.sim.advance(100)
            self.sim.control('realkey %d 1' % xyf_host.KEYS['track2'])
        self.until(self.file.exists, 'its first picture', 50)
        lines = new()
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        at = [float(x.split(' d')[1].split(']')[0]) for x in lines if '] menu (home)' in x or '] frame: menu' in x]
        return lines, round(1000 * (at[-1] - at[0]))

    def test_the_picture_stays_until_the_version_just_installed_knows_its_values(self):
        """The version before left Home on the display, its values right: they do not go and come back. But no longer
        than 1.5 s, which storage may take, and not once a key is pressed."""
        lines, ms = self.switched()
        self.assertLess(ms, 200)
        shown = len(lines)
        self.sim.advance(3000)
        self.sim.settle()
        self.assertEqual(self.file.stat().st_size, BYTES)  # one picture, whole: firmware, packs, mods and the line
        self.assertFalse([x for x in lines + self.log()[-shown:] if 'line gone' in x])
        self.assertAlmostEqual(self.switched(slow=400)[1], 1500, delta=20)
        self.assertLess(self.switched(slow=400, key=True)[1], 150)

    def test_storage_is_said_to_be_checked_only_when_that_takes_long(self):
        """A box that is gone again at once cannot be read: a mount answers within 0.7 s, or scans for 4.5 s and more."""
        self.addCleanup(lambda: self.sim.set('scan_ms', 0))
        for mount, stall, views, packs in ((700, 0, '1', 0), (4500, 0, '31', 1), (0, 700, '1', 0)):
            with self.subTest(mount=mount, stall=stall):
                self.sim.set('scan_ms', mount)
                if mount:  # a power cut with a file just written: no checkpoint
                    dev, path = self.connect(startup_ready=True), '/yaffs2/xy-forever/log/w/cut.txt'
                    self.assertEqual(dev.stage(b'new'), 0)
                    self.assertEqual(dev.file_write(path, hashlib.sha256(b'new').digest(), timeout=10.0)[0], 0)
                logged = len(self.log())
                self.calm(late=(2, 'set a_stall_now %d' % stall) if stall else ())
                lines = self.log()[logged:]
                self.assertEqual(''.join(x.split('view ')[1][0] for x in lines if '] menu: storage view ' in x), views)
                self.assertEqual(sum('] menu: packs wait 1' in x for x in lines), packs)

    def test_storage_that_answers_late_is_no_error(self):
        """A stands still for longer than a request waits, at each part of the reading."""
        for at, slow in ((2, 0), (150, 10), (280, 10), (500, 10), (600, 10)):
            self.sim.set('a_slow_ms', slow)
            with self.subTest(at=at):
                self.calm(late=(at, 'set a_stall_now 6500'))
        self.sim.set('a_slow_ms', 0)

    def test_what_is_wrong_shows(self):
        """From when it is known (ms after the first picture, at most) to the end."""
        config = self.config.read_bytes()
        image = self.root / 'xy-forever/firmware' / MINE / 'os.ldr'
        data = image.read_bytes()
        journal = self.root / 'xy-forever/job.json'

        def red(known, *start, **more):
            shown = self.pictures(*start, ms=known + 200, **more)
            self.assertTrue(shown[-1][1], shown)
            self.assertLessEqual(next(at for at, wrong in shown if wrong), known, shown)

        red(700, late=('battery 8 -300',))
        red(3100, late=('battery 80 -300 1',))  # once the port has settled
        self.sim.control('battery 80 300')
        for text in (native_json.config_document({'base': ''}), config[:-9]):  # no startup firmware; damaged
            self.config.write_bytes(text)
            red(100)
        self.config.write_bytes(config)
        journal.write_bytes(b'{')
        red(100)
        journal.unlink()
        image.write_bytes(b'broken')
        red(100, 'power plain')
        red(0, 'power plain')  # why the menu opened: from the first picture
        image.write_bytes(data)
        # A answers no more: once the link gives it up (boot.hpp lost_ms)
        red(60500, late=(2, 'set a_stall_now 300000'))


if __name__ == '__main__':
    unittest.main()
