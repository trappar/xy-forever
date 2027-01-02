"""The only active card diagnostic is terminal and asks for a fresh physical decision."""

import struct
import unittest

import pytest
import test_simulator as T

from xy_forever import usb_proto as P
from xyf_dev.build import emmc_audit as audit
from xyf_dev.build import xyf_build as builder


def test_status_module_cannot_share_the_bluetooth_or_observation_modes():
    for mode in builder.MODES:
        linked = set(builder.module_objects(mode))
        assert ('emmc_status' in linked) == (mode == builder.EMMC_STATUS_MODE)
        if mode == builder.EMMC_STATUS_MODE:
            assert not linked.intersection(
                {'emmc_probe', 'ble_journal', 'ble_wire', 'ble_uart', 'ble_update', 'ble_image'}
            )


def test_unreviewed_instruction_or_stale_latch_is_rejected():
    symbols = {
        audit.MASK: {'value': 0},
        audit.QUERY: {'value': 728, 'size': 458},
        audit.USED: {'value': 1200, 'size': 4},
    }
    code = bytearray(1204)
    with pytest.raises(ValueError, match='relocation'):
        audit.check_status_image(symbols, code, 0)
    code[758:760] = struct.pack('<H', 1200)
    with pytest.raises(ValueError, match='instructions'):
        audit.check_status_image(symbols, code, 0)
    code[1200] = 1
    with pytest.raises(ValueError, match='one-use'):
        audit.check_status_image(symbols, code, 0)


@pytest.mark.gate
@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class OneStatus(T.Driver, unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    setUp, tearDown, connect = T.SimulatorTest.setUp, T.SimulatorTest.tearDown, T.SimulatorTest.connect

    def start(self, case=1, keys=1, wait=1300, release=True):
        self.sim.advance(3000)
        self.before = self.sim.status()
        self.sim.set('emmc_status', case)
        self.sim.set('emmc_keys', keys)
        self.log = self.dir / 'log.txt'
        self.offset = len(self.log.read_text())
        self.assertTrue(self.sim.control('power play')['ok'])
        if release and keys == 1 and wait >= 500:
            self.sim.advance(350)
            self.key(0, 20, 51)
            self.key(0, 20, 52)
            wait -= 390
        self.sim.advance(wait)

    def lines(self):
        return self.log.read_text()[self.offset :]

    def key(self, down, ms, key=7):
        self.assertTrue(self.sim.control(f'realkey {key} {down}')['ok'])
        self.sim.advance(ms)

    def terminal(self):
        self.sim.advance(18000)
        after = self.sim.status()
        self.assertEqual((after['a'], after['b'], after['listening']), ('halted', 'halted', 0), self.lines()[-1100:])
        for key in ('rw_mounts', 'storage_ops', 'boot_writes', 'stage2_opens'):
            self.assertEqual(after[key], self.before[key], key)
        self.assertEqual((after['partition'], after['rw_open']), (0, 0))
        self.assertFalse((self.dir / 'bootpart.bin.ble-chip').exists())
        self.assertNotIn('Bluetooth UART', self.lines())
        return self.lines()

    def test_one_command_after_the_question_then_no_further_storage_or_usb(self):
        self.start()
        self.assertIn('CMD13 page 0', self.lines())
        self.assertFalse(self.sim.status()['listening'])
        self.key(1, 300)
        self.assertNotIn('CMD13 write', self.lines())
        self.key(0, 300)
        lines = self.terminal()
        self.assertEqual(lines.count('CMD13 write'), 3)
        self.assertEqual(lines.count('CMD13 response read'), 1)
        self.assertIn('CMD13 result 00000000 2000214d 00000005 00000000 00000000 00000900', lines)
        self.assertTrue(self.sim.control('power play')['ok'])
        self.sim.advance(7000)
        self.assertTrue(self.sim.status()['listening'])
        self.assertEqual(self.connect(startup_ready=True).call(P.STATUS)[0], 0)
        self.assertEqual(self.lines().count('CMD13 write'), 3)

    def test_timeout_or_cancel_never_send_a_command(self):
        for delay, events in (
            (1300, [(1, 100, 6)]),  # m1
            (1300, [(1, 200), (1, 100), (0, 100)]),
            (1300, [(1, 200), (1, 50, 52), (0, 100)]),
            (1300, [(1, 121000)]),  # no release
            (121000, []),
        ):
            with self.subTest(delay=delay, events=events):
                self.start(wait=delay)
                for event in events:
                    if self.sim.status()['b'] == 'halted':
                        break
                    self.key(*event)
                log = self.terminal()
                self.assertIn('CMD13 page 2', log)
                self.assertNotIn('CMD13 write', log)

    def test_one_question_without_timed_releases_or_hold_length(self):
        for release, delay, press in (([], 0, 30), ([51], 0, 3500), ([52, 51], 55000, 200)):
            with self.subTest(release=release, delay=delay, press=press):
                self.start(release=False)
                self.assertIn('CMD13 page 0', self.lines())
                self.assertNotIn('CMD13 page 4', self.lines())
                if delay:
                    self.sim.advance(delay)
                for key in release:
                    self.key(0, 50, key)
                self.key(1, press)
                self.assertNotIn('CMD13 write', self.lines())
                self.key(0, 50)
                log = self.terminal()
                self.assertIn('CMD13 result 00000000', log)
                self.assertEqual(log.count('CMD13 write'), 3)

    def test_queued_press_or_release_does_not_answer_the_question(self):
        for held in (True, False):
            with self.subTest(held=held):
                self.start(wait=100, release=False)
                self.key(1, 50)
                if not held:
                    self.key(0, 50)
                self.sim.advance(1300)
                self.assertIn('CMD13 page 0', self.lines())
                self.key(0, 100)
                self.assertNotIn('CMD13 write', self.lines())
                self.key(1, 100, 6)
                self.assertNotIn('CMD13 write', self.terminal())

    def test_unready_mount_and_missing_reply_never_enter_the_prompt(self):
        self.sim.set('needs_repair', 1)
        self.start()
        log = self.terminal()
        self.assertIn('CMD13 result 00000001', log)
        self.assertNotIn('CMD13 write', log)
        self.assertNotIn('CMD13 page 0', log)
        self.sim.set('needs_repair', 0)
        self.sim.set('drop_body', 1)
        self.start()
        log = self.terminal()
        self.assertIn('CMD13 page 1', log)
        self.assertNotIn('CMD13 write', log)

    def test_extra_keys_and_usb_commands_do_not_arm(self):
        for keys in (0, 2, 3, 4):
            self.start(keys=keys, wait=6000)
            self.assertTrue(self.sim.status()['listening'])
            self.assertNotIn('CMD13', self.lines())
        dev = self.connect(startup_ready=True)
        for down in (1, 0):
            self.assertEqual(dev.call(P.KEY, struct.pack('<II', 7, down))[0], 0)
            self.sim.advance(500)
        self.assertNotIn('CMD13', self.lines())

    def test_ambiguous_error_and_timeout_paths_never_retry(self):
        for case, flag, writes in [
            (2, 32, 3),
            (3, 128, 3),
            (4, 512, 3),
            (5, 8, 1),
            (6, 64, 3),
            (7, 16, 2),
            (8, 256, 3),
            (9, 2, 0),
        ]:
            with self.subTest(case=case):
                self.start(case)
                self.key(1, 350)
                self.key(0, 300)
                log = self.terminal()
                self.assertEqual(log.count('CMD13 write'), writes, log)
                self.assertIn(f'CMD13 result {flag:08x}', log)
                self.assertEqual(log.count('CMD13 response read'), int(case in (4, 8)))
