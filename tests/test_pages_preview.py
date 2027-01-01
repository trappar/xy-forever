"""The publisher receives untrusted files even after a successful CI run."""

import hashlib
import io
import json
import stat
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile, ZipInfo

import pages_preview

SHA = 'a' * 40


def archive(**extra):
    data = io.BytesIO()
    pin = dict(channel='preview', commit=SHA, sha256=hashlib.sha256(b'firmware').hexdigest())
    files = {
        'index.html': b'page',
        'canary/release.json': json.dumps(pin),
        'canary/os.ldr': b'firmware',
        '_headers': b'',
    }
    with ZipFile(data, 'w') as z:
        for name, body in (files | extra).items():
            z.writestr(name, body)
    return data


class PagesPreviewTest(unittest.TestCase):
    def test_fork_without_a_pull_request_in_the_event(self):
        run = dict(head_repository=dict(id=5), head_branch='topic/one', head_sha=SHA, pull_requests=[])
        head = dict(repo=dict(id=5), ref='topic/one', sha=SHA)
        pr = dict(number=42, head=head, state='open', base=dict(ref='main'))
        self.assertEqual(pages_preview.pull_number(run, [pr]), 42)
        for other in (dict(repo=None), dict(repo=dict(id=8)), dict(ref='other'), dict(sha='b' * 40)):
            self.assertIsNone(pages_preview.pull_number(run, [dict(pr, head=head | other)]))
        for change in (dict(state='closed'), dict(base=dict(ref='elsewhere'))):
            self.assertIsNone(pages_preview.pull_number(run, [pr | change]))

    def test_static_site_and_preview_pin(self):
        with tempfile.TemporaryDirectory() as tmp:
            site = Path(tmp) / 'site'
            pages_preview.unpack(archive(**{'assets/site-123.js': b'asset'}), site, SHA)
            self.assertEqual((site / 'assets/site-123.js').read_bytes(), b'asset')
            with self.assertRaises(ValueError):
                pages_preview.unpack(archive(), Path(tmp) / 'stale', 'b' * 40)
            with self.assertRaises(ValueError):
                pages_preview.unpack(archive(**{'canary/os.ldr': b'other'}), Path(tmp) / 'wrong', SHA)

    def test_rejects_paths_links_and_server_code(self):
        for name in (
            '../escape',
            '/outside',
            'x/../../y',
            'a\\b',
            '_worker.js',
            '_worker.js/index.js',
            'functions/x.js',
            'wrangler.toml',
            '_routes.json',
            '_redirects',
            'link',
        ):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as tmp:
                data = archive()
                info = ZipInfo(name)
                if name == 'link':
                    info.external_attr = stat.S_IFLNK << 16
                with ZipFile(data, 'a') as z:
                    z.writestr(info, b'path')
                with self.assertRaises(ValueError):
                    pages_preview.unpack(data, Path(tmp) / 'site', SHA)
