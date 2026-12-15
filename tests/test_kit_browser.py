"""The web app's kit split (web/src/kit/split.ts, run under Node by web/scripts/kit-split.ts) against its host
reference, xy_forever/modkit.py split: the same packages byte for byte, and the refusals of what the packages or the
OP-XY cannot carry (Open-XY's own checks are its builder's, openKit).

The synthetic kits of tests/test_modkit.py and tests/test_modpatch.py (capability edits, settings extensions) run in
the gate tier with the hosts' stand-in content and the kit taken as it is. The published Open-XY 0.0.7 kit (private
fixtures) runs, when present with its SDK in the open-xy upstream clone, with Open-XY's builder of that release: the
host's from the upstream commit, the script's the vendored copy (checked unchanged against that commit; the app loads
it from Open-XY), and the 0.0.6 kit refused by the 0.0.7 builder (another firmware profile). A newer kit offering its
new entry (the same code reads whatever kit it is given; the app fetches it at run time) is the synthetic kit with and
without its last machine. The script prints each file's SHA-256 and writes nothing (thousands of files per kit)."""

import base64
import copy
import gzip
import hashlib
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import pytest
import test_modkit as TK
import test_modpatch as TP
import web_open_xy

from xy_forever import modkit as M
from xy_forever import paths

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = 'web/scripts/kit-split.ts'
USES = ('web/scripts/kit-split.ts', 'web/src/kit/', 'web/src/vendor/open-xy/', 'scripts/web_open_xy.py')
SOURCE = 'https://github.com/example/sdk@abc'
KIT_007 = paths.FIXTURES / 'open-xy-kit-0.0.7.json.gz'  # https://open-xy.com/kit.json.gz on 2026-11-23
KIT_007_SHA256 = 'e971adfaf1a541b1e500cb40cd3abca38e74f0a40c9d3b7c8fedd7388c83c354'
SDK_007 = '28dd1a2e36599108c5eecf1a03f3b28601e50b39'  # open-xy v0.0.7: the kit's SDK, the app's vendored builder
SOURCE_007 = 'https://github.com/etcetc000/open-xy@' + SDK_007
VENDORED = {
    'builder/core.mjs': 'web/src/vendor/open-xy/builder/core.mjs',
    'sdk/browser/graphics.mjs': 'web/src/vendor/open-xy/sdk/browser/graphics.mjs',
    'tooling/default_preset.json': 'web/src/vendor/open-xy/tooling/default_preset.json',
}


def node_split(kits, assets=(), sdk_source=SOURCE, refill=(), core=None):
    """One line per kit from the script: {generation, files: {path: SHA-256}} or {error}. refill: (profile, catalog)
    files; core: another release's builder/core.mjs (the vendored one by default)."""
    cmd = ['node', SCRIPT, '--sdk-source', sdk_source]
    cmd += ['--profile', str(refill[0]), '--catalog', str(refill[1])] if refill else []
    cmd += ['--core', str(core)] if core else []
    cmd += [a for kit in kits for a in ('--kit', str(kit))] + [a for f in assets for a in ('--assets', str(f))]
    run = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    assert run.returncode == 0, run.stderr[-2000:]
    return [json.loads(line) for line in run.stdout.splitlines()]


def digests(root):
    """{path: SHA-256} of a generation folder's files: what the script prints for its split."""
    root = Path(root)
    return {
        p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in root.rglob('*')
        if p.is_file()
    }


def write_json(path, value):
    path.write_text(json.dumps(value))
    return path


def capability_kit():
    return TP.capability_kit(TP.stock())


def with_profile(kit, change):
    change(kit['profile'])
    kit['profileSource'] = base64.b64encode(json.dumps(kit['profile']).encode()).decode()
    return kit


def refusals():
    """(name, kit, the message both sides give)."""
    out = [
        (
            'edit kind',
            with_profile(TK.synthetic_kit(), lambda p: p['patches'][0].update(kind='relocate')),
            'unknown edit kind',
        ),
    ]
    kit = TK.synthetic_kit()
    o = next(o for o in kit['objects'] if o['name'] == 'alpha/voice.o')
    o.update(TK.entry(o['name'], TK.obj(['alpha_register'], ['beta_register']), owner=o['owner']))
    out.append(('import', kit, 'not SDK or runtime exports'))
    kit = TK.synthetic_kit()
    kit['machines'].append(copy.deepcopy(kit['machines'][0]))
    out.append(('duplicate', kit, 'duplicate machine ids'))
    kit = capability_kit()
    kit['extensions'][-1]['settings']['release_floor']['value'] = -67
    out.append(('floor', kit, 'invalid extension release floor'))
    kit = capability_kit()
    out.append(('limit', with_profile(kit, lambda p: p['patches'][-1].update(length=4)), 'invalid limit before'))
    kit = capability_kit()
    out.append(
        ('service', with_profile(kit, lambda p: p['patches'][-1].update(service='nowhere')), 'undeclared limit service')
    )
    return out


@pytest.mark.gate
@pytest.mark.uses(*USES)
@unittest.skipUnless(shutil.which('node'), 'Node absent')
class Synthetic(unittest.TestCase):
    def test_packages_and_refusals_match_the_host(self):
        """One Node run for every kit (its start is most of the time). older: the kit before its last machine came,
        another generation without that machine's package."""
        with tempfile.TemporaryDirectory(prefix='xyf-kit-browser-') as tmp:
            work = Path(tmp)
            kits, assets, refs = [], [], []
            newer = TK.synthetic_kit()
            late = newer['machines'][-1]['id']
            older = copy.deepcopy(newer)
            older['machines'].pop()
            older['objects'] = [o for o in older['objects'] if o.get('owner') != late]
            for name, kit, finish in (
                ('modkit', newer, TK.finish),
                ('older', older, TK.finish),
                ('limits', capability_kit(), TP.finish),
            ):
                path = write_json(work / (name + '.json'), kit)
                refs.append(Path(M.split_kit(path, work / 'py' / name, finish=finish, sdk_source=SOURCE)['root']))
                given = {i: {p: base64.b64encode(d).decode() for p, d in f.items()} for i, f in finish(kit).items()}
                kits.append(path)
                assets.append(write_json(work / (name + '-assets.json'), given))
            cases = refusals()
            for name, kit, pattern in cases:
                path = write_json(work / ('refused-%s.json' % name.replace(' ', '-')), kit)
                with self.subTest(host=name), self.assertRaisesRegex(M.KitError, pattern):
                    M.analyse(M.load_kit(path))
                kits.append(path)
                assets.append(assets[0])
            results = node_split(kits, assets)
            for ref, result in zip(refs, results):
                with self.subTest(kit=ref.name):
                    self.assertEqual(result.get('generation'), ref.name, result)
                    self.assertEqual(result['files'], digests(ref))
            self.assertNotEqual(refs[0].name, refs[1].name)
            self.assertNotIn(late, {p.name for p in refs[1].iterdir()})
            self.assertIn(late, {p.name for p in refs[0].iterdir()})
            for (name, _kit, pattern), result in zip(cases, results[len(refs) :]):
                with self.subTest(browser=name):
                    self.assertRegex(result.get('error', ''), pattern)


def published_kit_ready():
    if not (shutil.which('node') and KIT_007.is_file() and (paths.OPEN_XY_UPSTREAM / '.git').exists()):
        return False
    probe = ['git', '-C', str(paths.OPEN_XY_UPSTREAM), 'cat-file', '-e', SDK_007 + '^{commit}']
    return subprocess.run(probe, capture_output=True).returncode == 0 and M.sha256(KIT_007.read_bytes()) == (
        KIT_007_SHA256
    )


@pytest.mark.gate
@pytest.mark.uses(*USES)
@unittest.skipUnless(
    published_kit_ready(),
    'the published 0.0.7 kit (private fixtures), Node or the open-xy upstream clone at %s absent' % SDK_007[:7],
)
class PublishedKit(unittest.TestCase):
    def test_published_kit(self):
        """The host's and the app's packages of the published kit, as published and as this site pins it."""
        paths.SESSIONS.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='kit-browser-', dir=paths.SESSIONS) as tmp:
            work = Path(tmp)
            raw = gzip.decompress(KIT_007.read_bytes())
            kit = work / 'kit.json'
            kit.write_bytes(raw)
            ref = Path(M.split_kit(kit, work / 'py', paths.OPEN_XY_UPSTREAM, SOURCE_007, sdk_commit=SDK_007)['root'])
            expected = digests(ref)
            kits = [KIT_007] + [k for k in (paths.PUBLISHED_KIT,) if k.is_file()]  # 0.0.6: another profile
            result, *other = node_split(kits, (), SOURCE_007)
            for upstream, vendored in VENDORED.items():
                with self.subTest(vendored=upstream):
                    show = ['git', '-C', str(paths.OPEN_XY_UPSTREAM), 'show', '%s:%s' % (SDK_007, upstream)]
                    copied = (ROOT / vendored).read_bytes()
                    if vendored.endswith('.mjs'):
                        copied = copied.split(b'\n', 1)[1]  # its "copied from" line
                    self.assertEqual(copied, subprocess.run(show, capture_output=True, check=True).stdout)
            self.assertEqual(result.get('generation'), ref.name, result)
            self.assertEqual(result['files'], expected)
            for refused in other:
                self.assertRegex(refused.get('error', ''), 'builder refused the kit: Firmware edit profile', refused)
            # #183: the site's pinned kit (teenage engineering's parts stripped), refilled as the app refills it from
            # Open-XY's repository (the published kit's own profile and catalog: the same bytes, by SHA-256)
            published = json.loads(raw)
            stripped = work / 'stripped.json'
            stripped.write_bytes(web_open_xy.strip(raw))
            profile = work / 'profile.json'
            profile.write_bytes(base64.b64decode(published['profileSource']))
            catalog = work / 'op1_factory.json'
            catalog.write_bytes(base64.b64decode(published['stockCatalog']))
            self.assertEqual(web_open_xy.sha256(profile.read_bytes()), web_open_xy.PROFILE[1])
            self.assertEqual(web_open_xy.sha256(catalog.read_bytes()), web_open_xy.CATALOG[1])
            (pinned,) = node_split([stripped], (), SOURCE_007, (profile, catalog))
            self.assertEqual(pinned.get('generation'), ref.name, pinned)
            self.assertEqual(pinned['files'], expected)
            self.assertEqual(len({path.split('/')[0] for path in pinned['files'] if '/' in path}), 102)


KIT_008 = paths.FIXTURES / 'open-xy-kit-0.0.8-beta.json.gz'  # https://beta.open-xy.com/kit.json.gz on 2026-12-10
KIT_008_SHA256 = '6a7c4d3174bab780e51a5ab918ed3a8e7ee401276d78c9a7ad278a3cfd985217'
SDK_008 = 'eac6c5345cedcc143b86c9873f7dbcd6de1b0999'  # open-xy staging: the beta site's builder (core.mjs) and kit
SOURCE_008 = 'https://github.com/etcetc000/open-xy@' + SDK_008


def next_kit_ready():
    if not (shutil.which('node') and KIT_008.is_file() and (paths.OPEN_XY_UPSTREAM / '.git').exists()):
        return False
    probe = ['git', '-C', str(paths.OPEN_XY_UPSTREAM), 'cat-file', '-e', SDK_008 + '^{commit}']
    return subprocess.run(probe, capture_output=True).returncode == 0 and M.sha256(KIT_008.read_bytes()) == (
        KIT_008_SHA256
    )


@pytest.mark.gate
@pytest.mark.uses(*USES)
@unittest.skipUnless(
    next_kit_ready(),
    'the Open-XY 0.0.8 beta kit (private fixtures), Node or the open-xy upstream clone at %s absent' % SDK_008[:7],
)
class NextKit(unittest.TestCase):
    def test_next_kit(self):
        """Open-XY's next kit (the beta site's 0.0.8, split by its own builder as the app loads it): the host's and the
        app's packages are the same bytes; the extension that needs build steps the OP-XY lacks (cpu) is skipped with
        its reason; the native assembly links and patches a sample of its selections as core.mjs does
        (xy_forever/modpatch.py prove)."""
        from xy_forever import modlink as L
        from xy_forever import modpatch as P

        paths.SESSIONS.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='kit-browser-', dir=paths.SESSIONS) as tmp:
            work = Path(tmp)
            kit = work / 'kit.json'
            kit.write_bytes(gzip.decompress(KIT_008.read_bytes()))
            report = M.split_kit(kit, work / 'py', paths.OPEN_XY_UPSTREAM, SOURCE_008, sdk_commit=SDK_008)
            ref = Path(report['root'])
            self.assertEqual(set(report['skipped']), {'cpu'})
            sdk = M.sdk_tree(paths.OPEN_XY_UPSTREAM, SDK_008, work)
            (result,) = node_split([KIT_008], (), SOURCE_008, core=sdk / 'builder/core.mjs')
            self.assertEqual(result.get('generation'), ref.name, result)
            self.assertEqual(result['files'], digests(ref))
            self.assertNotIn('ext-cpu', {p.name for p in ref.iterdir()})
            # The device's whole assembly (link, edits.bin v3 patch, content) against core.mjs: a selection using the
            # shared hooks and limits, and the two core.mjs refuses (the base is not a known one until Open-XY
            # releases it). `modkit prove-patch --unverified` runs every selection.
            names = ('linked+all-extensions', 'one+drumline_page', 'all', 'one+sample_studio')
            picked = [s for s in L.selections(ref) if s[0] in names]
            rows = P.prove(ref, sdk, TK.CATALOG, TK.STOCK, scratch=work, selections=picked, unverified=True)
            self.assertEqual(sorted(r['selection'] for r in rows), sorted(names))
            for row in rows:
                with self.subTest(selection=row['selection']):
                    self.assertTrue(P.proven(row, unverified=True), row)
            refused = {r['selection']: r['link'] for r in rows if r.get('error')}
            self.assertEqual(refused, {'all': 'capacity', 'one+sample_studio': 'needs_samples'})


if __name__ == '__main__':
    unittest.main()
