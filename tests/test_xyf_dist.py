"""The developer package (scripts/dev/xyf_dist.py, clients/python/; #284): it imports only itself, the standard library
and its third-party packages, never the repository's tooling (xyf_dev) or scripts; and its versions. The build, the
install on Python 3.11 and the run against a stand-in OP-XY are CI's (the Python package job in
.github/workflows/ci.yml), not the suite's."""

import json
import sys
import unittest
from pathlib import Path

import pytest
import python_imports as I
import xyf_dist as D

ROOT = Path(__file__).resolve().parents[1]
# The third-party packages the package imports (clients/python/pyproject.toml's dependencies), by import name.
THIRD_PARTY = {
    'serial': 'pyserial',
    'rtmidi': 'python-rtmidi, on Windows (midi_menu.py)',
    'usb': 'pyusb, when installed (mtp_read.py: MTP)',
}


@pytest.mark.uses('scripts/dev/xyf_dist.py')
class ContentsTest(unittest.TestCase):
    def test_it_imports_only_itself_the_standard_library_and_its_dependencies(self):
        """Every import, a function's too: an installed xyf has nothing else."""
        for path in sorted(I.PACKAGES['xy_forever'].glob('*.py')):
            for name in I.imports(path):
                top = name.split('.')[0]
                self.assertTrue(
                    top == 'xy_forever' or top in sys.stdlib_module_names or top in THIRD_PARTY,
                    '%s imports %s: the published package imports only itself, the standard library and its '
                    'dependencies (THIRD_PARTY)' % (path.relative_to(ROOT), name),
                )
                if top == 'xy_forever':
                    self.assertIsNotNone(I.module_file(name), '%s imports %s: no such module' % (path.name, name))

    def test_the_facts_it_carries(self):
        """dev_entry's stock OS 1.2.1 pin and the cold policy are the repository's."""
        import re

        from xy_forever import dev_entry
        from xyf_dev.build import xyf_build

        facts = json.loads((ROOT / 'pins/stock_facts.json').read_text())
        found = [v for v in _walk(facts) if v.get('sha256') == dev_entry.STOCK_SHA256]
        self.assertEqual([v['bytes'] for v in found], [dev_entry.STOCK_BYTES])
        cold = (
            (ROOT / 'target/boot/cold_policy.inc')
            .read_text()
            .replace('XYF_STACK_END', '%#xu' % xyf_build.WIDE_STACK_END)
        )
        for name, ranges in (('allowed', dev_entry.ALLOWED), ('protected_ranges', dev_entry.PROTECTED)):
            body = cold[cold.index('const Range %s[] = {' % name) :]
            body = body[: body.index('};')]
            found = [(int(a, 16), int(b, 16)) for a, b in re.findall(r'\{(0x[0-9a-fA-F]+)u, (0x[0-9a-fA-F]+)u\}', body)]
            self.assertEqual(tuple(found), ranges, name)


def _walk(value):
    """Every dict inside value."""
    if isinstance(value, dict):
        yield value
        for v in value.values():
            yield from _walk(v)
    elif isinstance(value, list):
        for v in value:
            yield from _walk(v)


class VersionTest(unittest.TestCase):
    def test_next_normal_version(self):
        self.assertEqual(D.next_version((0, 1, 0), []), (0, 1, 0))  # nothing published: the floor
        self.assertEqual(D.next_version((0, 1, 0), [(0, 1, 0)]), (0, 1, 1))  # published: the patch after it
        self.assertEqual(D.next_version((0, 2, 0), [(0, 1, 0), (0, 1, 3)]), (0, 2, 0))  # a raised floor wins
        self.assertEqual(D.parse('0.1.0'), (0, 1, 0))
        self.assertIsNone(D.parse('0.1.0rc1'))

    def test_an_unknown_base_counts_as_changed(self):
        self.assertTrue(D.changed(None))
        self.assertTrue(D.changed(D.ZERO))

    def test_the_newest_dev_version_and_its_commit(self):
        """A push to main diffs against the commit of the newest dev version on PyPI, not the push's previous commit."""
        self.assertEqual(D.newest_dev(['0.1.2', '0.1.3.dev99', '0.1.3.dev254', '0.1.3.dev100', '0.1.3rc1']), 254)
        self.assertIsNone(D.newest_dev(['0.1.0', '0.1.1']))
        head = int(D.git('rev-list', '--count', 'HEAD'))  # CI's checkout is shallow: HEAD alone may be there
        self.assertEqual(D.commit_at(head), D.git('rev-parse', 'HEAD'))
        self.assertIsNone(D.commit_at(head + 1))


if __name__ == '__main__':
    unittest.main()
