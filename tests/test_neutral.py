"""The firmware comparison uses each mode's actual build output, including in a warm worktree."""

import hashlib
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import neutral


class NeutralTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_the_candidate_is_compared_even_when_a_module_exists(self):
        (self.root / 'module.bin').write_bytes(b'module')
        self.assertIsNone(neutral.output_digest(self.root))
        (self.root / 'candidate.ldr').write_bytes(b'packaged')
        self.assertEqual(neutral.output_digest(self.root), hashlib.sha256(b'packaged').hexdigest())

    def test_a_cached_result_is_reused_and_a_changed_build_detected(self):
        mode = 'xyf-frames'
        out = self.root / mode

        def build(*args, **kwargs):
            out.mkdir()
            (out / 'candidate.ldr').write_bytes(b'built')
            return mock.Mock(returncode=0)

        with (
            mock.patch.object(neutral, 'MODES', [mode]),
            mock.patch.object(neutral.container, 'run', side_effect=build) as run,
        ):
            first = neutral.build_all(self.root, self.root, cached=True)
            self.assertEqual(first[mode], (hashlib.sha256(b'built').hexdigest(), 'ok'))
            self.assertEqual(neutral.build_all(self.root, self.root, cached=True), first)
            run.assert_called_once()
        (out / 'candidate.ldr').write_bytes(b'changed')
        self.assertNotEqual(neutral.output_digest(out), first[mode][0])
