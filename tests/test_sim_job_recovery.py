"""Automatic menu/service repair and undo, with repeated power cuts at IO boundaries; no device access."""

import hashlib
import shutil
import unittest

import pytest
import test_sim_content_switch as CS

from xy_forever import device_jobs as MS
from xy_forever import native_json, package_records
from xyf_dev import sim

Switch, UNAVAILABLE, content, LIB = CS.Switch, CS.UNAVAILABLE, CS.content, CS.LIB

JOURNAL = 'xy-forever/job.json'


def identity(root, entry):
    folder = root / LIB / entry
    metadata = folder / package_records.NATIVE
    listed = folder / 'files.sha256'
    return (
        hashlib.sha256(metadata.read_bytes()).hexdigest(),
        hashlib.sha256(listed.read_bytes()).hexdigest() if listed.exists() else '0' * 64,
    )


def intent(root, target, previous, undo=False, default=True):
    """A journal (job.json); default=False: a boot once's, which never sets the default."""
    a, b = identity(root, target), identity(root, previous)
    fields = {'target': target, 'previous': previous, 'default': bool(default), 'undo': bool(undo)}
    fields.update(target_info=a[0], target_list=a[1], previous_info=b[0], previous_list=b[1])
    return native_json.record(native_json.JOB_SCHEMA, fields)


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Recovery(Switch, unittest.TestCase):
    base = 'modbase'
    setUpClass = classmethod(CS.SyntheticSwitch.setUpClass.__func__)

    def repaired(self, target, official=False):
        self.replayed()
        self.assertEqual(MS.served(self.dev, out=lambda _: None), 0)
        self.assertEqual(self.default(), target)
        self.assertEqual(content(self.root), self.expected(None if official else target))
        self.until(lambda: not self.sim.status()['rw_open'], 'the storage closed')  # just after the cleanup

    @pytest.mark.sim
    def test_startup_finishes_then_cleans_intent_and_keeps_usb(self):
        """Kept: Power-on replay of a job journal finishes, cleans up and keeps USB."""
        previous = self.default()
        target = self.build('alpha')
        (self.root / JOURNAL).write_bytes(intent(self.root, target, previous))
        self.sim.control('power play')
        self.reconnect()
        self.repaired(target)
        self.assertEqual(self.dev.hello()[0], 0)

    def cut_at_sampled_io_boundaries(self, undo):
        """The automatic repair (undo: of an undo), measured once uncut, then cut at a sample of its IO
        boundaries (every mutating A-side operation is one; the native tests cut at every read and close too):
        each cut run powers on the exact snapshot with the boundary armed, and the next power-on repairs."""
        previous = self.default()
        target = self.build('alpha')
        if undo:
            self.switched(target)
        snapshot = self.dir / 'snapshot'
        shutil.copytree(self.root, snapshot)
        (snapshot / JOURNAL).write_bytes(intent(self.root, target, previous, undo))
        want = dict(target=previous, official=True) if undo else dict(target=target)

        def power_on_snapshot(cut_after=None):
            shutil.rmtree(self.root)
            sim.copy_seed(snapshot, self.root)
            cuts = self.sim.status()['cuts']
            if cut_after:
                self.sim.set('cut_after', cut_after)
            self.sim.control('power play')
            if cut_after:
                self.until(lambda: self.sim.status()['cuts'] > cuts, 'the armed mutation boundary', 10)
            self.reconnect()
            self.repaired(**want)

        before = self.sim.status()['storage_ops']
        power_on_snapshot()
        total = self.sim.status()['storage_ops'] - before
        self.assertGreater(total, 20)
        # A sample of 13: power cycles of one board (no simulator restart between cuts) keep it cheap.
        for at in sorted(set(range(1, total + 1, max(1, total // 12))) | {total}):
            with self.subTest(io=at):
                power_on_snapshot(at)

    @pytest.mark.gate  # sampled cuts on one board; the whole plan runs in the sweep tier
    @pytest.mark.uses('host/sim/')
    def test_repair_cut_at_sampled_io_boundaries(self):
        self.cut_at_sampled_io_boundaries(undo=False)

    @pytest.mark.gate  # sampled cuts on one board; the whole plan runs in the sweep tier
    @pytest.mark.uses('host/sim/')
    def test_undo_cut_at_sampled_io_boundaries(self):
        self.cut_at_sampled_io_boundaries(undo=True)

    @pytest.mark.gate  # a simulator sweep
    @pytest.mark.uses('host/sim/')
    def test_repeated_interrupted_replay_and_undo(self):
        previous = self.default()
        target = self.build('alpha')
        for undo in (False, True):
            with self.subTest(undo=undo):
                (self.root / JOURNAL).write_bytes(intent(self.root, target, previous, undo))
                cuts = self.sim.status()['cuts']
                self.sim.set('a_slow_ms', 20)
                self.sim.set('cut_after', 6)
                self.sim.control('power play')
                self.until(lambda: self.sim.status()['cuts'] > cuts, 'first interrupted replay', 5)
                self.sim.set('cut_after', 1)
                self.until(lambda: self.sim.status()['cuts'] > cuts + 1, 'replay interrupted again', 5)
                self.sim.set('a_slow_ms', 0)
                self.reconnect()
                self.dev.hello()
                self.repaired(previous if undo else target, official=undo)
