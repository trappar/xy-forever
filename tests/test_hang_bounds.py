"""A planted hang is killed and named within its bound (clients/python/src/xy_forever/bounds.py).

pytest (tests/xyf_bounds.py): a test that sleeps past its bound is reported as HUNG: <test id> with every
thread's traceback, its xdist worker's whole process group ends (the child the test started with it), and
the run fails naming the test. scripts/dev/check.py: a step that prints nothing for its bound fails, named;
one that keeps printing goes on, and a test stuck beside others that end is still ended by its own bound. The simulator (sim.py): a
control line to a stalled board times out without putting later replies out of step, and the board's own
deadline exit is named (DeadlinePassed).
"""

import importlib.util
import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import pytest

from xyf_dev import procgroup, sim

ROOT = Path(__file__).resolve().parents[1]

# The worker's child starts and its pid is written at collection, before the bound's clock (set per test): a test that
# did both itself could be stopped first on a loaded host, its pid file never written. Once: the worker xdist starts in
# the crashed one's place collects the module again.
PLANTED = """import os, subprocess, sys, time, unittest
if not os.path.exists(os.environ['XYF_PLANTED_PID']):
    child = subprocess.Popen(['sleep', '300'])
    with open(os.environ['XYF_PLANTED_PID'], 'w') as f:
        f.write(str(child.pid))
class Hang(unittest.TestCase):
    def test_sleeps(self):
        time.sleep(300)
"""
# The planted test's start, on the host's monotonic clock: outermost around pytest-timeout's own wrapper, so just
# before the bound's timer starts. The bound is timed from here, never from the runs' interpreter starts and
# collections, which a loaded host stretches by seconds.
PLANTED_START = """import os, time, pytest
@pytest.hookimpl(hookwrapper=True, tryfirst=True)
def pytest_runtest_protocol(item):
    path = os.environ['XYF_PLANTED_START']
    with open(path + '.part', 'w') as f:
        f.write(repr(time.monotonic()))
    os.replace(path + '.part', path)
    yield
"""
SLACK = 8.0  # s: interpreter starts, SIGTERM's grace (procgroup.GRACE), a loaded host
KILL_S = 1.0  # s past the bound: the bound's thread wakes, dumps the tracebacks and kills the group, on a loaded host


def gone(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    return False


@pytest.mark.gate
class RunnerBoundsTest(unittest.TestCase):
    @pytest.mark.uses('tests/xyf_bounds.py')
    def test_a_test_past_its_bound(self):
        """The planted test ends at its bound (its group killed: the child it started with it gone), timed from its
        start; the run fails naming it, with its traceback."""
        bound = 0.3  # past it, HUNG: the planted test sleeps 300 s, so less waiting proves the same
        with tempfile.TemporaryDirectory(prefix='xyf-hang-') as tmp:
            (Path(tmp) / 'test_planted_hang.py').write_text(PLANTED)
            (Path(tmp) / 'conftest.py').write_text(PLANTED_START)
            (Path(tmp) / 'pytest.ini').write_text('[pytest]\n')
            pid_file, start_file = Path(tmp) / 'pid', Path(tmp) / 'start'
            env = dict(os.environ, PYTHONPATH=str(ROOT / 'tests'), XYF_PLANTED_PID=str(pid_file))
            env['XYF_PLANTED_START'] = str(start_file)
            with open(Path(tmp) / 'out.txt', 'w+') as out:
                run = subprocess.Popen(
                    [
                        sys.executable,
                        '-m',
                        'pytest',
                        '-p',
                        'xyf_bounds',
                        '-p',
                        'no:cacheprovider',
                        '-n',
                        '1',
                        '-o',
                        'timeout=%g' % bound,
                        'test_planted_hang.py',
                    ],
                    cwd=tmp,
                    env=env,
                    stdout=out,
                    stderr=subprocess.STDOUT,
                    text=True,
                )
                try:
                    hang_deadline = time.monotonic() + 60  # a hang bound only
                    while not start_file.exists() and run.poll() is None:
                        self.assertLess(time.monotonic(), hang_deadline, 'the planted test never started')
                        time.sleep(0.01)
                    self.assertTrue(start_file.exists(), 'the run ended before the planted test started')
                    started, child = float(start_file.read_text()), int(pid_file.read_text())
                    while not gone(child):
                        self.assertLess(time.monotonic(), hang_deadline, "the hung test's group never ended")
                        time.sleep(0.01)
                    seconds = time.monotonic() - started
                    returncode = run.wait(timeout=60)
                finally:
                    if run.poll() is None:
                        run.kill()
                        run.wait()
                out.seek(0)
                output = out.read()
        self.assertEqual(returncode, 1, output)
        self.assertIn('HUNG: test_planted_hang.py::Hang::test_sleeps', output)
        self.assertIn('in test_sleeps', output)  # the hung test's traceback
        self.assertIn("crashed while running 'test_planted_hang.py::Hang::test_sleeps'", output)
        self.assertGreaterEqual(seconds, bound, output)  # not before its bound
        self.assertLess(seconds, bound + KILL_S, output)  # at it: a runner that ignored it leaves it sleeping


@pytest.mark.gate
class CheckStepBoundTest(unittest.TestCase):
    def run_step(self, tmp, cmd, silent, env=None):
        """check.py's own run of one step: (its result, the log, seconds)."""
        spec = importlib.util.spec_from_file_location('check_script', ROOT / 'scripts/dev/check.py')
        check = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(check)
        log = Path(tmp) / 'log.txt'
        start = time.monotonic()
        results, _ = check.run_steps([check.step('stalls', [sys.executable, *cmd], tmp, env, timeout=silent)], log)
        return results[0], log.read_text(), time.monotonic() - start

    def test_a_silent_step_fails_named(self):
        with tempfile.TemporaryDirectory(prefix='xyf-hang-') as tmp:
            result, log, seconds = self.run_step(
                tmp, ['-c', "print('begun', flush=True); import time; time.sleep(300)"], 0.5
            )
        self.assertLess(seconds, 0.5 + SLACK)
        self.assertEqual((result['result'], result['exit']), ('fail', 124))
        self.assertIn('HUNG: stalls printed nothing for 0.5 s', log)

    def test_a_step_that_prints_has_the_whole_bound_again(self):
        """Each wait for output is given the whole bound, never what the ones before left of it: a step may take any
        time while it prints. (Read from the waits, so nothing here is timed.)"""
        waits, select = [], procgroup.select.select

        def waited(read, write, error, seconds):
            waits.append(seconds)
            return select(read, write, error)

        with (
            tempfile.TemporaryDirectory(prefix='xyf-hang-') as tmp,
            mock.patch.object(procgroup, 'select', SimpleNamespace(select=waited)),
        ):
            result, log, _ = self.run_step(tmp, ['-c', "print('one', flush=True); print('two')"], 7)
        self.assertEqual(result['result'], 'pass')
        self.assertIn('one\ntwo\n', log)
        self.assertGreaterEqual(len(waits), 2)  # the output, its end
        self.assertEqual(set(waits), {7})

    @pytest.mark.uses('tests/xyf_bounds.py')
    def test_a_test_stuck_beside_others_that_end_is_ended_by_its_own_bound(self):
        """Two workers: one stuck, the other's tests end one after another, so the step is never silent for its bound;
        the stuck test's own bound ends it, named, and the step fails."""
        planted = """import pathlib, time, pytest
@pytest.mark.timeout(0.5)
def test_stuck():
    pathlib.Path('stuck').touch()
    time.sleep(300)
@pytest.mark.parametrize('n', range(6))
def test_ends(n):
    while not pathlib.Path('stuck').exists(): time.sleep(0.01)
    time.sleep(0.1)
"""
        with tempfile.TemporaryDirectory(prefix='xyf-hang-') as tmp:
            (Path(tmp) / 'test_planted.py').write_text(planted)
            (Path(tmp) / 'pytest.ini').write_text('[pytest]\n')
            cmd = ['-m', 'pytest', '-p', 'xyf_bounds', '-p', 'no:cacheprovider', '-n', '2']
            result, log, _ = self.run_step(tmp, cmd, 60, {'PYTHONPATH': str(ROOT / 'tests')})
        self.assertEqual((result['result'], result['exit']), ('fail', 1), log)
        self.assertIn('HUNG: test_planted.py::test_stuck ran past its 0.5 s bound', log)
        self.assertNotIn('printed nothing', log)
        self.assertRegex(log, '1 failed, 6 passed')


@unittest.skipIf(sim.available(), sim.available())
@unittest.skipUnless(sim.STOCK_OS.is_file(), 'private stock 1.2.1 os.ldr absent')
class SimControlStallTest(unittest.TestCase):
    DEADLINE_S = 1  # waited out: the steps before it take about 0.15 s

    @pytest.mark.sim
    def test_a_stalled_board_times_out_in_step_then_its_deadline_is_named(self):
        """Kept: the only test of control()'s failure paths (a reply that came after its line timed out
        answered the next line)."""
        with tempfile.TemporaryDirectory(prefix='xyf-sim-') as tmp:
            d = Path(tmp)
            sim.seed(d / 'yaffs2')
            board = sim.Simulator(d / 'yaffs2', d / 'bootpart.bin', binary=sim.build(), deadline_s=self.DEADLINE_S)
            board.start(settle=False)
            try:
                os.killpg(board.process.pid, signal.SIGSTOP)  # the board and both processors: a planted stall
                try:
                    with self.assertRaises(TimeoutError):
                        board.control('status', timeout=0.1)
                finally:
                    os.killpg(board.process.pid, signal.SIGCONT)
                self.assertIsNone(board._control)  # closed: the late status reply goes with it
                self.assertEqual(board.control('set cut_after 7'), {'ok': True})  # not the status reply
                self.assertIn('clock_ms', board.status())
                board.process.wait(timeout=self.DEADLINE_S + SLACK)  # the board's own deadline
                with self.assertRaisesRegex(sim.DeadlinePassed, 'stopped at its 1 s deadline'):
                    board.status()
            finally:
                board.stop()


if __name__ == '__main__':
    unittest.main()
