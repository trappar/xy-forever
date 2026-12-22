"""The simulated link between the processors (host/sim/link.cpp): what it must keep whatever carries the messages. The link
faults (a dropped request, an answer cut short, a silent or slow A) are in test_simulator.py. Needs clang++ and the
private stock 1.2.1 images (skipped without them). No device access."""

import os
import signal
import struct
import time
import unittest

import pytest
import test_simulator as T

from xy_forever import bounds
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids

MKDIR, RMDIR = 0x26, 0x27
FOLDER = '/yaffs2/link-order'


@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class Link(unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    setUp, tearDown = T.SimulatorTest.setUp, T.SimulatorTest.tearDown
    connect, command, a_request = T.SimulatorTest.connect, T.SimulatorTest.command, T.SimulatorTest.a_request

    @pytest.mark.sim
    def test_requests_waiting_for_a_are_served_in_the_order_sent(self):
        """Kept: message order. Three requests that work only in their order (a folder, one in it, that one's removal)
        wait while A opens its write window; then all three succeed."""
        self.connect(startup_ready=True)
        self.sim.set('hold_clock', 1)
        self.assertTrue(self.command(T.FILE_WRITE_ITEM))
        self.assertEqual(self.a_request(T.PARTITION_CLASS, 8), (0, 0))
        self.sim.set('rw_mount_ms', 600000)  # the first change opens the window: until cleared
        sent = [
            self.sim.inject(T.PATH_CLASS, op, 0, 0, T.raw_path(path))
            for op, path in ((MKDIR, FOLDER), (MKDIR, FOLDER + '/in'), (RMDIR, FOLDER + '/in'))
        ]
        self.sim.advance(10)
        self.assertEqual([self.sim.injected(tag)['done'] for tag in sent], [0, 0, 0])
        self.sim.set('rw_mount_ms', 0)
        self.sim.until(lambda: all(self.sim.injected(tag)['done'] for tag in sent), 'the three answers')
        self.assertEqual([self.sim.injected(tag)['result'] for tag in sent], [0, 0, 0])
        root = self.dir / 'yaffs2' / FOLDER[len('/yaffs2/') :]
        self.assertEqual((root.is_dir(), list(root.iterdir())), (True, []))

    @pytest.mark.sim
    def test_a_processor_that_resets_hears_nothing_until_it_starts_again(self):
        """Kept: a stopped processor. A resets alone: what B sends meanwhile reaches nobody."""
        dev = self.connect(startup_ready=True)
        self.sim.settle()  # nothing of the start's own work open with A, which B would wait for
        self.sim.set('hold_clock', 1)  # the reset's delay passes in the steps below only
        before = self.sim.status()
        self.sim.reset('a')
        dev.t.write(P.encode(P.READ_FILE, 77, (T.BASE + 'state-a.json').encode() + b'\0' + struct.pack('<II', 0, 16)))
        seen = []
        while (status := self.sim.status())['a'] == 'resetting':
            seen.append((status['to_a'], status['b_sent_ms']))
            self.sim.advance(1)
        self.assertGreater(seen[-1][1], before['b_sent_ms'])  # B did send
        self.assertEqual({to_a for to_a, _ in seen}, {seen[0][0]})  # and none of it arrived

    def answered_after(self, begin, end):
        """A read's status, A kept from working (begin) for a tenth of a second of the host's time while B waits on it."""
        dev = self.connect(startup_ready=True)
        self.sim.settle()
        begin()
        dev.t.write(P.encode(P.READ_FILE, 77, (T.BASE + 'slow.bin').encode() + b'\0' + struct.pack('<II', 0, 4)))
        time.sleep(0.1)  # B gives A up after 5 s of device time: a clock that ran would pass them in a few ms
        end()
        deadline = time.monotonic() + bounds.WAIT_S
        while time.monotonic() < deadline:
            for kind, seq, body in dev.parser.feed(dev.t.read(0.2)):
                if (kind, seq) == (P.READ_FILE | P.REPLY, 77):
                    return struct.unpack_from('<I', body)[0]
        self.fail('no answer')

    @pytest.mark.sim
    def test_the_clock_waits_for_a_message_the_host_has_not_let_a_take(self):
        """Kept: the idle clock. A's process stopped by the host, a request on its way to it: no device time passes."""
        (self.dir / 'yaffs2/xy-forever/slow.bin').write_bytes(b'slow')
        a = self.sim.status()['pids'][0]
        status = self.answered_after(lambda: os.kill(a, signal.SIGSTOP), lambda: os.kill(a, signal.SIGCONT))
        self.assertEqual(status, ids.S_OK)

    @pytest.mark.sim
    def test_the_clock_waits_for_a_that_works(self):
        """Kept: the idle clock. A in one long host call (a file whose open waits for its writer): no device time passes."""
        path = self.dir / 'yaffs2/xy-forever/slow.bin'

        def end():
            with open(path, 'wb') as f:
                f.write(b'slow')

        self.assertEqual(self.answered_after(lambda: os.mkfifo(path), end), ids.S_OK)


if __name__ == '__main__':
    unittest.main()
