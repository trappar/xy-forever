"""scripts/web/web_canary.py: staging built canary/preview artifacts for Pages and fetching live canary in dev (#301, #477)."""

import hashlib
import json
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

import web_canary

from xyf_dev.build import release

A, B, C = ('a' * 40, 'b' * 40, 'c' * 40)
DATE = '2026-11-23T10:00:00Z'


def stable_of(data):
    return dict(web_canary.web_release.pin_of(data), notes='First preview.')


def make_artifact(folder, data, **change):
    manifest = {
        'mode': 'xyf-product',
        'version': release.VERSION,
        'candidate_sha256': hashlib.sha256(data).hexdigest(),
    }
    (Path(folder) / 'os.ldr').write_bytes(data)
    (Path(folder) / 'manifest.json').write_text(json.dumps(dict(manifest, **change)))
    return Path(folder)


class StageTest(unittest.TestCase):
    def test_stages_canary_when_image_differs_from_stable(self):
        with tempfile.TemporaryDirectory() as tmp:
            art = Path(tmp) / 'art'
            art.mkdir()
            make_artifact(art, b'newer')
            folder = Path(tmp) / 'canary'
            logged = []
            pin = web_canary.stage(
                art, stable_of(b'stable'), C, DATE, channel='canary', folder=folder, log=logged.append
            )
            self.assertEqual((pin['channel'], pin['commit'], pin['date']), ('canary', C, DATE))
            self.assertEqual((folder / 'os.ldr').read_bytes(), b'newer')
            self.assertEqual(json.loads((folder / 'release.json').read_text()), pin)

    def test_skips_canary_and_empties_folder_when_image_matches_stable(self):
        with tempfile.TemporaryDirectory() as tmp:
            art = Path(tmp) / 'art'
            art.mkdir()
            make_artifact(art, b'stable')
            folder = Path(tmp) / 'canary'
            folder.mkdir()
            (folder / 'os.ldr').write_bytes(b'old')
            (folder / 'release.json').write_text('{}')
            logged = []
            pin = web_canary.stage(
                art, stable_of(b'stable'), C, DATE, channel='canary', folder=folder, log=logged.append
            )
            self.assertIsNone(pin)
            self.assertEqual(list(folder.iterdir()), [])
            self.assertTrue(any('matches stable image' in line for line in logged))

    def test_always_stages_preview_even_when_image_matches_stable(self):
        with tempfile.TemporaryDirectory() as tmp:
            art = Path(tmp) / 'art'
            art.mkdir()
            make_artifact(art, b'stable')
            folder = Path(tmp) / 'canary'
            pin = web_canary.stage(art, stable_of(b'stable'), B, DATE, channel='preview', folder=folder)
            self.assertEqual((pin['channel'], pin['commit'], pin['date']), ('preview', B, DATE))
            self.assertEqual((folder / 'os.ldr').read_bytes(), b'stable')
            self.assertEqual(json.loads((folder / 'release.json').read_text()), pin)

    def test_refuses_bad_manifest_channel_commit_or_date(self):
        with tempfile.TemporaryDirectory() as tmp:
            art = Path(tmp) / 'art'
            art.mkdir()
            for change in ({'candidate_sha256': '0' * 64}, {'mode': 'xyf-dev'}, {'version': '9.9.9'}):
                make_artifact(art, b'first', **change)
                with self.subTest(change=change), self.assertRaises(ValueError):
                    web_canary.stage(art, stable_of(b'stable'), A, DATE, folder=Path(tmp) / 'canary')
            make_artifact(art, b'first')
            for kwargs in (
                {'channel': 'nightly'},
                {'commit': 'short'},
                {'date': '2026-11-23'},
            ):
                with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                    params = {'commit': A, 'date': DATE, 'channel': 'canary', **kwargs}
                    web_canary.stage(
                        art,
                        stable_of(b'stable'),
                        params['commit'],
                        params['date'],
                        channel=params['channel'],
                        folder=Path(tmp) / 'canary',
                    )


class WhyNotTest(unittest.TestCase):
    def test_validates_canary_and_preview_pins(self):
        for channel in ('canary', 'preview'):
            pin = web_canary.canary_pin(b'payload', C, DATE, channel=channel)
            self.assertIsNone(web_canary.why_not(pin, b'payload'))
            self.assertIsNotNone(web_canary.why_not(pin, b'other'))
        self.assertIsNotNone(web_canary.why_not(dict(web_canary.canary_pin(b'p', C, DATE), channel='stable'), b'p'))
        self.assertIsNotNone(web_canary.why_not(dict(web_canary.canary_pin(b'p', C, DATE), commit='c1'), b'p'))
        self.assertIsNotNone(web_canary.why_not(dict(web_canary.canary_pin(b'p', C, DATE), date='today'), b'p'))


class DevTest(unittest.TestCase):
    """The dev server's releases (mise run web): pinned os.ldr downloaded once, then the live site's canary."""

    def dev(self, *, release_bytes=b'stable', staged_before=None, live=None, download_error=None, fetch_error=None):
        logged = []
        downloaded = []

        def fake_download(tag, name, folder):
            downloaded.append((tag, name))
            if download_error:
                raise download_error
            (Path(folder) / name).write_bytes(release_bytes)
            return Path(folder) / name

        def fake_fetch(url):
            if fetch_error:
                raise fetch_error
            if live is None or url not in live:
                raise urllib.error.HTTPError(url, 404, 'Not Found', {}, None)
            return live[url]

        with (
            tempfile.TemporaryDirectory() as tmp,
            mock.patch.multiple(
                web_canary.web_release, PIN=Path(tmp) / 'release.json', STAGED=Path(tmp) / 'release/os.ldr'
            ),
        ):
            web_canary.web_release.PIN.write_text(json.dumps(stable_of(b'stable')))
            if staged_before is not None:
                web_canary.web_release.STAGED.parent.mkdir()
                web_canary.web_release.STAGED.write_bytes(staged_before)
            canary_dir = Path(tmp) / 'canary'
            web_canary.dev(download=fake_download, fetch=fake_fetch, folder=canary_dir, log=logged.append)
            staged = web_canary.web_release.STAGED.read_bytes() if web_canary.web_release.STAGED.exists() else None
            staged_canary = {p.name: p.read_bytes() for p in canary_dir.iterdir()} if canary_dir.exists() else {}
        return staged, staged_canary, downloaded, logged

    def test_downloads_pinned_release_once_then_fetches_live_canary(self):
        pin = web_canary.canary_pin(b'third', C, DATE, channel='canary')
        live = {
            web_canary.LIVE_CANARY + '/release.json': json.dumps(pin).encode(),
            web_canary.LIVE_CANARY + '/os.ldr': b'third',
        }
        staged, staged_canary, downloaded, logged = self.dev(live=live)
        self.assertEqual(staged, b'stable')
        self.assertEqual(staged_canary['os.ldr'], b'third')
        self.assertEqual(json.loads(staged_canary['release.json']), pin)
        self.assertEqual(downloaded, [('v%s' % release.VERSION, 'os.ldr')])
        self.assertEqual(logged, ['release: staged', 'canary: %s (image %s)' % (C[:7], pin['image'])])

        # Staged before: does not re-download release
        staged, _, downloaded, _ = self.dev(staged_before=b'stable', live=live)
        self.assertEqual(staged, b'stable')
        self.assertEqual(downloaded, [])

    def test_handles_missing_live_canary_404_and_bad_bytes(self):
        _, staged_canary, _, logged = self.dev(staged_before=b'stable', live={})
        self.assertEqual(staged_canary, {})
        self.assertEqual(logged, ['release: staged', 'canary: none'])

        # Mismatched bytes are rejected
        pin = web_canary.canary_pin(b'third', C, DATE, channel='canary')
        live = {
            web_canary.LIVE_CANARY + '/release.json': json.dumps(pin).encode(),
            web_canary.LIVE_CANARY + '/os.ldr': b'tampered',
        }
        _, staged_canary, _, logged = self.dev(staged_before=b'stable', live=live)
        self.assertEqual(staged_canary, {})
        self.assertTrue(any('live canary ignored' in line for line in logged))

    def test_degrades_gracefully_when_offline_or_gh_fails(self):
        staged, _, _, logged = self.dev(download_error=OSError('no gh'))
        self.assertIsNone(staged)
        self.assertEqual(len(logged), 1)
        self.assertIn('release not staged for the dev server', logged[0])

        staged, staged_canary, _, logged = self.dev(
            staged_before=b'stable', fetch_error=urllib.error.URLError('offline')
        )
        self.assertEqual(staged, b'stable')
        self.assertEqual(staged_canary, {})
        self.assertEqual(len(logged), 2)
        self.assertIn('canary not staged for the dev server', logged[1])


if __name__ == '__main__':
    unittest.main()
