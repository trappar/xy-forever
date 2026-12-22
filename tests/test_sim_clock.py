"""The simulator's device clock (host/sim/clock.cpp). Device time moves only under the simulator's control: at
rest it stands still (blocking, no CPU) until something is due; advance moves it on with the link kept alive.
--idle-wall (interactive runs only) lets idle device time follow the host's clock. Needs clang++
and the private stock 1.2.1 images (skipped without them). No device access."""

import contextlib
import struct
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import pytest
from sim_base import UNAVAILABLE

from xy_forever import bounds, transport
from xy_forever import usb_proto as P
from xyf_dev import sim
from xyf_dev.host import xyf_host as host

PATH = '/yaffs2/xy-forever/state-a.json'


class HostClock(unittest.TestCase):
    def test_failed_reply_never_repeats_an_advance_or_leaks_into_the_next_pause(self):
        address = '127.0.0.1:101,102'
        for reply, failure in (
            ([b'x' * 256] * 17, OSError),
            ([b'{"ok":', b''], OSError),
            ([TimeoutError()], TimeoutError),
            ([KeyboardInterrupt()], KeyboardInterrupt),
        ):
            broken, fresh = mock.Mock(), mock.Mock()
            broken.recv.side_effect = reply
            fresh.recv.return_value = b'{"ok":true}\n'
            with (
                self.subTest(failure=failure, chunks=len(reply)),
                mock.patch.dict(transport._SIM_CONTROL, clear=True),
                mock.patch.object(transport.socket, 'create_connection', side_effect=[broken, fresh]),
            ):
                with self.assertRaises(failure):
                    transport.sim_pause(address, 0.1)
                broken.sendall.assert_called_once_with(b'advance 100\n')
                broken.close.assert_called_once()
                fresh.sendall.assert_not_called()
                transport.sim_pause(address, 0.2)
                fresh.sendall.assert_called_once_with(b'advance 200\n')
                transport.close_sim_control(address)
                fresh.close.assert_called_once()
                self.assertFalse(transport._SIM_CONTROL)


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class EventClock(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix='xyf-sim-')
        self.dir = Path(self.tmp.name)
        sim.seed(self.dir / 'yaffs2')
        self.sim = sim.Simulator(
            self.dir / 'yaffs2', self.dir / 'bootpart.bin', binary=sim.build(), log=self.dir / 'log.txt'
        ).start()
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)
        self.assertEqual(self.dev.read_file(PATH)[0], 0)  # storage up: reads are link requests

    def tearDown(self):
        self.dev.t.close()
        self.sim.stop()
        self.tmp.cleanup()

    def clock(self):
        return self.sim.status()['clock_ms']

    @pytest.mark.sim
    def test_rest_stands_still_and_advance_fast_forwards(self):
        """Kept: The frozen clock is what keeps this tier compute-bound. At rest the clock stands still however many status calls come; advance moves it 60 s with B's keepalives
        and A's answers on the way: A still serves B (no idle restart), and B reads."""
        self.sim.settle()
        before, steps = self.clock(), self.sim.status()['steps']
        for _ in range(20):
            self.assertEqual((self.clock(), self.sim.status()['steps']), (before, steps))
        self.sim.advance(60000)
        self.assertGreaterEqual(self.clock() - before, 60000)
        status = self.sim.status()
        self.assertEqual((status['a'], status['b'], status['a_boots'], status['b_boots']), ('running', 'running', 1, 1))
        self.assertEqual(self.dev.read_file(PATH)[0], 0)

    @pytest.mark.sim
    def test_a_damaged_request_does_not_run_the_clock(self):
        """Kept: the simulator's own rule. A request that lost bytes on the way is none B owes an answer, whatever B
        asks A meanwhile (its keepalive): the clock comes to rest until the host sends again, so a streamed write
        waits for the host's resend however long a busy host takes."""
        self.sim.settle()
        before = self.clock()
        frame = P.encode(P.HELLO, 1)
        self.dev.t.write(frame[:-1] + bytes([frame[-1] ^ 0xFF]) + frame[:-2])  # a bad CRC, then one cut short
        self.sim.advance(1000)  # past B's next keepalive
        for _ in range(20):
            self.assertLess(self.clock() - before, 2000)
        self.assertEqual(self.dev.hello()[0], 0)

    @pytest.mark.sim
    def test_a_request_sent_while_b_waits_on_a_is_answered_when_the_wait_ends(self):
        """A host request that comes while B waits on A inside a menu pass (a busy host's next request during
        the last one's close) is answered once that wait ends, with no more device time: B never rests on unread
        bytes. hold_clock keeps B's wait open however slowly the host sends."""
        self.sim.settle()
        self.sim.set('hold_clock', 1)
        self.sim.set('a_silent', 1)
        self.dev.t.write(P.encode(P.ids.STORAGE_SPACE, 1, struct.pack('<I', 1)))  # B asks A: no answer comes
        self.sim.until(lambda: self.sim.status()['a_silenced'], "B's request to A")
        asked = self.clock()
        self.dev.t.write(P.encode(P.HELLO, 2))  # read by B only after the pass
        self.sim.set('a_silent', 0)
        replies = {}

        def read(seconds):
            for kind, seq, body in self.dev.parser.feed(self.dev.t.read(seconds)):
                replies[seq] = (kind, struct.unpack_from('<I', body)[0])

        # B's 5 s bound passes in 1 ms steps, and no step after it: B's next menu pass needs no more device time.
        self.sim.advance(asked + 4990 - self.clock())
        for _ in range(50):
            read(0.02)  # B wrote its answer before it went idle (advance returned)
            if replies:
                break
            self.sim.advance(1)
        deadline = time.monotonic() + bounds.SIM_CALL_S  # a hang bound only
        while len(replies) < 2 and time.monotonic() < deadline:
            read(0.2)
        self.assertEqual(replies, {1: (P.ids.STORAGE_SPACE | P.REPLY, P.ids.S_LINK), 2: (P.HELLO | P.REPLY, 0)})

    @pytest.mark.sim
    def test_a_host_pause_reaches_its_own_simulator_only(self):
        """Kept: every host pause (xyf_host, conformance, device_pass) goes this way. Two simulators at
        once, each with a client: a pause through one's transport moves that one's clock by the pause and leaves
        the other's clock and client alone (a control port inferred from the endpoint's reached no simulator, a
        wall-clock sleep, or another's endpoint, which dropped that one's client)."""
        sim.seed(self.dir / 'other')
        other = sim.Simulator(self.dir / 'other', self.dir / 'other.bin', binary=self.sim.binary).start()
        try:
            with contextlib.closing(host.TcpPort(other.address)) as port:
                them = host.Device(port, on_log=None)
                # Accepting this new client is work after start() settled the board.
                self.assertEqual(them.hello()[0], 0)
                other.settle()
                self.sim.settle()
                mine, theirs = self.clock(), other.status()['clock_ms']
                self.dev.t.pause(5.0)
                self.assertGreaterEqual(self.clock() - mine, 5000)
                self.assertEqual(other.status()['clock_ms'], theirs)
                self.assertEqual(them.hello()[0], 0)
        finally:
            other.stop()


if __name__ == '__main__':
    unittest.main()
