"""Stock-writer integration through the unchanged shipping B INSTALL/UNINSTALL caller."""

import hashlib
import struct
import unittest
import zlib

import pytest
import test_simulator as support
from conftest import verified_build
from test_simulator import P, ids, sim

from xy_forever import xyf_host

KEY = bytes((0xA5 + i * 29) & 255 for i in range(256))  # the representation's period: 256 bytes


def represented(data):
    key = (KEY * (len(data) // 256 + 1))[: len(data)]
    return (int.from_bytes(data, 'little') ^ int.from_bytes(key, 'little')).to_bytes(len(data), 'little')


@unittest.skipIf(sim.available() or not sim.STOCK_OS.is_file(), 'simulator fixtures unavailable')
class StockWriterIntegration(unittest.TestCase):
    setUpClass = classmethod(support.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(support.SimulatorTest.tearDownClass.__func__)
    setUp = support.SimulatorTest.setUp
    tearDown = support.SimulatorTest.tearDown
    connect = support.SimulatorTest.connect
    wait = support.SimulatorTest.wait
    restarted = support.SimulatorTest.restarted

    @pytest.mark.sim
    def test_install_and_uninstall_write_the_boot_partition(self):
        """Kept: The boot partition writer installs and uninstalls with read-back."""
        dev = self.connect(startup_ready=True)  # this case begins with a staged mutation
        stock = sim.STOCK_OS.read_bytes()
        self.assertEqual(dev.stage(stock), 0)
        log = lambda: (self.dir / 'log.txt').read_text(errors='replace')
        self.wait(
            lambda _: log().rfind('usb mark solid') > log().rfind('usb mark hollow') > 0, 'the mark solid: staged'
        )
        staged = log().count('usb mark hollow')
        code, written, partition, sectors = dev.uninstall(hashlib.sha256(stock).digest())
        self.assertGreater(log().count('usb mark hollow'), staged)  # the writer's progress turns the USB mark
        self.assertEqual((code, written, partition, sectors), (0, len(stock), 1, len(stock) // 512 + 1))
        # 1.37 (#283): progress events, sectors written (the writer's own log lines), then read back
        total = len(stock) // 512 + 1
        written_at = [done for phase, done, of in dev.progress if phase == 1 and of == total]
        read_at = [done for phase, done, of in dev.progress if phase == 2 and of == total]
        self.assertEqual([p for p, _, _ in dev.progress], [1] * len(written_at) + [2] * len(read_at))
        self.assertEqual((written_at[0], written_at[-1], read_at[-1]), (0, total, total))
        self.assertEqual(written_at, sorted(written_at))
        self.assertEqual(read_at, list(range(128, total, 128)) + [total])
        self.assertEqual(  # as xyf-host install prints it
            xyf_host.progress_summary(dev.progress),
            'progress: written %d of %d sectors (%d events), read back %d of %d sectors (%d events)'
            % (total, total, len(written_at), total, total, len(read_at)),
        )
        self.assertEqual(xyf_host.progress_summary([]), 'progress: no events (protocol before 1.37)')
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(struct.unpack_from('<3I', raw), (3, len(stock), zlib.crc32(stock)))
        self.assertEqual(raw[512 : 512 + len(stock)], represented(stock))
        self.assertEqual(raw[12:22], b'\x01\x01XYFSIM01')
        self.assertEqual(dev.uninstall(hashlib.sha256(stock).digest())[0], ids.S_STATE)  # staging used up
        with self.subTest('the second slot, the other erased'):
            data = (verified_build(self) / 'candidate.ldr').read_bytes()  # without one: this part skips, named
            self.assertEqual(dev.stage(data), 0)
            self.assertEqual(dev.install(hashlib.sha256(data).digest())[:3], (0, len(data), 2))
            raw = (self.dir / 'bootpart.bin').read_bytes()
            self.assertEqual(raw[:512], bytes(512))
            self.assertEqual(struct.unpack_from('<3I', raw, 0x400000), (3, len(data), zlib.crc32(data)))
        self.assertEqual(dev.stage(stock), 0)
        self.assertEqual(dev.install(hashlib.sha256(stock).digest())[0], ids.S_IMAGE)  # no cold descriptor

    def usb_lines(self):
        """The activity lines the menu drew, in order ("none": it went)."""
        log = (self.dir / 'log.txt').read_text(errors='replace').splitlines()
        return [line.split('usb line: ')[1].split(' at ')[0] for line in log if 'menu: usb line: ' in line]

    @pytest.mark.sim
    def test_the_install_line_stays_until_the_restart(self):
        """Kept: after a good install its line stays while the host is there (a restart is the host's next request), and
        goes on its silence; a failed install keeps nothing."""
        line = 'USB: installing XY Forever'
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        stock = sim.STOCK_OS.read_bytes()
        dev = self.connect(startup_ready=True)
        self.assertEqual(dev.stage(stock), 0)
        self.assertEqual(dev.install(hashlib.sha256(stock).digest())[0], ids.S_IMAGE)
        self.sim.advance(2500)
        self.assertEqual(dev.call(P.STATUS)[0], 0)  # the host still there
        self.wait(lambda _: self.usb_lines() == [line, 'none'], 'a failed install: the line gone')
        self.assertEqual(dev.stage(data), 0)
        self.assertEqual(dev.install(hashlib.sha256(data).digest())[0], 0)
        for _ in range(3):  # longer than any line stays by itself; requests and keys are answered meanwhile
            self.sim.advance(3000)
            self.assertEqual(dev.call(P.STATUS)[0], 0)
            self.assertEqual(dev.call(P.KEY, struct.pack('<II', 2, 1))[0], 0)
            self.assertEqual(dev.call(P.KEY, struct.pack('<II', 2, 0))[0], 0)
        self.assertEqual(self.usb_lines(), [line, 'none', line])
        self.sim.advance(5100)  # no restart comes, the host gone
        self.wait(lambda _: self.usb_lines() == [line, 'none', line, 'none'], 'the line gone')
        self.assertEqual(dev.call(P.STATUS)[0], 0)  # a later request does not bring it back
        self.sim.advance(100)
        self.assertEqual(self.usb_lines(), [line, 'none', line, 'none'])

    @pytest.mark.sim
    def test_the_first_start_after_an_install_says_so_once(self):
        """Kept: the menu's first start after a good install (the same build too) says so for passing_ms; the next start
        and one after a failed install do not."""
        said = 'menu: line: XY Forever installed.'
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        stock = sim.STOCK_OS.read_bytes()
        log = lambda: (self.dir / 'log.txt').read_text(errors='replace')

        def restart(dev):
            boots = self.sim.status()['b_boots']
            self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
            dev.t.close()
            self.restarted(boots)
            return self.connect(startup_ready=True)

        dev = self.connect(startup_ready=True)
        self.assertEqual(dev.stage(stock), 0)
        self.assertEqual(dev.install(hashlib.sha256(stock).digest())[0], ids.S_IMAGE)
        dev = restart(dev)
        self.assertEqual(log().count(said), 0)
        for shown in (1, 2):  # the second: the same build again
            self.assertEqual(dev.stage(data), 0)
            self.assertEqual(dev.install(hashlib.sha256(data).digest())[0], 0)
            dev = restart(dev)
            self.assertEqual(log().count(said), shown)
            self.sim.advance(5100)
            self.wait(lambda _: log().count('menu: line gone: XY Forever installed.') == shown, 'the line gone')
            dev = restart(dev)
            self.assertEqual(log().count(said), shown)
