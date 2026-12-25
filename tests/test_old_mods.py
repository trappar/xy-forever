"""The mod files an older Open-XY left in content/ (clients/python/src/xy_forever/old_mods.py, xyf old-mods), against a
storage in memory, and the list of what Open-XY published. As clients/ts/test/old-mods.spec.ts, which has the cuts."""

import hashlib
import re
import unittest
from types import SimpleNamespace
from unittest import mock

from test_xyf import FakeDevice

from xy_forever import device_jobs, native_json, old_mods, xyf
from xy_forever import usb_proto as P

C, X = '/yaffs2/content/', '/yaffs2/xy-forever/'
FILES = {
    path: [
        [len(data), 'sha256:' + hashlib.sha256(data).hexdigest()[:32]]
        for data in (path.encode(), path.encode() + b' v2')
    ]
    for path in ('display/acid.svg', 'presets/acid/default.json', 'presets/acid/bass.json', 'aux_presets/cv/init.json')
}
LEFT = {C + path: path.encode() for path in FILES if 'bass' not in path}
KEPT = {
    C + 'presets/acid/bass.json': b'my own bass',
    C + 'display/mixer.svg': b'stock',
    C + 'dlc/pack/presets/acid/default.json': b'presets/acid/default.json',
}


def entry(name, kind, own=(), **more):
    folder = X + 'firmware/%s/' % name
    listed = ''.join('%s  %s\n' % ('0' * 64, path) for path in [*('content/' + p for p in own), 'os.ldr'])
    fields = {'type': 'firmware', 'name': name, 'version': '1', 'kind': kind, 'bytes': '2'}
    manifest = native_json.package_document({**fields, 'crc32': '0' * 8, 'sha256': '0' * 64, **more})
    return {
        folder + 'os.ldr': b'os',
        folder + 'manifest.json': manifest,
        folder + 'files.sha256': listed.encode(),
    }


class Storage(FakeDevice):
    """FakeDevice with file.hash, file.delete and file.rmdir; a folder is there while a file is in it."""

    def call(self, kind, payload, timeout=None):
        assert kind == P.ids.HASH_FILE
        data = self.files[payload[:-1].decode()]
        return 0, len(data).to_bytes(4, 'little') + hashlib.sha256(data).digest()

    def change(self, kind, path):
        if kind == P.ids.DELETE_FILE:
            del self.files[path]
        return 0, 0


def run(files, remove=False):
    """xyf old-mods over files: (exit code, its lines, the files after it)."""
    dev, lines = Storage(dict(files)), []
    args = SimpleNamespace(remove=remove, wait=1.0, verbose=False)
    with mock.patch.object(device_jobs, 'ready'), mock.patch.object(old_mods, 'published', lambda: FILES):
        code = xyf.old_mods(args, lines.append, connect=lambda *_, **__: (dev, 'port', 'hello'))
    return code, [line.removeprefix('xyf old-mods: ') for line in lines], dev.files


class OldModsTest(unittest.TestCase):
    def test_found_then_removed_and_everything_else_stays(self):
        rest = {**KEPT, **entry('opxy-121', 'official')}
        changed = '1 changed file stays'
        found = 'an older Open-XY left 3 mod files that nothing uses. --remove deletes them.'
        self.assertEqual(run({**LEFT, **rest}), (0, [found, changed], {**LEFT, **rest}))
        self.assertEqual(run({**LEFT, **rest}, remove=True), (0, ['removed 3 mod files', changed], rest))
        self.assertEqual(run(rest, remove=True)[1], ['no unused files from an older Open-XY', changed])

    def test_what_a_firmware_has_or_may_use_stays(self):
        svg = 'display/acid.svg'
        state = native_json.content_state('installed', 'opxy-121', [(svg, '0' * 64)])
        for more in (
            entry('old', 'open-xy', [svg]),
            entry('previous', 'unverified', [svg], content='found'),
            {X + 'content-state.json': state},
        ):
            files = {**LEFT, **entry('opxy-121', 'official'), **more}
            self.assertEqual(run(files, remove=True)[2], {k: v for k, v in files.items() if k not in LEFT or svg in k})
        for more, why in (
            (entry('mine', 'custom'), 'mine may use them'),
            (entry('upgrade', 'unverified'), 'upgrade may use them'),
            ({**entry('old', 'open-xy'), X + 'firmware/old/files.sha256': b'torn'}, "old's list of files is damaged"),
            ({X + 'content-state.json': native_json.content_state('switching', 'old')}, 'a content switch is unf'),
            ({X + 'job.json': b'{}'}, 'a content switch is unfinished'),
        ):
            with self.subTest(why=why):
                files = {**LEFT, **entry('opxy-121', 'official'), **more}
                code, lines, after = run(files, remove=True)
                self.assertEqual((code, after), (1, files))
                self.assertIn('failed: ' + why, lines[0])

    def test_the_published_list(self):
        """Only mods' files: never the OS's own catalog, a pack's or a user's folder, or a path deeper than a mod's."""
        files = old_mods.published()
        self.assertGreater(len(files), 600)
        for path, versions in files.items():
            self.assertRegex(
                path, r'^(display/\w+\.svg|(aux_)?presets/\w+/[a-z0-9 _-]+\.json|samples/\w+/[\w-]+\.wav)$'
            )
            self.assertTrue(all(size > 0 and re.fullmatch('sha256:[0-9a-f]{32}', sha) for size, sha in versions), path)
