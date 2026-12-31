"""Stock-writer integration through the unchanged shipping B INSTALL/UNINSTALL caller."""

import hashlib
import struct
import unittest
import zlib

import pytest
import test_simulator as support
from conftest import verified_build
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from test_simulator import P, ids, sim

from xy_forever import device_jobs, host_trust
from xyf_dev.host import xyf_host

KEY, IV = bytes(range(40, 72)), bytes(range(1, 17))  # made up: the simulated OTP's, host/sim/boot_crypto.hpp's
OTP = b'\x03\x10' + KEY[:16] + b'\x04\x10' + KEY[16:]
SLOT = 0x400000


def encrypted(data):
    """The even 32-bit words as one AES-256-CBC stream, the odd ones as they are."""
    words = memoryview(bytearray(data[: len(data) & ~31])).cast('I')
    aes = Cipher(algorithms.AES(KEY), modes.CBC(IV)).encryptor()
    words[::2] = memoryview(aes.update(words[::2].tobytes())).cast('I')
    return words.tobytes()


def plain_slot(image):
    """An active boot partition whose image is not encrypted (its header's byte 13 is 0)."""
    return struct.pack('<3IB', 3, len(image), zlib.crc32(image), 1).ljust(512, b'\0') + image


@unittest.skipIf(sim.available() or not sim.STOCK_OS.is_file(), 'simulator fixtures unavailable')
class StockWriterIntegration(unittest.TestCase):
    setUpClass = classmethod(support.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(support.SimulatorTest.tearDownClass.__func__)

    def setUp(self):
        support.SimulatorTest.setUp(self, otp=OTP)

    tearDown = support.SimulatorTest.tearDown
    connect = support.SimulatorTest.connect
    wait = support.SimulatorTest.wait
    restarted = support.SimulatorTest.restarted

    @pytest.mark.sim
    def test_install_and_uninstall_write_the_boot_partition(self):
        """Kept: The boot partition writer installs and uninstalls with read-back."""
        dev = self.connect(startup_ready=True)  # this case begins with a staged mutation
        stock = sim.STOCK_OS.read_bytes()
        # (device time passes as over USB: a fast Mac sends it all before the mark's next picture is due)
        passes = lambda done, of: done >> 18 != (done - 1) >> 18 and self.sim.advance(100)
        self.assertEqual(dev.stage(stock, passes), 0)
        log = lambda: (self.dir / 'log.txt').read_text(errors='replace')
        self.wait(
            lambda _: log().rfind('usb mark solid') > log().rfind('usb mark hollow') > 0, 'the mark solid: staged'
        )
        staged = log().count('usb mark hollow')
        code, written, partition, sectors = dev.uninstall(hashlib.sha256(stock).digest())
        self.assertGreater(log().count('usb mark hollow'), staged)  # the writer's progress turns the USB mark
        self.assertEqual((code, written, partition, sectors), (0, len(stock), 1, len(stock) // 512 + 1))
        # 1.37: progress events, sectors written (the writer's own log lines), then read back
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
        self.assertEqual(xyf_host.progress_summary([]), 'progress: no events')
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(struct.unpack_from('<3I', raw), (3, len(stock), zlib.crc32(stock)))
        self.assertEqual(raw[512 : 512 + (len(stock) & ~31)], encrypted(stock))
        self.assertEqual(raw[12:14], b'\x01\x01')
        opened = self.sim.control('partition')  # as the stock reader opens it (web/e2e checks an install by it)
        self.assertEqual(
            (opened['slot'], opened['size'], opened['crc'], opened['sha256']),
            (1, len(stock), zlib.crc32(stock), hashlib.sha256(stock).hexdigest()),
        )
        self.assertEqual(dev.uninstall(hashlib.sha256(stock).digest())[0], ids.S_STATE)  # staging used up

    @pytest.mark.gate
    def test_a_wrongly_encrypted_image_never_becomes_the_active_one(self):
        """Kept: the stock writer and the read-back both compare ciphertext with ciphertext, so only this check sees a
        wrong key (1); and the writer erases the old version even after a mismatch it saw (8), in sector 0 too (15). Before that: the version
        that ran stays active and whole, the host gets its answer, the menu comes back and its log says why. A power cut
        there leaves the same. Every other fault: the C++ test."""
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        old = plain_slot(b'the version before' * 1000)
        media = self.dir / 'bootpart.bin'
        with media.open('wb') as f:
            f.write(old)
        commit = (len(data) + 512 + 65535) // 65536 + (len(data) // 512 + 1 + 127) // 128 + 1
        refused = 0
        for fault, cut in ((1, 0), (8, 0), (15, 0), (0, commit - 1), (0, 0)):
            with self.subTest(fault=fault, cut=cut):
                dev = self.connect(startup_ready=True)
                boots = self.sim.status()['b_boots']
                self.assertEqual(dev.stage(data), 0)
                self.sim.set('boot_fault', fault)
                if cut:
                    self.sim.set('cut_after', cut)
                    with self.assertRaises((OSError, TimeoutError)):
                        dev.install(hashlib.sha256(data).digest())
                    self.wait(lambda s: s['cuts'] == 1, 'the power cut')
                else:
                    self.assertEqual(
                        dev.install(hashlib.sha256(data).digest())[:2],
                        (ids.S_INSTALL, 0) if fault else (0, len(data)),
                    )
                raw = media.read_bytes()
                if not (fault or cut):  # the next good install
                    self.assertEqual((raw[12], raw[SLOT + 12]), (0, 1))
                    break
                dev.t.close()
                self.restarted(boots)
                raw = media.read_bytes()
                self.assertEqual((raw[: len(old)], raw[SLOT + 12]), (old, int(fault == 15)))
                self.assertEqual(self.sim.status()['partition'], 0)
                if fault:
                    refused += 1
                    self.connect(startup_ready=True)  # its first write is done
                    kept = (self.dir / 'yaffs2/xy-forever/log/menu.txt').read_text()
                    self.assertEqual(kept.count('restart: install refused'), refused)
        log = (self.dir / 'log.txt').read_text(errors='replace')
        self.assertEqual(log.count('resets with boot partition'), 1)  # the power cut's; a refusal selects 0 first
        self.assertEqual(log.count('menu: line: Install failed: the old version is still installed.'), refused)

    @pytest.mark.sim
    def test_an_install_that_wrote_nothing_leaves_the_version_before(self):
        """Kept: the writer's first select fails and nothing is written: the menu says so and may restart."""
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        media = self.dir / 'bootpart.bin'
        media.write_bytes(plain_slot(b'the version before' * 1000))
        dev = self.connect(startup_ready=True)
        said = lambda: dev.menu_log()[5]
        self.assertEqual(dev.stage(data), 0)
        self.sim.set('fail_select', 4)  # the menu's own three looks before it, then the writer's first
        before = media.read_bytes()
        self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (ids.S_INSTALL, 0))
        self.assertEqual(media.read_bytes(), before)
        self.assertIn('The version installed before stays.', said())
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)  # so a restart may go

    @pytest.mark.gate
    def test_a_sector_0_that_cannot_be_read_never_counts_as_an_inactive_one(self):
        """Kept: that error took the version before for gone, and a wrong image was committed over it. With it in either
        partition: before the writer nothing is written; at the refusal (16) it stays; after a good install the read is
        asked again (17)."""
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        media = self.dir / 'bootpart.bin'
        old = plain_slot(b'the version before' * 1000)
        install = lambda dev: dev.install(hashlib.sha256(data).digest())[:2]
        for slot in (0, SLOT):
            with self.subTest(slot=slot):
                media.write_bytes((bytes(slot) + old).ljust(2 * SLOT, b'\0'))
                before = media.read_bytes()
                dev = self.connect(startup_ready=True)
                boots = self.sim.status()['b_boots']
                self.assertEqual(dev.stage(data), 0)
                self.sim.set('fail_boot_read', 1000)
                self.assertEqual(install(dev), (ids.S_INSTALL, 0))
                self.assertEqual(media.read_bytes(), before)
                self.assertIn('The version installed before stays.', dev.menu_log()[5])
                self.sim.set('fail_boot_read', 0)
                self.assertEqual(dev.stage(data), 0)
                self.sim.set('boot_fault', 16)
                self.assertEqual(install(dev), (ids.S_INSTALL, 0))
                dev.t.close()
                self.restarted(boots)
                raw = media.read_bytes()
                self.assertEqual((raw[slot : slot + len(old)], raw[SLOT - slot + 12]), (old, 0))
                self.sim.set('fail_boot_read', 0)
                self.sim.set('boot_fault', 17)
                dev = self.connect(startup_ready=True)
                self.assertEqual(dev.stage(data), 0)
                self.assertEqual(install(dev), (0, len(data)))
                self.assertEqual(self.sim.status()['b_boots'], boots + 1)
                self.sim.set('boot_fault', 0)
                dev.t.close()

    @pytest.mark.gate
    def test_a_sector_0_read_wrong_without_an_error_never_loses_the_version_before(self):
        """Kept: one such read took the version before for gone, and a wrong image was committed over it (18). Two of
        them here, in either partition: at the refusal, and at the look before the writer."""
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        media = self.dir / 'bootpart.bin'
        old = plain_slot(b'the version before' * 1000)
        for slot in (0, SLOT):
            for early, fault in ((0, 18), (2, 1)):
                with self.subTest(slot=slot, early=early):
                    media.write_bytes((bytes(slot) + old).ljust(2 * SLOT, b'\0'))
                    dev = self.connect(startup_ready=True)
                    boots = self.sim.status()['b_boots']
                    self.assertEqual(dev.stage(data), 0)
                    self.sim.set('wrong_boot_read', early)
                    self.sim.set('boot_fault', fault)
                    self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (ids.S_INSTALL, 0))
                    dev.t.close()
                    self.restarted(boots)
                    raw = media.read_bytes()
                    self.assertEqual((raw[slot : slot + len(old)], raw[SLOT - slot + 12]), (old, 0))
                    self.sim.set('boot_fault', 0)

    def failures_without_a_version(self, faults, slot=0):
        """Each fault in turn, on what the one before left: never a restart, whatever asks for one; then the repair."""
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        media = self.dir / 'bootpart.bin'
        media.write_bytes(bytes(slot) + plain_slot(b'the version before' * 1000))
        dev = self.connect(startup_ready=True)
        boots = self.sim.status()['b_boots']
        for fault in faults:
            with self.subTest(fault=fault):
                self.sim.advance(30000 + 100)  # the log leaves out a first line it said shortly before
                self.assertEqual(dev.stage(data), 0)
                self.sim.set('boot_fault', fault)
                self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (ids.S_INSTALL, len(data)))
                self.assertIn('Do not turn off, install again.', dev.menu_log()[5])
                for target in (1, 2):
                    self.assertEqual(dev.once(P.REBOOT, struct.pack('<I', target))[0], ids.S_INSTALL_AGAIN)
        with self.assertRaises(host_trust.DoNotTurnOff) as refused:
            dev.call(P.CONTINUE)
        self.assertEqual(str(refused.exception), 'Install failed: do not turn off, install again.')
        with self.assertRaises(host_trust.DoNotTurnOff):
            device_jobs.converge(dev, device_jobs.SAVED)
        for pressed in (1, 0):  # m4: start
            self.assertEqual(dev.call(P.KEY, struct.pack('<II', xyf_host.KEYS['m4'], pressed))[0], 0)
        self.assertEqual(dev.stage(data), 0)  # its own line, "copying files", never takes the warning's place
        self.sim.advance(10000)
        lines = self.usb_lines()
        again = 'Install failed: do not turn off, install again.'
        self.assertEqual(lines, ['USB: installing XY Forever', again] * len(faults))  # m4 and time change nothing
        self.assertEqual(self.sim.status()['b_boots'], boots)
        self.sim.set('boot_fault', 11)  # only the writer's first read of sector 0 wrong: the image is good
        self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (0, len(data)))
        raw = media.read_bytes()
        self.assertEqual(sorted((raw[12], raw[SLOT + 12])), [0, 1])
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        dev.t.close()
        self.restarted(boots)

    @pytest.mark.gate
    def test_a_wrong_image_past_the_commit_keeps_the_menu_until_an_install_checks(self):
        """Kept: the writer's line never came (3), then a wrong key at the check (1), a wrong byte the writer sees (8)."""
        self.failures_without_a_version((3, 1, 8))

    @pytest.mark.gate
    def test_a_wrong_sector_0_keeps_the_menu_until_an_install_checks(self):
        """Kept: a wrong CRC and no line before it (15; the new one in partition 1, which the reader takes), the check failing on top of it (1), another header version (13)."""
        self.failures_without_a_version((15, 1, 13), slot=SLOT)

    @pytest.mark.gate
    def test_no_active_version_keeps_the_menu_until_an_install_checks(self):
        """Kept: both partitions inactive (12), the check failing on top of it (1), a header that says plain (14)."""
        self.failures_without_a_version((12, 1, 14))

    def usb_lines(self):
        """The activity lines the menu drew, in order ("none": it went)."""
        log = (self.dir / 'log.txt').read_text(errors='replace').splitlines()
        return [line.split('usb line: ')[1].split(' at ')[0] for line in log if 'menu: usb line: ' in line]

    @pytest.mark.gate
    def test_an_install_line_stays_until_the_restart_and_the_next_start_says_installed_once(self):
        """Kept: a failed install (the stock image: no cold descriptor) says so on home until a key; the next start says
        nothing;
        after a good install its line stays while the host is there (a restart is the host's next request), and goes
        on its silence. The menu's first start after a good install (the same build too) says so for passing_ms; the
        next start does not."""
        line, said, gone = (
            'USB: installing XY Forever',
            'menu: line: XY Forever installed.',
            'menu: line gone: XY Forever installed.',
        )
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
        self.sim.advance(2500)
        self.assertEqual(dev.call(P.STATUS)[0], 0)  # the host still there
        self.wait(lambda _: self.usb_lines() == [line, 'none'], 'a failed install: the line gone')
        failed = 'Install failed: the old version is still installed.'
        self.assertEqual(log().count('menu: line: ' + failed), 1)
        self.assertNotIn('menu: line gone: ' + failed, log())  # until a key
        for pressed in (1, 0):
            self.assertEqual(dev.call(P.KEY, struct.pack('<II', 2, pressed))[0], 0)
        self.wait(lambda _: 'menu: line gone: %s (a key)' % failed in log(), 'the line gone')
        dev = restart(dev)
        self.assertEqual(log().count('menu: line: ' + failed), 1)
        self.assertEqual(log().count(said), 0)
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
        for shown in (1, 2):  # the second: the same build again
            if shown == 2:
                self.assertEqual(dev.stage(data), 0)
                self.assertEqual(dev.install(hashlib.sha256(data).digest())[0], 0)
            dev = restart(dev)
            self.assertEqual(log().count(said), shown)
            self.sim.advance(5100)
            self.wait(lambda _: log().count(gone) == shown, 'the line gone')
            dev = restart(dev)
            self.assertEqual(log().count(said), shown)
