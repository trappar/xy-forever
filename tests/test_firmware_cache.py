"""turbo.json: the firmware build's cache inputs are exactly the sources xyf_build.py hashes (own_sources), and the
cache stays local (scripts/firmware_cache.py)."""

import ast
import json
import re
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import clean
import firmware_cache

from xyf_dev.build import xyf_build
from xyf_dev.build.build_modules import BUILD_PYTHON

ROOT = Path(__file__).resolve().parents[1]
TURBO = json.loads((ROOT / 'turbo.json').read_text())
BUILD, VERIFY = '//#firmware-build', '//#firmware-verify'
WRAPPER = 'scripts/firmware_cache.py'  # the task commands: an input too


class FirmwareCache(unittest.TestCase):
    def test_inputs_are_the_build_sources(self):
        task = TURBO['tasks'][BUILD]
        matched = {str(p.relative_to(ROOT)) for g in task['inputs'] for p in ROOT.glob(g) if p.is_file()}
        self.assertEqual(matched - {WRAPPER}, set(xyf_build.own_sources()))
        self.assertIn(WRAPPER, task['inputs'])
        self.assertEqual(TURBO['globalEnv'], ['XYF_BUILD_KEY'])

    def test_python_inputs_are_what_the_build_imports(self):
        seen, todo = set(), ['xyf_build']
        while todo:
            name = todo.pop()
            if name in seen:
                continue
            seen.add(name)
            for node in ast.walk(ast.parse((ROOT / 'xy_forever' / (name + '.py')).read_text())):
                if isinstance(node, ast.ImportFrom) and node.module == 'xy_forever':
                    todo += [a.name for a in node.names if (ROOT / 'xy_forever' / (a.name + '.py')).exists()]
                elif isinstance(node, ast.ImportFrom) and (node.module or '').startswith('xy_forever.'):
                    todo.append(node.module.split('.')[1])
                elif isinstance(node, ast.Import):
                    todo += [a.name.split('.')[1] for a in node.names if a.name.startswith('xy_forever.')]
        self.assertEqual(set(BUILD_PYTHON), seen | {'__init__'})
        self.assertNotIn('xyf', BUILD_PYTHON)

    def test_ci_paths_name_the_same_python_files(self):
        wanted = {'xy_forever/%s.py' % n for n in BUILD_PYTHON}
        site = (ROOT / '.github/filters.yml').read_text().split('site:')[1].split('\npypi:')[0]
        pages = (ROOT / '.github/workflows/pages.yml').read_text()
        for text in (site, pages):
            self.assertEqual(set(re.findall(r"'(xy_forever/[^']*)'", text)), wanted)

    def test_only_build_modules_change_the_fingerprint(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree = Path(tmp)
            for name in ('target', 'native', 'third_party', 'toolchains.json', 'stock_facts.json'):
                (tree / name).symlink_to(ROOT / name)
            shutil.copytree(ROOT / 'xy_forever', tree / 'xy_forever', ignore=shutil.ignore_patterns('__pycache__'))
            before = clean.source_hashes(tree)
            (tree / 'clients/python/src/xy_forever/xyf.py').write_text('# edited\n')
            self.assertEqual(clean.source_hashes(tree), before)
            (tree / 'xyf_dev/build/xyf_stage2.py').write_text('# edited\n')
            self.assertNotEqual(clean.source_hashes(tree), before)

    def test_verify_keys_on_the_build(self):
        # Turborepo hashes a task's dependencies into its key: verify needs no source list of its own.
        verify = TURBO['tasks'][VERIFY]
        self.assertEqual(verify['dependsOn'], [BUILD])
        self.assertEqual(verify['inputs'], [WRAPPER])  # never empty: [] means every file

    def test_local_only(self):
        self.assertIs(TURBO['remoteCache']['enabled'], False)
        self.assertEqual(
            TURBO['cacheDir'], '.turbo/cache'
        )  # the fallback; firmware_cache.py points TURBO_CACHE_DIR at the main checkout's
        self.assertEqual(TURBO['tasks'][BUILD]['outputs'], ['build/product/**'])
        ignored = (ROOT / '.gitignore').read_text().splitlines()
        self.assertIn('.turbo/', ignored)
        self.assertIn('/build/', ignored)

    def test_a_run_prints_one_line_saying_where_the_output_went(self):
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(firmware_cache, 'OUT', Path(tmp)):
            (Path(tmp) / 'manifest.json').write_text(json.dumps({'image': 'bfe69f9c'}))
            hit = 'Tasks:    1 successful, 1 total\nCached:    1 cached, 1 total\n'
            line = firmware_cache.summary('build', 0, hit)
            self.assertRegex(line, r'^firmware build: .+ \(image bfe69f9c, from the cache\)$')
            self.assertIn(tmp.split('/')[-1], line)
            self.assertTrue(firmware_cache.summary('verify', 0, 'Cached:    1 cached, 2 total').endswith(', built)'))
            self.assertEqual(firmware_cache.summary('build', 1, ''), 'firmware build: FAILED (exit 1; the log above)')


if __name__ == '__main__':
    unittest.main()
