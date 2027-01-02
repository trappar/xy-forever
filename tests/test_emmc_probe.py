"""A passive observation reaches B's terminal screen. No physical device access."""

import struct
import unittest
from unittest.mock import Mock

import pytest
import test_simulator as T

from xy_forever import usb_proto as P
from xyf_dev.build import emmc_audit as audit
from xyf_dev.build import xyf_build as builder
from xyf_dev.host import host_install


def test_isolated_mode():
    assert builder.EMMC_PROBE_MODE in host_install.USB_MODES
    assert builder.EMMC_PROBE_MODE in builder.MODES
    for mode in builder.MODES:
        linked = set(builder.module_objects(mode))
        assert ('emmc_probe' in linked) == (mode == builder.EMMC_PROBE_MODE)
        if mode == builder.EMMC_PROBE_MODE:
            assert not linked.intersection({'ble_uart', 'ble_wire', 'ble_image', 'ble_update', 'ble_journal'})
    assert {'88a08322', '88a0826c', '88a07734', '88a08076'} <= builder.FORBIDDEN_TARGETS


def test_register_scope_and_instruction_guard():
    raw = Mock()
    raw.loaders = {audit.BASE + n: {audit.CAPTURE} for n in (0, 0x24, 0x44, 0x4C, 0x64, 0x80, 0x88)}
    raw.loaders[audit.BASE + 0x80].add(audit.READY)
    audit.check_emmc(raw, {}, b'', 0, False)
    raw.loaders[audit.BASE + 0x2C] = {'menu'}
    with pytest.raises(ValueError, match='register or caller'):
        audit.check_emmc(raw, {}, b'', 0, False)
    raw.loaders[audit.BASE + 0x2C].clear()
    for n in (0, 0x24, 0x2C, 0x30, 0x44, 0x80):
        raw.loaders.setdefault(audit.BASE + n, set()).add(audit.SAMPLE)
    symbols = {name: {'value': 0, 'size': 4} for name in (audit.OBSERVE, audit.SAMPLE, audit.READER)}
    callers = {
        audit.OBSERVE: {audit.A_BOOT},
        audit.SAMPLE: {audit.OBSERVE},
        audit.READER: {audit.SAMPLE},
        'emmc_snapshot': {'_xy_forever_no_image'},
    }
    raw.referencing_symbols.side_effect = callers.__getitem__
    with pytest.raises(ValueError, match='instructions'):
        audit.check_emmc(raw, symbols, b'bad!', 0, True)
    callers[audit.OBSERVE].add('usb_menu')
    with pytest.raises(ValueError, match='caller'):
        audit.check_emmc(raw, symbols, b'bad!', 0, True)


@pytest.mark.gate
@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class Passive(T.Driver, unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    setUp, tearDown, connect = T.SimulatorTest.setUp, T.SimulatorTest.tearDown, T.SimulatorTest.connect

    def boot_with_keys(self, case, keys=1, wait=18000):
        self.sim.advance(3000)
        before = self.sim.status()
        self.sim.set('emmc_probe', case)
        self.sim.set('emmc_keys', keys)
        log = self.dir / 'log.txt'
        start = log.stat().st_size
        self.assertTrue(self.sim.control('power play')['ok'])
        self.sim.advance(wait)
        return before, self.sim.status(), log.read_text()[start:]

    def stopped(self, case, wait=18000):
        before, after, log = self.boot_with_keys(case, wait=wait)
        self.assertEqual((after['a'], after['b'], after['listening']), ('halted', 'halted', 0), log[-1000:])
        for key in ('rw_mounts', 'storage_ops', 'boot_writes', 'stage2_opens'):
            self.assertEqual(after[key], before[key], key)
        self.assertEqual((after['partition'], after['rw_open']), (0, 0))
        self.assertFalse((self.dir / 'bootpart.bin.ble-chip').exists())
        self.assertFalse((self.dir / 'yaffs2/xy-forever/bluetooth.job').exists())
        self.assertNotIn('Bluetooth UART', log)
        return log

    def test_screen_after_a_long_mount_then_play_alone_restores_the_menu(self):
        dev = self.connect(startup_ready=True)
        self.assertEqual(T.SimulatorTest.write(self, dev, b'unclean', T.BASE + 'log/emmc.txt')[0], 0)
        self.assertTrue(self.sim.status()['rw_open'])
        dev.t.close()
        self.sim.set('scan_ms', 20000)
        log = self.stopped(1, 40000)
        self.assertIn('the scan takes 20000 ms', log)
        self.assertEqual(log.count('eMMC: A sampled'), 1)
        self.assertIn('eMMC: B report 00000000 2000204d 00010021 0000ffc2 00000000 07c05a7e 1024 Kbit', log)
        self.sim.set('scan_ms', 0)
        self.assertTrue(self.sim.control('power play')['ok'])
        self.sim.advance(5500)
        self.assertTrue(self.sim.status()['listening'])
        dev = self.connect(startup_ready=True)
        self.assertEqual(dev.call(P.STATUS)[0], 0)
        self.assertEqual((self.dir / 'log.txt').read_text().count('eMMC: A sampled'), 1)

    def test_only_the_exact_stock_key_frame_can_arm(self):
        for case, keys in [(1, 0), (1, 2), (1, 3), (1, 4), (9, 1)]:
            with self.subTest(case=case, keys=keys):
                _, after, log = self.boot_with_keys(case, keys=keys)
                self.assertTrue(after['listening'], log[-700:])
                self.assertNotIn('eMMC:', log)
        dev = self.connect(startup_ready=True)
        for key in (52, 51):
            self.assertEqual(dev.call(P.KEY, struct.pack('<II', key, 1))[0], 0)
        self.sim.advance(2000)
        self.assertNotIn('eMMC: A sampled', (self.dir / 'log.txt').read_text())

    def test_failed_mount_cannot_retry_or_enter_a_repair_window(self):
        self.sim.set('needs_repair', 1)
        log = self.stopped(1)
        self.assertIn('eMMC: B report 00000001 00000000 00000000 00000000 00000000 00000000 0 Kbit', log)

    def test_faults_and_a_retained_read_that_is_not_cmd13(self):
        # A transfer error present before the mount already fails cold_storage::ready (case 5).
        for case, flags in [(2, 64), (3, 16), (4, 256), (5, 1), (6, 512), (7, 8), (8, 0)]:
            with self.subTest(case=case):
                log = self.stopped(case)
                self.assertIn(f'eMMC: B report {flags:08x} ', log)
                if case == 8:
                    self.assertIn('20002251 00010021 0000ffc2 00000000 01c05a7e 1024 Kbit', log)
                if case in (5, 6, 7):
                    self.assertIn(f'eMMC: B report {flags:08x} 00000000 00000000 00000000', log)

    def test_silent_peer_never_displays_an_old_result_or_falls_through(self):
        self.sim.set('drop_body', 1)
        log = self.stopped(1, 30000)
        self.assertIn('No eMMC report', log)
        self.assertNotIn('eMMC: B report', log)
