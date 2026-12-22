"""The C++ unit tests (tests/native/*_test.cpp, doctest), in the doctest binary `uv sync` built (host/): two
runs, each about half of the work, in the gate tier (one sanitized process start per file cost too much CPU on CI). A
failure names its file and case."""

import subprocess
import unittest
from pathlib import Path

import pytest
import xyf_hosttest

ROOT = Path(__file__).resolve().parents[1]
HALF = 90  # the first run's last case, in the binary's own order; the second runs whatever comes after it


@pytest.mark.gate
class TestDoctest(unittest.TestCase):
    def test_the_first_cases(self):
        self.cases('--last=%d' % HALF)

    def test_the_other_cases(self):
        self.cases('--first=%d' % (HALF + 1))

    def cases(self, which):
        files = sorted(p.relative_to(ROOT).as_posix() for p in ROOT.glob('tests/native/*_test.cpp'))
        xyf_hosttest.used(*files)
        run = subprocess.run(
            [str(xyf_hosttest.DOCTEST), '--no-intro', '--no-version', which],
            capture_output=True,
            text=True,
            timeout=60,
        )
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
