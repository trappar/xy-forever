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

    def test_packaged_modes_compare_the_candidate_even_when_a_module_exists(self):
        (self.root / 'module.bin').write_bytes(b'module')
        self.assertIsNone(neutral.output_digest(self.root, 'xyf-product'))
        (self.root / 'candidate.ldr').write_bytes(b'packaged')
        self.assertEqual(neutral.output_digest(self.root, 'xyf-product'), hashlib.sha256(b'packaged').hexdigest())

    def test_mods_check_replaces_the_old_missing_candidate_result_and_detects_a_changed_link(self):
        mode = neutral.MODS_MODE
        out = self.root / mode
        out.mkdir()
        (out / 'neutral.txt').write_text('-\nok')

        def link(*args, **kwargs):
            out.mkdir()
            (out / 'module.bin').write_bytes(b'linked')
            return mock.Mock(returncode=0)

        with (
            mock.patch.object(neutral, 'MODES', [mode]),
            mock.patch.object(neutral.container, 'run', side_effect=link) as run,
        ):
            first = neutral.build_all(self.root, self.root, cached=True)
            self.assertEqual(first[mode], (hashlib.sha256(b'linked').hexdigest(), 'ok'))
            self.assertEqual(neutral.build_all(self.root, self.root, cached=True), first)
            run.assert_called_once()
        (out / 'module.bin').write_bytes(b'changed')
        self.assertNotEqual(neutral.output_digest(out, mode), first[mode][0])
