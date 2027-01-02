"""XY Forever device modules compile freestanding with no libc/libgcc calls
(the cold link provides no memcpy, memset or division helpers)."""

import re
import tempfile
import unittest
from pathlib import Path

import pytest
from conftest import blackfin

from xyf_dev.build.compile import size_flags

ROOT = Path(__file__).resolve().parents[1]
MODULES = (
    'records/store',
    'records/manifest',
    'records/filelist',
    'records/recognise',
    'boot/library',
    'boot/catalog',
    'content/open_xy_mods',
    'ui/menu',
    'ui/menu_view',
    'ui/tutorial',
    'ui/tutorial_view',
    'platform/crc32',
    'platform/copy',
    'platform/decimal',
    'content/content',
    'content/blob',
    'content/pack_plan',
    'records/replace',
    'boot/changes',
    'spans/span_check',
    'records/state',
    'records/state_write',
    'boot/stage2',
    'usb/usb_proto',
    'ui/gfx',
    'ui/pages',
    'ui/frame',
    'link/file_engine',
)
FLAGS = [
    '-mcpu=bf707',
    '-std=gnu++17',
    '-ffreestanding',
    '-fno-exceptions',
    '-fno-rtti',
    '-fno-threadsafe-statics',
    '-fno-use-cxa-atexit',
    '-fno-asynchronous-unwind-tables',
    '-fno-unwind-tables',
    '-fno-common',
    '-fno-tree-loop-distribute-patterns',
    '-fomit-frame-pointer',
    '-nostdinc++',
    '-Wall',
    '-Werror',
    '-Wno-unused-variable',
    '-Os',
    '-fstack-usage',
]
# The OS-only .tfw extractor, tfw.check's verdict and the native codecs they
# use. The codecs' aggregate copies (and tfw_check's zeroed View) call memcpy/memset, which
# native/memory.cpp supplies; the extractor itself calls nothing outside xyf_core.
EXTRACTOR = (
    'text',
    'work',
    'tfw_os',
    'tfw',
    'tfw_check',
    'tfw_signature',
    'p224',
    'aes',
    'hash',
    'inflate',
    'ldr',
    'package_policy',
)
SUPPLIED = {'_memcpy', '_memset'}
# the hot loops in assembly beside their file
ASSEMBLY = {'inflate': {'_xyf_inflate_run'}, 'platform/crc32': {'_xyf_crc32_words'}}
SELF_CONTAINED = {'text', 'tfw_os', 'tfw_signature', 'p224', 'aes'}  # no calls outside xyf_core at all
# The signature check: its whole call tree, and the bound on its stack.
SIGNATURE = ('tfw_signature', 'p224', 'hash')
SIGNATURE_STACK = 3072
# A content pack's manifest check (sound_pack_archive.hpp): no calls outside xyf_core at all
# (no memcpy, memset or division helpers), no BSS, no recursion.
PACK_MANIFEST = ('pack_manifest',)
PACK_MANIFEST_STACK = 2048


def compiled(test, folder, names, tmp, include=False, assemble=()):
    """Compile each folder/<name>.cpp with FLAGS to <name>.s (and its .su) in tmp, in one container run (the
    toolchain is in the build image); each name in assemble is also assembled to <name>.o. Returns objdump -h of
    each assembled object."""
    commands = [
        [
            'g++',
            *FLAGS,
            *size_flags(Path(name).name),
            *(['-I', ROOT / 'target'] if include else []),
            '-S',
            ROOT / folder / (name + '.cpp'),
            '-o',
            Path(name).name + '.s',
        ]
        for name in names
    ]
    for name in assemble:
        name = Path(name).name
        commands += [['as', '-mcpu=bf707', '-o', name + '.o', name + '.s'], ['objdump', '-h', name + '.o']]
    results = blackfin(test, commands, tmp)
    return {name: results[len(names) + 2 * n + 1][1] for n, name in enumerate(assemble)}


@pytest.mark.gate
@pytest.mark.toolchain
class FreestandingTest(unittest.TestCase):
    def test_no_library_calls_and_small_stacks(self):
        with tempfile.TemporaryDirectory(prefix='xyf-free-') as tmp:
            compiled(self, 'target', MODULES, tmp, include=True)
            for name in MODULES:
                text = (Path(tmp) / (Path(name).name + '.s')).read_text()
                calls = set(re.findall(r'\bcall\s+(_[A-Za-z0-9_.]+)', text))
                external = {c for c in calls if not c.startswith('__Z')}
                self.assertEqual(external, ASSEMBLY.get(name, set()), name)
                self.assertNotRegex(text, r'\.(bss|lcomm|comm)\b', name + ' uses BSS (no zero-init in the cold link)')
                usage = (Path(tmp) / (Path(name).name + '.su')).read_text().splitlines()
                worst = max(int(line.split('\t')[1]) for line in usage)
                self.assertLess(worst, 1024, name)

    def test_tfw_extractor_is_freestanding(self):
        with tempfile.TemporaryDirectory(prefix='xyf-free-native-') as tmp:
            compiled(self, 'native', EXTRACTOR, tmp)
            for name in EXTRACTOR:
                text = (Path(tmp) / (name + '.s')).read_text()
                calls = set(re.findall(r'\bcall\s+(_[A-Za-z0-9_.]+)', text))
                external = {c for c in calls if not c.startswith('__Z')}
                self.assertLessEqual(
                    external, set() if name in SELF_CONTAINED else SUPPLIED | ASSEMBLY.get(name, set()), name
                )
                self.assertNotRegex(text, r'\.(bss|lcomm|comm)\b', name + ' uses BSS')
                for line in (Path(tmp) / (name + '.su')).read_text().splitlines():
                    function, size = line.split('\t')[:2]
                    self.assertLess(int(size), 1024, function)

    def test_signature_check_stack_is_bounded(self):
        """No recursion anywhere in the signature check's modules, so the sum of all their
        frames bounds the stack of any call chain through them."""
        total, graph = 0, {}
        with tempfile.TemporaryDirectory(prefix='xyf-free-signature-') as tmp:
            compiled(self, 'native', SIGNATURE, tmp)
            for name in SIGNATURE:
                function = None
                for line in (Path(tmp) / (name + '.s')).read_text().splitlines():
                    label = re.match(r'(_[A-Za-z0-9_.]+):$', line)
                    if label:
                        function = label.group(1)
                        graph.setdefault(function, set())
                    call = re.search(r'\bcall\s+(_[A-Za-z0-9_.]+)', line)
                    if call and function:
                        graph[function].add(call.group(1))
                total += sum(int(line.split('\t')[1]) for line in (Path(tmp) / (name + '.su')).read_text().splitlines())
        self.assert_no_recursion(graph)
        self.assertLess(total, SIGNATURE_STACK)

    def test_pack_manifest_is_freestanding(self):
        """Cross-compile check (compile and assemble only; nothing is linked into a firmware build)."""
        total, graph = 0, {}
        with tempfile.TemporaryDirectory(prefix='xyf-free-packs-') as tmp:
            heads = compiled(self, 'native', PACK_MANIFEST, tmp, assemble=PACK_MANIFEST)
            for name in PACK_MANIFEST:
                text = (Path(tmp) / (name + '.s')).read_text()
                function = None
                for line in text.splitlines():
                    label = re.match(r'(_[A-Za-z0-9_.]+):$', line)
                    if label:
                        function = label.group(1)
                        graph.setdefault(function, set())
                    call = re.search(r'\bcall\s+(_[A-Za-z0-9_.]+)', line)
                    if call and function:
                        graph[function].add(call.group(1))
                frames = [int(line.split('\t')[1]) for line in (Path(tmp) / (name + '.su')).read_text().splitlines()]
                total += sum(frames)
                calls = set(re.findall(r'\bcall\s+(_[A-Za-z0-9_.]+)', text))
                self.assertEqual({c for c in calls if not c.startswith('__Z')}, set(), name)
                self.assertNotRegex(text, r'\.(bss|lcomm|comm)\b', name + ' uses BSS')
                self.assertLess(max(frames), 1024, name)
                for row in heads[name].splitlines():
                    f = row.split()
                    if len(f) > 2 and f[1].startswith(('.data', '.bss')):
                        self.assertFalse(int(f[2], 16), name + ' ' + f[1])
        self.assert_no_recursion(graph)
        self.assertLess(total, PACK_MANIFEST_STACK)

    def assert_no_recursion(self, graph):
        state = {}

        def visit(function, path):
            self.assertNotEqual(state.get(function), 'open', 'recursion: ' + ' -> '.join(path + [function]))
            if state.get(function) == 'done':
                return
            state[function] = 'open'
            for callee in graph.get(function, ()):
                visit(callee, path + [function])
            state[function] = 'done'

        for function in graph:
            visit(function, [])


if __name__ == '__main__':
    unittest.main()
