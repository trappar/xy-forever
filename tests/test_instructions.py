"""xyf_dev/instructions.py, the TypeScript budgets' work count on macOS: each tree's processes, its own never, and a
count that grows with the work done. Skipped elsewhere."""

import os
import subprocess
import sys
import unittest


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
