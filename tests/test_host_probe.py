"""xyf-host inputs, frames and space: the menu's input log and frame times decoded from diag.status, and the
watch printing each new event once; the measuring build's frame log (frame intervals, input gaps, hitches, the ring)."""

import re
import struct
import unittest
import unittest.mock
from pathlib import Path

from xy_forever import usb_proto as P
from xyf_dev.host import census, host_probe

ROOT = Path(__file__).resolve().parents[1]


def block(magic, data):
    return struct.pack('<II', magic, len(data)) + data


def input_log(events, count=None):
    """An INP1 block: events (ms, what) logged in order; count: events ever logged (default len(events))."""
    count = len(events) if count is None else count
    slots = [(0, 0)] * census.INPUT_EVENTS
    for i, event in zip(range(count - len(events), count), events):
        slots[i % census.INPUT_EVENTS] = event
    body = struct.pack('<4I', census.INPUT_MAGIC, 1, count, 0) + b''.join(struct.pack('<II', *e) for e in slots)
    return block(census.INPUT_MAGIC, body)


def press(key, ms, pressed=True, injected=False):
    return ms, (1 if pressed else 0) | (0x80 if injected else 0) | key << 8


def turn(knob, change, ms):
    return ms, 2 | knob << 8 | (change & 0xFFFF) << 16


V2_FIELDS = [census.FRAMES_MAGIC, 2, 5, 3125, 2750, 3500, 5625, 5500, 5750, 8750, 8500, 9375, 1, 2]


def frames_v3(frame=(0, 0, 0, 0, [0] * 8), input=(0, 0, 0, 0, [0] * 8), tail=(0, 0, 0, 0), recent=()):
    """An FRM1 version 3 block: the version 2 fields, the series (count, at_ms, last_ms, max_ms, histogram), tail
    (hitches, key_ms, key latency last, max), recent [(n, at_ms, gap_ms, kind)] written so far (entries: the last n + 1)."""
    ring = [(0, 0, 0)] * census.FRAME_RING
    for n, at, gap, kind in recent:
        ring[n % census.FRAME_RING] = (at, gap, kind)
    body = struct.pack('<14I', census.FRAMES_MAGIC, 3, *V2_FIELDS[2:])
    for count, at, last, high, hist in (frame, input):
        body += census.SERIES.pack(count, at, last, high, *hist)
    body += census.LOG_TAIL.pack(*tail, recent[-1][0] + 1 if recent else 0)
    body += b''.join(census.ENTRY.pack(*e) for e in ring)
    return block(census.FRAMES_MAGIC, body)


class Device:
    def __init__(self, *bodies, proto=P.ids.VERSION):
        self.bodies = list(bodies)
        self.hello_info = P.Hello('XYF1;proto=%s;cmds=%032x' % (proto, 1 << P.ids.STORAGE_SPACE))

    def call(self, command, payload=b'', timeout=None):
        if command == P.STATUS:
            return 0, self.bodies.pop(0) if len(self.bodies) > 1 else self.bodies[0]
        assert command == P.ids.STORAGE_SPACE
        storage = {struct.pack('<I', 1): 0, struct.pack('<II', 1, 0): 0, struct.pack('<II', 1, 1): 1}[payload]
        return 0, struct.pack('<IQ', 1, (3, 5)[storage] * 2**20)


class HostProbeTest(unittest.TestCase):
    def run_lines(self, fn, *args, **kwargs):
        out = []
        self.assertEqual(fn(*args, out=out.append, **kwargs), 0)
        return out

    def test_events_name_keys_knob_clicks_and_turns(self):
        other = block(0x31424E4B, b'\0' * 80)  # another block first: found by magic
        events = [press(9, 1000), press(9, 2300, False), press(11, 2400, injected=True), turn(4, -3, 2500)]
        lines = self.run_lines(host_probe.inputs, Device(other + input_log(events)), False)
        self.assertEqual(lines[0], '4 events logged since the menu started')
        self.assertEqual(
            [line.split(None, 2)[2] for line in lines[1:]],
            ['key 9 press', 'key 9 release', 'key 11 (knob 2 click) press (host)', 'knob id 4 turn -3'],
        )

    def test_a_full_ring_keeps_the_last_events_oldest_first(self):
        events = [press(k % 80, k) for k in range(40)]
        count, decoded = census.input_events(input_log(events[-census.INPUT_EVENTS :], count=40)[8:])
        self.assertEqual(count, 40)
        self.assertEqual([e['ms'] for e in decoded], list(range(8, 40)))

    def test_watch_prints_each_new_event_once_and_names_a_gap(self):
        first = input_log([press(9, 10)])
        second = input_log([press(9, 10), press(9, 20, False)])
        later = [press(5, 100 + i) for i in range(40)]  # 38 more than the ring holds between two reads
        third = input_log(later[-census.INPUT_EVENTS :], count=42)
        reads = iter([None, None, KeyboardInterrupt])

        def sleep(_):
            step = next(reads)
            if step:
                raise step()

        out = []
        with self.assertRaises(KeyboardInterrupt):
            host_probe.inputs(Device(first, second, third), True, out=out.append, sleep=sleep)
        self.assertEqual(out[1:3], ['      10 ms  key 9 press', '      20 ms  key 9 release'])
        self.assertEqual(out[3], '(8 events came faster than this read them)')
        self.assertEqual(len(out), 4 + census.INPUT_EVENTS)

    def test_frames_in_microseconds_and_the_whole_present_as_the_frame_cost(self):
        # units of 1024 cycles (2.56 us): draw, transfer, present (each last/min/max), then wait last/max
        lines = self.run_lines(host_probe.frames, Device(block(census.FRAMES_MAGIC, struct.pack('<14I', *V2_FIELDS))))
        self.assertEqual(lines[0], 'frames measured: 5')
        self.assertIn('last   8000 us  min   7040 us  max   8960 us', lines[1])
        self.assertIn('last  14400 us  min  14080 us  max  14720 us', lines[2])
        self.assertEqual(
            lines[-2], 'a frame costs the whole present, the loop blocked: at most 42 frames/s (24000 us each)'
        )
        self.assertEqual(lines[-1], census.NO_FRAME_LOG)  # the product: version 2, no frame log

    def test_version_1_frames_are_not_read(self):
        old = struct.pack('<16I', census.FRAMES_MAGIC, 1, *([0] * 14))
        with self.assertRaisesRegex(OSError, 'version 2 or 3'):
            host_probe.frames(Device(block(census.FRAMES_MAGIC, old)), out=print)

    def test_version_3_frame_log_series_hitches_and_the_ring_oldest_first(self):
        recent = [(n, 1000 + n, 51 + n, 2 if n % 2 else 1) for n in range(34)]  # 34 written: the ring keeps 2..33
        recent[33] = (33, 1033, 84, 2 | 0xC3 << 4)  # the pass's longest part, the pack import's step 3
        dev = Device(
            frames_v3(
                (9, 4000, 40, 70, [0, 6, 1, 1, 0, 0, 0, 0]),
                (99, 4100, 22, 83, [90, 7, 0, 1] + [0] * 4),
                (1, 0, 31, 45),
                recent,
            )
        )
        lines = self.run_lines(host_probe.frames, dev)
        self.assertIn('frame interval (sent to sent)', lines[6])
        self.assertIn('last     40 ms  max     70 ms  (8 intervals)', lines[6])
        self.assertEqual(lines[7], '  <20 0  <33 6  <50 1  <100 1  <200 0  <500 0  <1000 0  >=1000 0')
        self.assertIn('max     83 ms  (98 intervals)', lines[8])
        self.assertEqual(lines[10:12], ['hitches (input gaps over 50 ms): 1', 'key to frame: last 31 ms  max 45 ms'])
        self.assertIn('(34 so far)', lines[12])
        self.assertEqual(lines[13], '     1.002 s  frame interval    53 ms')
        self.assertEqual(lines[-1], '     1.033 s  input gap         84 ms  (pack import step 3)')
        self.assertEqual(len(lines), 13 + census.FRAME_RING)

    def test_frames_watch_prints_new_long_intervals_and_a_line_a_second(self):
        first = frames_v3((5, 900, 30, 30, [0, 4, 0, 0, 0, 0, 0, 0]), (50, 1000, 22, 22, [0, 49, 0, 0, 0, 0, 0, 0]))
        second = frames_v3(
            (8, 1900, 120, 120, [0, 6, 0, 0, 1, 0, 0, 0]),
            (90, 2000, 22, 64, [0, 88, 0, 1, 0, 0, 0, 0]),
            (1, 0, 0, 0),
            [(0, 1500, 64, 2), (1, 1900, 120, 1)],
        )
        reads = iter([None, KeyboardInterrupt])

        def sleep(_):
            step = next(reads)
            if step:
                raise step()

        out = []
        with self.assertRaises(KeyboardInterrupt):
            host_probe.frames(Device(first, second), True, out=out.append, sleep=sleep)
        self.assertEqual(
            out[-3:],
            [
                '     1.500 s  input gap         64 ms',
                '     1.900 s  frame interval   120 ms',
                '     2.000 s  3 frames, 40 passes, worst frame <200, worst input <100, hitches +1',
            ],
        )

    def test_watch_lines_are_flushed(self):
        with unittest.mock.patch('builtins.print') as printed:
            host_probe.say('x')
        printed.assert_called_once_with('x', flush=True)

    def test_space(self):
        """Both storages."""
        self.assertEqual(
            self.run_lines(host_probe.space, Device(b'')),
            ['system: 3145728 bytes free (3.0 MiB)', 'user: 5242880 bytes free (5.0 MiB)'],
        )

    def test_battery(self):
        def reply(*words):
            return unittest.mock.Mock(call=lambda *_: (0, struct.pack('<3IiIi3I', 1, *words)))

        for words, line in (
            (
                (1, 82, 640, 4050, 31, 0, 1200, 500),
                'battery: 82%, +640 mA, 4050 mV, 31 C; takes at most 1200 mA over USB',
            ),
            (
                (1, 61, -970, 3900, -2, 1, 0, 500),
                'battery: 61%, -970 mA, 3900 mV, -2 C; powers the computer: replug USB',
            ),
        ):
            self.assertEqual(self.run_lines(host_probe.battery, reply(*words)), [line + ' (read 0.5 s ago)'])
        self.assertEqual(self.run_lines(host_probe.battery, reply(*[0] * 8)), ['battery: not known'])

    def test_layouts_match_the_device_headers(self):
        knob = (ROOT / 'target/ui/knob_input.hpp').read_text()
        self.assertIn('log_events = %d;' % census.INPUT_EVENTS, knob)
        self.assertIn('log_magic = 0x%08xu;' % census.INPUT_MAGIC, knob)
        key_ui = (ROOT / 'target/ui/key_ui.hpp').read_text()
        self.assertIn('frames_magic = 0x%08xu;' % census.FRAMES_MAGIC, key_ui)
        self.assertIn('frames_version = %d;' % census.FRAMES_VERSION, key_ui)
        self.assertIn('frames_version = 2;', key_ui)  # the product's, without XYF_FRAME_LOG
        self.assertIn('sizeof(Frames) == %d * 4, ' % len(census.FRAMES_FIELDS), key_ui)
        self.assertIn('sizeof(Frames) == %d * 4 + sizeof(xyf::frame_log::Log)' % len(census.FRAMES_FIELDS), key_ui)
        log = (ROOT / 'target/diag/frame_log.hpp').read_text()
        self.assertIn(
            'buckets = %d, ring = %d, hitch_ms = %d;' % (len(census.FRAME_BUCKETS), census.FRAME_RING, census.HITCH_MS),
            log,
        )
        self.assertIn('bound_ms[buckets - 1] = {%s};' % ', '.join(map(str, census.FRAME_BOUNDS)), log)
        self.assertIn('kind_frame = 1, kind_input = 2', log)
        self.assertIn('sizeof(Log) == 2 * 48 + 5 * 4 + ring * 8', log)
        self.assertEqual(census.FRAMES_V3_BYTES, 14 * 4 + 2 * 48 + 5 * 4 + 32 * 8)
        laps = re.search(r'enum Lap : uint32_t \{\s*lap_tail = 1,([^=]*?),\s*lap_mods_stage = 0x40', key_ui).group(1)
        self.assertEqual(len(census.FRAME_LAPS), 2 + len(laps.split(',')))  # '-', lap_tail, the rest in order
        self.assertTrue(re.search(r'kind_release = 0, kind_press = 1, kind_turn = 2', knob))


class PrepareBusyTest(unittest.TestCase):
    """A prepared pick right after a pack change met busy (the change's write window settling); it is asked again."""

    def test_busy_is_asked_again(self):
        from xyf_dev.host import xyf_host

        class Port:
            waited = 0.0

            def pause(self, seconds):
                Port.waited += seconds

        dev = xyf_host.Device(Port())
        answers = [(P.ids.S_BUSY, b''), (P.ids.S_BUSY, b''), (0, struct.pack('<I', 1))]
        sent = []

        def call(command, payload, timeout):
            sent.append((command, payload))
            return answers.pop(0)

        dev.call = call
        self.assertEqual(dev.set_startup('opxy-121', prepare=True), 0)
        self.assertEqual(sent, [(P.ids.STARTUP, struct.pack('<II', 1, 1) + b'opxy-121\0')] * 3)
        self.assertEqual(Port.waited, 0.1)
