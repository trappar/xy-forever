"""No test leaves a process running (#133): xy_forever/procgroup.py, the simulator wrapper
(`uv run -m xy_forever.sim`) and the TypeScript suites' simulator helper (clients/ts/test/simulators.ts).

procgroup.run() ends the command's whole process group on a timeout and on a normal end. The
simulator tests start a simulator the way the TypeScript suites do (startAll from Node, a state
folder of their own) and end the Node process: by SIGTERM (its exit hooks stop the simulator) and by
SIGKILL (no hooks: the wrapper sees its parent gone and ends its xyf_sim group). Then no process
naming that state folder may remain. Skipped without Node, clients/ts/node_modules or the simulator."""

import os
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import uuid
from pathlib import Path
from unittest.mock import patch

import pytest

from xy_forever import procgroup

ROOT = Path(__file__).resolve().parents[1]


# A child that starts a grandchild naming the marker (argv[1]), then waits: run() must end both.
TREE = (
    'import subprocess, sys, time; subprocess.Popen([sys.executable, "-c", "import time; time.sleep(300)", '
    'sys.argv[1]]); print("up", flush=True); time.sleep(300 if sys.argv[2] == "wait" else 0)'
)


def running(marker):
    """The processes whose command line names marker."""
    return subprocess.run(['pgrep', '-fl', marker], capture_output=True, text=True).stdout.strip()


def gone(marker, within):
    deadline = time.monotonic() + within
    while running(marker) and time.monotonic() < deadline:
        time.sleep(0.05)
    return running(marker)


@pytest.mark.gate
class RunTest(unittest.TestCase):
    def setUp(self):
        self.marker = 'xyf-procgroup-%s' % uuid.uuid4().hex
        self.addCleanup(subprocess.run, ['pkill', '-KILL', '-f', self.marker])

    def test_timeout_ends_the_whole_group(self):
        for timeout in (0.05, 0.2, 1.0, 5.0):  # longer only when the tree was not up yet (a busy machine)
            start = time.monotonic()
            with self.assertRaises(subprocess.TimeoutExpired) as caught:
                procgroup.run(
                    [sys.executable, '-c', TREE, self.marker, 'wait'], capture_output=True, text=True, timeout=timeout
                )
            self.assertLess(time.monotonic() - start, timeout + 25)
            if 'up' in (caught.exception.stdout or ''):
                break
        self.assertIn('up', caught.exception.stdout or '')
        self.assertEqual(gone(self.marker, 5), '')

    def test_normal_end_ends_what_the_command_left(self):
        run = procgroup.run(
            [sys.executable, '-c', TREE, self.marker, 'end'], capture_output=True, text=True, timeout=60
        )
        self.assertEqual((run.returncode, run.stdout), (0, 'up\n'))
        self.assertEqual(gone(self.marker, 5), '')


# spawn()'s child: its session, the passed and the stray descriptor, stdin; out to stdout and stderr.
CHILD = (
    'import os, sys; passed, stray = map(int, sys.argv[1:]); '
    'print(os.getsid(0), os.getpgid(0) == os.getpid(), sys.stdin.read()); '
    'os.fstat(passed); print("stray open" if os.path.exists("/dev/fd/%d" % stray) else "stray closed", file=sys.stderr)'
)


class SpawnTest(unittest.TestCase):
    def test_a_session_of_its_own_the_passed_descriptor_only_and_its_output_appended(self):
        """The simulator's start (sim.Simulator.start): posix_spawn instead of a fork of the test worker. Its own
        session where posix_spawn can start one, else its own process group (CI's Linux Python): both ways, here."""
        for setsid in (True, False):
            with self.subTest(setsid=setsid), patch.object(procgroup, '_SETSID', setsid):
                self.spawned()

    def spawned(self):
        with tempfile.TemporaryDirectory() as folder, socket.socket() as passed:
            out, (stray, keep) = Path(folder) / 'out.txt', os.pipe()
            out.write_text('before\n')
            os.set_inheritable(stray, True)  # close_fds would close it: spawn() does too
            child = procgroup.spawn(
                [sys.executable, '-c', CHILD, str(passed.fileno()), str(stray)],
                stdin=subprocess.PIPE,
                output=str(out),
                pass_fds=(passed.fileno(),),
            )
            os.close(stray)
            os.close(keep)
            child.stdin.write(b'over the pipe')
            child.stdin.close()
            self.assertEqual(child.wait(timeout=30), 0)
            self.assertFalse(os.get_inheritable(passed.fileno()))  # only the child's copy was
            session = child.pid if procgroup._SETSID else os.getsid(0)  # the way it took (False: setsid missing)
            want = ['%d True over the pipe' % session, 'before', 'stray closed']
            self.assertEqual(sorted(out.read_text().splitlines()), sorted(want))
            sleeper = procgroup.spawn(['/bin/sleep', '30'])
            with self.assertRaises(subprocess.TimeoutExpired):
                sleeper.wait(timeout=0.01)
            procgroup.kill_group(sleeper, grace=1.0)
            self.assertIsNotNone(sleeper.poll())


if __name__ == '__main__':
    unittest.main()
