"""scripts/device/paces.py: an operation's window of the frame log, and the records it writes match the device's."""

import types
import unittest
import unittest.mock
from pathlib import Path

import paces

from xyf_dev.host import census

ROOT = Path(__file__).resolve().parents[1]


def log(frames=(0, 0), inputs=(0, 0), hitches=0, key=0, recent=(), frame_hist=None, input_hist=None):
    """A decoded FRM1 version 3 (census.frame_time) with series (count, at_ms) and recent [(n, at_ms, gap_ms, kind)]."""
    return dict(
        frame=dict(count=frames[0], at_ms=frames[1], histogram=list(frame_hist or [0] * 8)),
        input=dict(count=inputs[0], at_ms=inputs[1], histogram=list(input_hist or [0] * 8)),
        hitches=hitches,
        key_latency_last_ms=key,
        entries=recent[-1][0] + 1 if recent else 0,
        recent=[dict(n=n, at_ms=at, gap_ms=gap, kind=kind) for n, at, gap, kind in recent],
    )


class WindowTest(unittest.TestCase):
    def test_long_intervals_from_the_ring_and_the_still_screen_before_it_left_out(self):
        before = log((10, 1000), (500, 1990), 2, 30, [(0, 900, 60, 'input')])
        during = log(
            (12, 4000),
            (560, 4100),
            3,
            30,
            [(0, 900, 60, 'input'), (1, 3000, 2000, 'frame'), (2, 3500, 80, 'input'), (3, 4000, 1000, 'frame')],
            frame_hist=[1, 0, 0, 0, 0, 0, 0, 2],
            input_hist=[0, 495, 0, 2] + [0] * 4,
        )
        w = paces.window(before, [during], keyed=True)
        self.assertEqual((w['frames'], w['passes'], w['hitches'], w['lost']), (2, 60, 1, 0))
        self.assertEqual(w['frame']['worst'], 1000)  # 3000 - 2000 = the frame before the window: not its own
        self.assertEqual(w['frame']['histogram'][7], 1)
        self.assertEqual(w['input']['worst'], 80)
        self.assertEqual(w['key_ms'], 30)

    def test_no_long_interval_names_the_worst_bucket_and_missed_reads_are_counted(self):
        before = log((5, 100), (50, 100))
        after = log((9, 300), (80, 400), input_hist=[20, 10] + [0] * 6, frame_hist=[0, 0, 4] + [0] * 5)
        w = paces.window(before, [after])
        self.assertEqual((w['frame']['worst'], w['input']['worst'], w['key_ms']), ('<50', '<33', None))
        missed = log((5, 100), (50, 100), recent=[(n, 200 + n, 60, 'input') for n in range(40)])
        self.assertEqual(paces.window(before, [missed])['lost'], 8)

    def test_boot_keys_are_never_sent_and_lines_carry_their_time(self):
        p = paces.Paces(None, out=lambda _: None)
        for name in ('m4', 'play'):
            with self.assertRaises(AssertionError):
                p.key(name)
        self.assertEqual(paces.line_ms('b5 12.034 plan: unfinished: | it goes on'), 12034)

    def test_a_build_without_the_frame_log_is_named_not_measured(self):
        v2 = dict(version=2, presents=0)
        real = paces.host_probe.frame_log
        paces.host_probe.frame_log = lambda dev: v2
        try:
            with self.assertRaisesRegex(paces.NoLog, 'install a measuring build'):
                paces.Paces(types.SimpleNamespace(sim=None)).frames()
            f = paces.Paces(types.SimpleNamespace(sim='127.0.0.1:1,2')).frames()  # the simulator: an empty log
            self.assertEqual((f['frame']['count'], f['input']['histogram'], f['recent']), (0, [0] * 8, []))
        finally:
            paces.host_probe.frame_log = real

    def test_nothing_is_measured_while_a_job_runs(self):
        p = paces.Paces(None, out=lambda _: None)
        job = dict(phase=5, detail='presets/a')
        with (
            unittest.mock.patch.object(p, 'frames', dict),
            unittest.mock.patch.object(p, 'converge_state', lambda: dict(state=0)),
            unittest.mock.patch.object(paces.device_jobs, 'job_status', lambda dev: (0, job)),
        ):
            with self.assertRaisesRegex(paces.Failed, r'a job is running \(presets/a\)'):
                p.preflight()
            job['phase'] = paces.device_jobs.DONE
            p.preflight()

    def test_a_write_is_sent_again_while_the_device_answers_busy(self):
        """A plan's record written just after an import found its write window closing (busy)."""
        answers = [paces.P.ids.S_BUSY, paces.P.ids.S_BUSY, 0]
        p = paces.Paces(None, out=lambda _: None)
        p.dev = types.SimpleNamespace()
        with (
            unittest.mock.patch.object(paces.host_write, 'put', lambda *a, **k: answers.pop(0)),
            unittest.mock.patch.object(paces.store, 'pause', lambda *a: None),
        ):
            p.write('/yaffs2/x', b'x')
        self.assertEqual(answers, [])
        answers[:] = [paces.P.ids.S_STORAGE]
        with unittest.mock.patch.object(paces.host_write, 'put', lambda *a, **k: answers.pop(0)):
            with self.assertRaisesRegex(paces.Failed, 'storage'):
                p.write('/yaffs2/x', b'x')

    def test_records_match_the_device(self):
        converge = (ROOT / 'target/boot/converge.hpp').read_text()
        for path, text in ((paces.PLAN_RECORD, paces.PLAN_RUNNING), (paces.SETUP_RECORD, paces.SETUP_RUNNING)):
            self.assertIn('"%s"' % path, converge)
            self.assertIn('"%s\\n"' % text.decode().strip().replace('"', '\\"'), converge)
        self.assertEqual(census.frame_bucket(50), 3)
