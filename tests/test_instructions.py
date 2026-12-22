"""xyf_dev/instructions.py, the TypeScript budgets' work count on macOS: each tree's processes, its own never, and a
count that grows with the work done. And the tests' budgets' count of the commands a test runs. Skipped elsewhere."""

import os
import subprocess
import sys
import unittest

from xyf_dev import instructions


@unittest.skipUnless(sys.platform == 'darwin', 'proc_pid_rusage: macOS only')
class InstructionsTest(unittest.TestCase):
    def test_counts_each_tree_and_grows_with_work(self):
        child = subprocess.Popen([sys.executable, '-c', 'import sys; sys.stdin.read()'], stdin=subprocess.PIPE)
        self.addCleanup(child.wait)
        self.addCleanup(child.stdin.close)
        sampler = subprocess.Popen(
            [sys.executable, '-m', 'xyf_dev.instructions'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
        )
        self.addCleanup(sampler.wait)
        self.addCleanup(sampler.stdin.close)

        def sample(*roots):
            sampler.stdin.write(' '.join(map(str, roots)) + '\n')
            sampler.stdin.flush()
            counts = {}
            for line in iter(sampler.stdout.readline, '\n'):
                pid, count = map(int, line.split())
                counts[pid] = count
            return counts

        me = os.getpid()
        before = sample(me)
        self.assertIn(me, before)
        self.assertIn(child.pid, before)  # a descendant
        self.assertNotIn(sampler.pid, before)  # never the sampler itself, though a child here
        sum(i * i for i in range(200_000))
        self.assertGreater(sample(me)[me], before[me])
        self.assertEqual(sample(2**22 + 1), {})  # no such process: an empty reply

    def test_a_command_counts_once_however_it_is_waited_for(self):
        """tests/conftest.py turned count_commands() on."""
        command = ['/bin/sh', '-c', 'i=0; while [ $i -lt 1000 ]; do i=$((i+1)); done']

        def polled():
            child = subprocess.Popen(command)
            while child.poll() is None:
                pass
            child.poll()
            child.wait()

        def used(run):
            before = dict(instructions.COMMANDS)
            run()
            return [instructions.COMMANDS[key] - before[key] for key in ('instructions', 'cpu_s')]

        once, cpu_s = used(lambda: subprocess.Popen(command).wait())
        self.assertGreater(once, 20e6)
        self.assertGreater(cpu_s, 0)
        for run in (
            lambda: subprocess.run(command, check=True),
            lambda: subprocess.run(command, check=True, capture_output=True, timeout=60),
            polled,
        ):
            self.assertAlmostEqual(used(run)[0] / once, 1, delta=0.3)
