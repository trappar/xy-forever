"""A planted hang is killed and named within its bound (clients/python/src/xy_forever/bounds.py).

pytest (tests/xyf_bounds.py): a test that sleeps past its bound is reported as HUNG: <test id> with every
thread's traceback, its xdist worker's whole process group ends (the child the test started with it), and
the run fails naming the test. scripts/dev/check.py: a step that prints nothing for its bound fails, named;
one that keeps printing goes on, and a test stuck beside others that end is still ended by its own bound. The simulator (sim.py): a
control line to a stalled board times out without putting later replies out of step, and the board's own
deadline exit is named (DeadlinePassed).
"""

import contextlib
import importlib.util
import os
import signal
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import pytest

from xyf_dev import procgroup, sim

ROOT = Path(__file__).resolve().parents[1]

# Two workers: one test stuck, the other worker's end one after another, so the step around them is never silent for its
# bound. Each worker's child starts and its pid is written at collection, before the bound's clock (set per test): a test
# that did both itself could be stopped first on a loaded host, its pid file never written. The worker xdist starts in the
# crashed one's place (gw2) starts none.
PLANTED = """import os, pathlib, subprocess, time, pytest
worker = os.environ.get('PYTEST_XDIST_WORKER')
if worker in ('gw0', 'gw1'):
    pathlib.Path('pid-' + worker).write_text(str(subprocess.Popen(['sleep', '300']).pid))
@pytest.mark.timeout(%g)
def test_stuck():
    time.sleep(300)
@pytest.mark.parametrize('n', range(6))
def test_ends(n):
    while not pathlib.Path('start').exists(): time.sleep(0.01)
    time.sleep(0.1)
"""
# The stuck test's worker and its start, on the host's monotonic clock: outermost around pytest-timeout's own wrapper, so
# just before the bound's timer starts. The bound is timed from here, never from the run's interpreter starts and
# collections, which a loaded host stretches by seconds.
PLANTED_START = """import os, time, pytest
@pytest.hookimpl(hookwrapper=True, tryfirst=True)
def pytest_runtest_protocol(item):
    if item.name == 'test_stuck':
        with open('start.part', 'w') as f:
            f.write('%s %r' % (os.environ['PYTEST_XDIST_WORKER'], time.monotonic()))
        os.replace('start.part', 'start')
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
        """The stuck test ends at its own bound (its group killed: the child its worker started gone), timed from its
        start; the step fails, naming it, with its traceback, and the other worker's tests have passed."""
        bound = 0.3  # past it, HUNG: the planted test sleeps 300 s, so less waiting proves the same
        with tempfile.TemporaryDirectory(prefix='xyf-hang-') as tmp:
            (Path(tmp) / 'test_planted.py').write_text(PLANTED % bound)
            (Path(tmp) / 'conftest.py').write_text(PLANTED_START)
            (Path(tmp) / 'pytest.ini').write_text('[pytest]\n')
            ended = {}  # the stuck worker's child: s from the test's start to its end

            def watch():
                hang_deadline = time.monotonic() + 60  # a hang bound only
                while time.monotonic() < hang_deadline:
                    if (Path(tmp) / 'start').exists():
                        worker, started = (Path(tmp) / 'start').read_text().split()
                        if gone(int((Path(tmp) / ('pid-' + worker)).read_text())):
                            ended['seconds'] = time.monotonic() - float(started)
                            return
                    time.sleep(0.01)

            watcher = threading.Thread(target=watch)
            watcher.start()
            plugins = ['-p', 'xdist', '-p', 'pytest_timeout', '-p', 'xyf_bounds', '-p', 'no:cacheprovider']
            env = {'PYTHONPATH': str(ROOT / 'tests'), 'PYTEST_DISABLE_PLUGIN_AUTOLOAD': '1'}
            try:
                result, log, _ = self.run_step(tmp, ['-m', 'pytest', *plugins, '-n', '2'], 60, env)
                watcher.join()
            finally:
                for file in Path(tmp).glob('pid-*'):  # the other worker's, and what a broken bound left
                    with contextlib.suppress(ProcessLookupError):
                        os.kill(int(file.read_text()), signal.SIGKILL)
        self.assertEqual((result['result'], result['exit']), ('fail', 1), log)
        self.assertIn('HUNG: test_planted.py::test_stuck ran past its 0.3 s bound', log)
        self.assertIn('in test_stuck', log)  # its traceback
        self.assertIn("crashed while running 'test_planted.py::test_stuck'", log)
        self.assertNotIn('printed nothing', log)
        self.assertRegex(log, '1 failed, 6 passed')
        self.assertIn('seconds', ended, "the hung test's group never ended")
        self.assertGreaterEqual(ended['seconds'], bound, log)  # not before its bound
        self.assertLess(ended['seconds'], bound + KILL_S, log)  # at it: a runner that ignored it leaves it sleeping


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
