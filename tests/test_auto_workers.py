"""`-n auto` picks workers from free cores, at most WORKERS (tests/conftest.py auto_workers)."""

import unittest

from conftest import WORKERS, auto_workers


class AutoWorkersTest(unittest.TestCase):
    def test_idle_machine_uses_its_cores_up_to_the_budgets_concurrency(self):
        self.assertEqual(auto_workers(18, 0.0), WORKERS)
        self.assertEqual(WORKERS, 6)
        self.assertEqual(auto_workers(4, 0.3), 4)

    def test_load_takes_cores_away(self):
        self.assertEqual(auto_workers(18, 13.0), 5)
        self.assertEqual(auto_workers(8, 3.6), 4)

    def test_at_least_two_and_never_more_than_cores(self):
        self.assertEqual(auto_workers(18, 40.0), 2)
        self.assertEqual(auto_workers(1, 0.0), 2)
        self.assertEqual(auto_workers(4, -1.0), 4)
