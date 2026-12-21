"""The conformance suite: protocol/v1.conformance.json validates against the spec and
every case is interpretable; the validator refuses bad data; the device guard refuses what could
change a real device beyond the test area; scripts/device/conformance.py runs every case against the
simulator (and the pre-v1 variant), and prints one NEED line when nothing answers. The TypeScript
runner of the same file (clients/ts/test/conformance.ts) runs its pre-v1 cases in the client's own suite.
No device access: every run uses --sim."""

import contextlib
import copy
import io
import json
import re
import struct
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import conformance as script  # (scripts/device/conformance.py)
import pytest

from xy_forever import transport
from xy_forever import usb_proto as P
from xyf_dev import conformance as C
from xyf_dev import paths, sim
from xyf_dev.device_guard import UNSAFE_TOKEN, device_guard
from xyf_dev.host import xyf_host as host

UNAVAILABLE = sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent')
AREA = '/yaffs2/xy-forever/log/conformance/'


def data():
    return C.load()


def spec():
    return C.load_spec()


def case(d, name):
    return next(c for c in d['cases'] if c['name'] == name)


@pytest.mark.gate
class CaseFileTest(unittest.TestCase):
    def test_every_case_validates_and_is_interpreted(self):
        d = data()
        self.assertEqual(C.check(spec(), d), len(d['cases']))
        self.assertGreaterEqual(len(d['cases']), 50)
        self.assertEqual(d['protocol'], spec()['protocol']['version'])

    def test_validator_rejects_bad_cases(self):
        def broken(change, expect):
            d = data()
            change(d)
            with self.assertRaises(C.CaseError) as ctx:
                C.validate(spec(), d)
            self.assertIn(expect, str(ctx.exception))

        broken(lambda d: case(d, 'hello/reply').update(extra=1), 'unknown key')
        broken(lambda d: case(d, 'stage/lost-on-restart')['steps'][3]['reconnect'].update(ready='yes'), 'ready')
        broken(
            lambda d: case(d, 'stage/lost-on-restart')['steps'][3]['reconnect'].update(hello=False), 'requires hello'
        )
        broken(lambda d: case(d, 'hello/reply')['steps'][0].update(bogus=1), 'unknown step key')
        broken(lambda d: case(d, 'hello/reply')['steps'][0]['expect'].update(status='nope'), 'unknown status')
        broken(lambda d: case(d, 'file.read/not-found')['steps'][0].update(send='diag.peek'), 'not a published')
        broken(lambda d: case(d, 'file.read/not-found')['steps'][0]['fields'].update(size=1), 'unknown field')
        broken(lambda d: case(d, 'file.read/not-found')['steps'][0]['expect'].update(fields={'nope': 1}), 'no field')
        broken(lambda d: case(d, 'hello/repeat').update(name='hello/repeat '), 'group/what')
        broken(lambda d: d['cases'].append(copy.deepcopy(case(d, 'hello/repeat'))), 'duplicate name')
        broken(lambda d: case(d, 'hello/repeat').update(effects=['restarts']), 'but the steps do')
        broken(lambda d: case(d, 'service.hold/on-off').pop('why_not'), 'why_not is required')
        broken(
            lambda d: (
                case(d, 'stage/max-payload').update(real_device=True) or case(d, 'stage/max-payload').pop('why_not')
            ),
            'device guard refuses',
        )
        # A real-device case that sends what the guard refuses: a firmware pick, the OS, writes outside the area.
        for name, step in (
            ('config.startup', {'version': 1, 'prepare': 1, 'id': 'opxy-121'}),
            ('device.reboot', {'target': 1}),
            ('service.hold', {'on': 1}),
            ('menu.continue', {'mode': 1}),
        ):
            broken(
                lambda d, name=name, step=step: case(d, 'hello/repeat')['steps'].append(
                    {'send': name, 'fields': step, 'expect': {'status': 'bad_request'}}
                ),
                'device guard refuses',
            )
        broken(
            lambda d: case(d, 'file.write_staged/sha')['steps'][1]['fields'].update(
                sha256={'sha256': 'tiny'}, path='/yaffs2/xy-forever/state-a.json'
            ),
            'device guard refuses',
        )
        broken(
            lambda d: case(d, 'file.write_staged/utf8-name')['steps'].append(
                {'write': {'path': '/yaffs2/xy-forever/x.txt', 'data': {'blob': 'tiny'}}}
            ),
            'only into the test area',
        )
        broken(lambda d: case(d, 'hello/reply')['steps'][0]['expect']['hello']['answers'].pop(), 'every command')
        # Coverage: a documented error nobody shows, a stale uncovered entry, a stream nobody sends.
        broken(lambda d: d['uncovered'].pop(1), 'file.read link: no case expects it')
        broken(
            lambda d: d['uncovered'].append({'command': 'file.read', 'status': 'not_found', 'why': 'x'}),
            'is shown by a case',
        )
        broken(lambda d: d['cases'].remove(case(d, 'frame/bad-crc')), "stream 'a bad CRC, then a good frame'")
        broken(
            lambda d: (
                case(d, 'hello/before-hello').pop('rules')
                and case(d, 'stage/lost-on-restart').pop('rules')
                and case(d, 'device.reboot/to-the-menu').pop('rules')
            ),
            'rule hello_first',
        )
        # Both runners must interpret every value the same way: a cstr above its layout's max_bytes.
        broken(
            lambda d: case(d, 'file.read/not-found')['steps'][0]['fields'].update(
                path={'prefix': AREA, 'fill': 'a', 'length': 240}
            ),
            'above 240 bytes',
        )

    def test_protogen_validates_the_case_file(self):
        import protogen

        d = data()
        case(d, 'hello/reply')['steps'][0]['expect']['status'] = 'nope'
        with self.assertRaisesRegex(protogen.SpecError, 'v1.conformance.json'):
            protogen.generate(protogen.load(), d)


class DeviceGuardTest(unittest.TestCase):
    def guard(self, name, payload):
        s = C.Spec(spec())
        kind = s.type_of(name) if isinstance(name, str) else name
        return device_guard(s, kind, payload, AREA)

    def test_allows_reads_staging_area_writes_and_menu_restarts(self):
        u32 = lambda v: struct.pack('<I', v)
        for name, payload in (
            ('hello', b''),
            ('file.read', b'/yaffs2/x\0'),
            ('screen.read', u32(0)),
            ('stage.begin', bytes(40)),
            ('stage.data', bytes(5)),
            ('stage.end', b''),
            ('storage.space', u32(1)),
            ('storage.space', u32(1) + u32(1)),  # 1.44: the user storage
            ('device.reboot', b''),
            ('device.reboot', u32(2)),
            ('device.reboot', u32(0)),
            ('device.reboot', b'\1\0'),
            ('menu.continue', u32(2)),
            ('menu.continue', bytes(5)),
            ('service.hold', u32(2)),
            ('service.hold', b''),
            (0x06, b''),
            (0x33, b''),
            (0x60, b''),  # retired types: empty, every build refuses
            ('file.write_staged', (AREA + 'a/b.txt\0').encode() + bytes(32)),
            ('file.write_staged', b'/yaffs2/x\0' + UNSAFE_TOKEN),
            ('file.write_staged', b'/yaffs2/xy-forever/state-a.json\0' + bytes(31)),
        ):
            self.assertIsNone(self.guard(name, payload), (name, payload))

    def test_refuses_what_changes_more(self):
        u32 = lambda v: struct.pack('<I', v)
        for name, payload in (
            ('boot.install', bytes(32)),
            ('boot.uninstall', bytes(32)),
            ('config.startup', struct.pack('<II', 1, 1) + b'opxy-121\0'),
            ('config.startup', struct.pack('<II', 1, 0) + b'opxy-121\0'),
            ('device.reboot', u32(1)),
            ('menu.continue', b''),
            ('menu.continue', u32(0)),
            ('menu.continue', u32(1)),
            ('service.hold', u32(1)),
            ('service.hold', u32(0)),
            ('storage.space', u32(2)),  # not version 1: unknown to the guard
            (0x05, bytes(8)),
            (0x33, u32(0)),
            (0x34, bytes(8)),
            (0x60, b'HANG'),
            (0x81, b''),
            ('stage.data', bytes(4 + 1025)),
            ('file.write_staged', b'/yaffs2/xy-forever/state-a.json\0' + bytes(32)),
            ('file.write_staged', (AREA + '../x.txt\0').encode() + bytes(32)),
            ('file.write_staged', (AREA + '\0').encode() + bytes(32)),
        ):
            self.assertIsNotNone(self.guard(name, payload), (name, payload))

    def test_link_refuses_before_sending(self):
        class Port:
            sent = []

            def write(self, data):
                self.sent.append(data)

        port = Port()
        link = C.Link(port, C.Spec(spec()), lambda line: None, guard_area=AREA)
        with self.assertRaises(C.Unsafe):
            link.write(P.encode(0x38, 1, struct.pack('<II', 1, 1) + b'opxy-121\0'))
        with self.assertRaises(C.Unsafe):  # inside raw bytes too
            link.write(b'\0' * 7 + P.encode(0x31, 2, b''))
        self.assertEqual(port.sent, [])
        link.write(P.encode(0x01, 3, b''))
        self.assertEqual(len(port.sent), 1)

    def test_real_device_runs_only_safe_cases(self):
        d = data()
        runner = C.Runner(spec(), d, target=None, real=True)
        runner.hello_text = 'XYF1;proto=1.1;cmds=%032x' % 2
        for c in d['cases']:
            why = runner.why_skip(c)
            if not c['real_device']:
                self.assertTrue(why.startswith('not on a real device'), c['name'])
            self.assertFalse(set(c['effects']) - set(C.DEVICE_EFFECTS) and c['real_device'], c['name'])


class FakeDevice:
    """A transport that ignores the first frame (a port that appeared before its service reads)
    and then answers hello; it records every request type it got."""

    TEXT = b'XYF1;service=usb;role=b;proto=1.1;cmds=%032x' % (1 << 1 | 1 << 0x40)

    def __init__(self):
        self.parser, self.got, self.out = P.Parser(), [], b''

    def write(self, data):
        for kind, seq, _ in self.parser.feed(data):
            self.got.append(kind)
            if kind == 0x01 and len(self.got) > 1:
                self.out += P.encode(0x81, seq, bytes(4) + self.TEXT)

    def read(self, timeout):
        data, self.out = self.out, b''
        if not data:
            time.sleep(min(timeout, 0.01))
        return data

    def close(self):
        pass


class FakeTarget:
    def __init__(self):
        self.device = FakeDevice()

    def present(self):
        return True

    def open(self):
        return self.device


@pytest.mark.gate
class RealDevicePathTest(unittest.TestCase):
    """The real-device code path without a device: HELLO retried as xyf_host.connect does, and
    the guard stopping a frame a case should never send (nothing reaches the port)."""

    def test_read_failure_closes_the_failed_transport_once(self):
        port = mock.Mock()
        port.read.side_effect = ConnectionResetError
        link = C.Link(port, C.Spec(spec()), lambda line: None)
        with self.assertRaises(ConnectionResetError):
            link.read_frames(0.1)
        self.assertTrue(link.closed)
        link.close()
        port.close.assert_called_once()

    def test_open_closes_on_rejected_or_interrupted_greeting(self):
        for error in (C.Fail('rejected'), KeyboardInterrupt()):
            with self.subTest(error=type(error).__name__):
                target = FakeTarget()
                runner = C.Runner(spec(), data(), target, real=False)
                with (
                    mock.patch.object(target.device, 'close') as close,
                    mock.patch.object(runner, 'greet', side_effect=error),
                    self.assertRaises(type(error)),
                ):
                    runner.open()
                close.assert_called_once()

    def test_sim_target_restored_when_conformance_is_interrupted(self):
        caller, nested = '127.0.0.1:301,302', '127.0.0.1:303,304'
        with (
            mock.patch.object(host.device_client, 'SIM', caller),
            mock.patch.object(transport, 'close_sim_control') as release,
            mock.patch.object(C.Runner, 'start', side_effect=KeyboardInterrupt),
        ):
            with self.assertRaises(KeyboardInterrupt):
                script.main(['--sim', nested])
            self.assertEqual(host.device_client.SIM, caller)
            release.assert_called_once_with(nested)

    def test_hello_retry_and_runtime_guard(self):
        target = FakeTarget()
        runner = C.Runner(spec(), data(), target, real=True, reply_cap=1.0)
        self.assertEqual(runner.start(3.0), FakeDevice.TEXT.decode())
        self.assertEqual(target.device.got, [0x01, 0x01])
        bad = dict(
            name='x/unsafe',
            doc='x',
            effects=[],
            real_device=True,
            steps=[
                {
                    'send': 'config.startup',
                    'fields': {'version': 1, 'prepare': 1, 'id': 'opxy-121'},
                    'expect': {'status': 'ok'},
                }
            ],
        )
        result, detail = runner.run_case(bad)
        self.assertEqual(result, 'FAIL')
        self.assertIn('refused by the device guard', detail)
        self.assertNotIn(0x38, target.device.got)


def run_script(argv):
    out, err = io.StringIO(), io.StringIO()
    paths.SESSIONS.mkdir(parents=True, exist_ok=True)
    sessions = tempfile.TemporaryDirectory(prefix='conformance-test-', dir=paths.SESSIONS)  # evidence: private only
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = script.main(argv, sessions=sessions.name)
        folders = list(Path(sessions.name).iterdir())
        summary = json.loads((folders[0] / 'summary.json').read_text()) if folders else None
    finally:
        sessions.cleanup()
    return code, out.getvalue(), summary


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class SimulatorRunTest(unittest.TestCase):
    def simulator(self, tmp):
        root = sim.seed(Path(tmp) / 'yaffs2')
        return sim.Simulator(root, Path(tmp) / 'bootpart.bin', binary=sim.build(), log=Path(tmp) / 'log.txt')

    def run_cases(self, pattern):
        """The cases whose name matches pattern, against a fresh simulator: every one passes, but a case a simulator
        cannot run (a fixture it lacks, a pre-v1 device) skips."""
        names = sorted(case['name'] for case in data()['cases'] if re.match(pattern, case['name']))
        with tempfile.TemporaryDirectory(prefix='xyf-conf-') as tmp, self.simulator(tmp) as running:
            code, out, summary = run_script(['--sim', running.address, '--keep', '--only', pattern])
        self.assertEqual(code, 0, out)
        self.assertEqual(sorted(r['case'] for r in summary['cases']), names)
        self.assertEqual({r['case'] for r in summary['cases'] if r['result'] == 'FAIL'}, set(), out)

    # Every case, as `mise run conformance` runs them, in two simulators side by side: the boot partition writes
    # (thousands of link messages each) take as long as all the others. Short simulator sweeps: the gate tier.
    @pytest.mark.gate
    def test_every_case_but_the_boot_writes(self):
        """The suite matches the device code: a stale case fails here, not on a device."""
        self.run_cases(r'^(?!boot\.(install|uninstall)/)')

    @pytest.mark.gate
    def test_the_boot_write_cases(self):
        """boot.install and boot.uninstall, the boot partition writer's cases."""
        self.run_cases(r'^boot\.(install|uninstall)/')

    def test_check_and_plan_touch_nothing(self):
        code, out, summary = run_script(['--check'])
        self.assertEqual((code, out.strip(), summary), (0, 'ok %d cases interpreted' % len(data()['cases']), None))
        code, out, _ = run_script(['--plan', '--sim', '127.0.0.1:1,2'])
        self.assertEqual(code, 0)
        self.assertEqual(len(out.splitlines()), len(data()['cases']))


if __name__ == '__main__':
    unittest.main()
