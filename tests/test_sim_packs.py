"""Install and remove plain sound packs from the inbox without touching other content."""

import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import pytest
from sim_base import CATALOG, OFFICIAL, UNAVAILABLE, Menu, official_text, stock

from xy_forever import package_store
from xyf_dev.host import xyf_host as host


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PackChanges(Menu, unittest.TestCase):
    base = 'modbase'

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-simpacks-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.seed_base(stock(), CATALOG, official_text(OFFICIAL))

    def seed_pack(self, pack_id='fixture'):
        folder = self.root / 'xy-forever/inbox' / pack_id
        folder.mkdir(parents=True)
        (folder / 'manifest.json').write_text(json.dumps(dict(name='Test Sounds', folder=pack_id, version='1.0')))
        media = folder / 'samples/kits/one/hand.wav'  # six folders below yaffs2
        media.parent.mkdir(parents=True)
        media.write_bytes(b'RIFF' + bytes(range(128)))
        return folder

    def packs(self, *args):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = host.main(['--sim', self.sim.address, 'packs', *args])
        return code, out.getvalue()

    @pytest.mark.gate  # a simulator sweep
    @pytest.mark.uses('host/sim/')
    def test_renamed_away_before_interrupted_cleanup(self):
        self.seed_pack()
        self.dev.t.close()  # Each CLI invocation opens and closes its own simulator connection.
        self.assertEqual(self.packs('install', 'fixture', '--yes')[0], 0)
        with patch.object(package_store.Session, 'erase', side_effect=OSError('interrupted')):
            code, out = self.packs('remove', 'fixture', '--yes')
        self.assertEqual(code, 0, out)
        self.assertIn('cleanup pending: interrupted', out)
        self.assertFalse((self.root / 'content/dlc/fixture').exists())
        self.assertTrue((self.root / 'content/op1_factory.json').is_file())
