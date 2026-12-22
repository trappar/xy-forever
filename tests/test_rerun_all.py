"""Which changes make `mise run test-changed` run every test again: those testmon cannot see (conftest.reruns_all)."""

import unittest

from conftest import reruns_all


class RerunAllTest(unittest.TestCase):
    def test_what_testmon_cannot_see(self):
        for name in (
            'target/boot/cold_layout.hpp',
            'target/boot/file_boot_a_menu.ipp',
            'target/boot/storage_probe_entry.s',
            'tests/native/menu_test.cpp',
            'host/sim/generate.py',
            'protocol/v1.json',
        ):
            self.assertTrue(reruns_all(name), name)
        for name in ('xyf_dev/sim.py', 'tests/test_boot.py', 'native/README.md', 'docs/x.svg', 'web/src/app.ts'):
            self.assertFalse(reruns_all(name), name)
