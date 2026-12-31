"""An uninstall combines the stock check and the first read of each large file, only after confirmation."""

import hashlib
import os
import unittest
from unittest.mock import patch

import pytest
import test_sim_device_uninstall as u


@unittest.skipIf(u.UNAVAILABLE, u.UNAVAILABLE)
class StockCopies(u.UninstallBase):
    FIRST = 'a/first.wav'
    SECOND = 'a/second.wav'
    DATA = bytes(range(256)) * 257
    BLOB = 'xy-forever/blobs/' + hashlib.sha256(DATA).hexdigest()

    def setUp(self):
        # Two paths with one blob need distinct writable files, even when their sizes and bytes match.
        self.enterContext(patch.dict(u.OFFICIAL, {self.FIRST: self.DATA, self.SECOND: self.DATA}))
        self.enterContext(patch.dict(os.environ, {'XYF_SIM_WATCH_READS': '/yaffs2/' + self.BLOB}))
        super().setUp()
        self.tmp = self.root / 'xy-forever/tmp'

    def reads(self):
        return self.sim.status()['watched_reads'][0] / len(self.DATA)

    def staged(self):
        return sorted(self.tmp.glob('put-*-1210????'))

    @pytest.mark.gate
    def test_checked_once_per_path_then_restored_writable(self):
        token = self.preview()[3]
        self.assertEqual(self.staged(), [])
        before = self.reads()
        self.start_job(token)
        self.uninstalled()
        self.assertEqual(self.reads() - before, 2)
        for name in self.FIRST, self.SECOND:
            live = self.root / 'content' / name
            self.assertEqual(live.read_bytes(), self.DATA)
            self.assertEqual(live.stat().st_nlink, 1)
            self.assertTrue(live.stat().st_mode & 0o200)

    @pytest.mark.gate
    def test_tight_space_uses_the_old_path(self):
        token = self.preview(2)[3]
        self.sim.set('space', 6 << 20)
        before = self.reads()
        self.start_job(token)
        self.uninstalled()
        self.assertEqual(self.reads() - before, 4)

    def paused(self):
        token = self.preview(2)[3]
        before = self.files()
        self.sim.set('a_slow_ms', 3)
        self.start_job(token)
        self.wait(lambda: len(self.staged()) == 2, 'first file prepared', most=1)
        self.assertEqual(before, self.files())
        return before

    @pytest.mark.gate
    def test_cut_during_preparation_never_publishes_scratch(self):
        before = self.paused()
        self.sim.set('a_slow_ms', 0)
        self.sim.control('cut')
        self.connect()
        self.wait(lambda: not self.staged(), 'scratch swept')
        self.assertEqual(self.files(), before)
        self.assertEqual((self.root / self.BLOB).read_bytes(), self.DATA)
        self.start_job(self.preview(2)[3])
        self.uninstalled()

    @pytest.mark.gate
    def test_bad_readback_keeps_live_file_and_recovery(self):
        before = self.paused()
        self.staged()[0].write_bytes(bytes(len(self.DATA)))
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'bad scratch rejected')
        self.quiet()
        self.assertEqual(before, self.files())
        self.assertEqual((self.root / self.BLOB).read_bytes(), self.DATA)
        self.assertEqual(self.staged(), [])

    @pytest.mark.gate
    def test_changed_offer_discards_prepared_copies(self):
        token = self.preview(2)[3]
        # A later file is missing after confirmation.
        name = 'display/synth.svg'
        (self.root / 'content' / name).unlink()
        (self.root / 'xy-forever/blobs' / hashlib.sha256(u.OFFICIAL[name]).hexdigest()).unlink()
        before = self.files()
        self.start_job(token)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'new confirmation needed')
        self.assertIn('Restore changed', self.job()[1]['detail'])
        self.assertEqual(self.files(), before)
        self.assertEqual(self.staged(), [])
