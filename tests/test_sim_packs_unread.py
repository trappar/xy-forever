"""In the simulator: home while the content packs are still being read, or cannot be: never a count nobody read. Needs
clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import tempfile
import unittest
from pathlib import Path

import pytest
import test_simulator as S
from sim_base import OTP, UNAVAILABLE, Driver
from test_sim_pack_import import row

from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host.xyf_host import KEYS

PACKS = ('one', 'two', 'three')  # put in content/dlc by another tool: on


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PacksUnread(Driver, unittest.TestCase):
    connect = S.SimulatorTest.connect

    def start(self, **faults):
        tmp = tempfile.TemporaryDirectory(prefix='xyf-unread-')
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name)
        self.root = sim.seed(path / 'yaffs2')
        for name in PACKS:
            folder = self.root / 'content/dlc' / name
            folder.mkdir(parents=True)
            (folder / 'manifest.json').write_bytes(b'{"name":"%s"}' % name.encode())
        self.sim = sim.Simulator(self.root, path / 'bootpart.bin', otp=OTP, log=path / 'log.txt', faults=faults)
        self.addCleanup(self.sim.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])
        self.sim.start(settle=False)

    def content(self):
        """What home's content row said, in turn ("-": blank)."""
        return self.lines('] menu: home content: ')

    def known(self, want='3 on'):
        self.until(lambda: self.content()[-1:] == [want], want, 100)

    def order(self, *markers):
        """The first line with each marker comes in this order."""
        log = self.log()
        at = [next((i for i, line in enumerate(log) if m in line), None) for m in markers]
        self.assertNotIn(None, at, markers)
        self.assertEqual(at, sorted(at), markers)

    def test_the_message_stays_until_the_packs_are_read(self):
        self.start(a_slow_ms=60)
        self.known()
        self.assertEqual(self.content(), ['-', '3 on'])
        self.order('storage view 1:', 'packs wait 1', 'packs wait 0')
        self.assertEqual(self.lines('menu: packs wait '), ['1', '0'])

    def test_a_quick_start_has_no_message(self):
        self.start()
        self.known()
        self.sim.advance(1000)
        self.assertEqual((self.content(), self.lines('menu: packs wait ')), (['-', '3 on'], []))

    def test_the_packs_are_read_before_the_menus_own_first_write(self):
        """That write's window can take as long as the storage check itself (a volume without a checkpoint)."""
        self.start(rw_mount_ms=8000)
        self.known()
        self.until(lambda: self.lines('menu log: written'), 'the write', 100)
        self.order('home content: 3 on', 'menu log: written')

    def test_storage_that_answers_late_is_no_count_of_none(self):
        """A stands still for longer than a request waits, in the middle of the reading: the packs are read again."""
        for at in (0, 100, 200, 300, 400, 500, 600):
            with self.subTest(at=at):
                self.start(a_slow_ms=10)
                self.sim.advance(at)
                self.sim.set('a_stall_now', 6500)
                self.known()
                self.assertEqual(self.content(), ['-', '3 on'])
                self.sim.stop()

    def test_packs_that_cannot_be_read_are_not_none(self):
        """The reading fails for good: home and the Content page say so, no message stays, and opening the page tries again."""
        self.start(fail_dlc_list=1)
        self.known("can't read")
        self.assertEqual(self.content(), ['-', "can't read"])
        self.sim.advance(3000)
        self.assertIn(self.lines('menu: packs wait ')[-1:], ([], ['0']))
        self.dev = self.connect()
        self.press(*row(1))
        self.until(lambda: self.lines('] pack page: ')[-1:] == ["Can't read the content packs."], 'the line', 100)
        self.sim.set('fail_dlc_list', 0)
        self.press(KEYS['m1'], *row(1))
        self.until(lambda: self.lines('] pack page: ')[-1].startswith('3 rows'), 'the packs', 100)
        self.press(KEYS['m1'])
        self.known()

    def test_a_boot_before_the_packs_are_read_applies_what_is_saved(self):
        """m4 works while the packs are unread; the boot plan reads them itself, so a pack turned off earlier goes off."""
        self.start()
        self.known()
        self.dev = self.connect(startup_ready=True)
        self.converge()  # one boot first: the next has nothing else to apply
        self.os_runs()
        self.menu_again()
        self.assertEqual(self.taken(lambda: packs.edit(self.dev, 'disable', 'one', timeout=0)[0]), ids.S_OK)
        # (one read a try: no fields while the write runs)
        self.sim.until(lambda: (packs.saved(self.dev)[1] or {'saving': 1})['saving'] == 0, 'saved', most=100)
        self.sim.settle()
        self.sim.set('hold_clock', 1)  # the reading doesn't end first on a slow host
        self.sim.set('a_slow_ms', 30)  # the reading takes a while
        self.sim.control('power play')
        self.until(lambda: self.sim.status()['listening'], 'the menu', 1)
        self.dev = self.connect(hello=False)
        self.assertEqual(self.held(self.dev.hello)[0], ids.S_OK)
        self.until(lambda: len(self.lines('storage view 1:')) == 3, 'storage', 1)
        self.sim.advance(800)  # past the start's look for an unfinished switch, which refuses a boot
        self.held(lambda: self.press(KEYS['m4']))
        self.assertEqual(self.content()[-1], '-')
        self.sim.set('hold_clock', 0)
        self.sim.set('a_slow_ms', 0)
        self.os_runs()
        self.assertFalse((self.root / 'content/dlc/one').exists())
        self.assertTrue((self.root / 'content/dlc/two').exists())
