"""Per-firmware workspace swapping (#508) in the simulator: adoption, swap on switch and Boot Once,
zero-write fast path, menu continue_boot promotion, power-cut recovery (parking, restoring same/changed
target, .old fallback, newer schema), settings toggle off, library entry deletion (on-device and host),
and uninstall restoration even when workspaces is toggled off. No device access."""

import json
import struct
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace

import pytest
import test_sim_device_uninstall as U
import test_sim_pack_import as I
import test_simulator as S

from xy_forever import bounds, library_add, moddev, native_json, sim, xyf_host
from xy_forever import pack_change as packs
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document

MINE, OLD, BASE = 'mine', 'a-old', 'opxy-121'
WS_STATE = 'xy-forever/workspace-state.json'
M4 = xyf_host.KEYS['track4']


def ws_record(**fields):
    return native_json.record(native_json.WORKSPACE_STATE_SCHEMA, fields)


def settings_record(**fields):
    base = {'confirm': False, 'power_on': 'play', 'usb': 'mtp_serial', 'saver': '1', 'workspaces': True}
    base.update(fields)
    return native_json.record(native_json.SETTINGS_SCHEMA, base)


@pytest.mark.gate
@pytest.mark.uses('sim/')
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class WorkspacesSim(unittest.TestCase):
    connect = S.SimulatorTest.connect
    wait = S.SimulatorTest.wait

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xyf-workspaces-')
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name)
        self.root = sim.seed(path / 'yaffs2')
        image = sim.STOCK_OS.read_bytes()
        for entry_id, name in ((MINE, 'Mine'), (OLD, 'Old')):
            entry = self.root / 'xy-forever/firmware' / entry_id
            entry.mkdir(parents=True)
            (entry / 'os.ldr').write_bytes(image)
            (entry / 'manifest.json').write_bytes(firmware_document(name, '', 'user', image))
        proj = self.root / 'projects'
        proj.mkdir(exist_ok=True)
        (proj / 'workspace.xy').write_bytes(b'stock-xy-v1')
        (proj / 'workspace.oxy').write_bytes(b'stock-oxy-v1')
        self.sim = sim.Simulator(self.root, path / 'bootpart.bin', log=path / 'sim.log').start()
        self.addCleanup(self.sim.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])
        self.dev = self.connect()
        self.sim.settle()

    def tearDown(self):
        if self.dev:
            self.dev.t.close()
            self.dev = None

    def held(self, action):
        self.sim.control('clock hold')
        try:
            return action()
        finally:
            self.sim.control('clock release')

    def save(self, op, name, want):
        deadline = time.monotonic() + bounds.WAIT_S
        while (code := packs.edit(self.dev, op, name, timeout=0)[0]) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(20)
        self.assertEqual(code, ids.S_OK)
        while True:
            self.assertLess(time.monotonic(), deadline)
            path = self.root / 'xy-forever/config.json'
            if path.exists():
                view = native_json.config_text(path.read_bytes()).decode()
                fields = dict(line.split('=', 1) for line in view.splitlines() if '=' in line)
                if (fields.get('packs'), fields.get('deleted')) == want:
                    return
            self.sim.advance(100)

    def boot(self):
        deadline = time.monotonic() + bounds.WAIT_S
        while (code := self.held(lambda: moddev.converge(self.dev, 1)[0])) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)
        self.wait_os()

    def lines(self, prefix):
        return [
            line.split(prefix, 1)[1] for line in self.sim.log.read_text(errors='replace').splitlines() if prefix in line
        ]

    def wait_os(self):
        deadline = time.monotonic() + bounds.WAIT_S
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            self.assertLess(time.monotonic(), deadline, self.sim.status())
            self.sim.advance(20)

    def power_plain(self):
        if self.dev:
            self.dev.t.close()
            self.dev = None
        self.sim.control('power plain')
        self.wait_os()

    def power_menu(self):
        if self.dev:
            self.dev.t.close()
            self.dev = None
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.sim.settle()

    def boot_once(self, entry, by_name=False):
        deadline = time.monotonic() + bounds.WAIT_S
        send = (lambda: self.dev.library_boot(entry)) if by_name else (lambda: moddev.converge(self.dev, 2, entry)[0])
        while (code := self.held(send)) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)
        self.wait_os()

    def test_adopt_swap_boot_once_menu_continue_and_fast_path(self):
        # First-time adoption on plain power-on: preserves live workspace.{xy,oxy} in place.
        self.power_plain()
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'stock-xy-v1')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'stock-oxy-v1')
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', BASE))

        # Same-entry plain power-on stays zero-write fast path (no new doubt line).
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts_before)

        # Boot Once (menu.converge mode 2) to a user firmware sharing content/: swaps workspace.
        self.power_menu()
        self.boot_once(MINE)
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', MINE))
        self.assertEqual((self.root / 'xy-forever/workspaces' / BASE / 'workspace.xy').read_bytes(), b'stock-xy-v1')
        self.assertEqual((self.root / 'xy-forever/workspaces' / BASE / 'workspace.oxy').read_bytes(), b'stock-oxy-v1')
        self.assertFalse((self.root / 'projects/workspace.xy').exists())
        self.assertFalse((self.root / 'projects/workspace.oxy').exists())

        # Create only workspace.xy (no .oxy) for MINE, then plain power-on -> doubt_workspace swaps back to BASE.
        (self.root / 'projects/workspace.xy').write_bytes(b'mine-xy-only')
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        doubts = self.lines('menu: power-on converge: doubt ')
        self.assertEqual(len(doubts), doubts_before + 1)
        self.assertEqual(int(doubts[-1]) & 256, 256)
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'stock-xy-v1')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'stock-oxy-v1')
        self.assertEqual((self.root / 'xy-forever/workspaces' / MINE / 'workspace.xy').read_bytes(), b'mine-xy-only')
        self.assertFalse((self.root / 'xy-forever/workspaces' / MINE / 'workspace.oxy').exists())

        # library.boot (by name) to MINE, then open menu and press m4 (continue_boot) -> promotes to converge & swaps back.
        self.power_menu()
        self.boot_once(MINE, by_name=True)
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'mine-xy-only')
        self.power_menu()
        for pressed in (1, 0):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', M4, pressed))[0], ids.S_OK)
        self.wait_os()
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', BASE))
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'stock-xy-v1')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'stock-oxy-v1')

    def test_power_cut_recovery_parking_restoring_and_newer_schema(self):
        # Adopt first so converged.json is valid for BASE.
        self.power_plain()

        # Case A: interrupted mid-parking (from=MINE, to=BASE): .xy already parked, .oxy still live.
        (self.root / 'xy-forever/workspaces' / MINE).mkdir(parents=True, exist_ok=True)
        (self.root / 'xy-forever/workspaces' / BASE).mkdir(parents=True, exist_ok=True)
        (self.root / 'xy-forever/workspaces' / MINE / 'workspace.xy').write_bytes(b'mine-xy')
        (self.root / 'projects/workspace.xy').unlink()
        (self.root / 'projects/workspace.oxy').write_bytes(b'mine-oxy')
        (self.root / 'xy-forever/workspaces' / BASE / 'workspace.xy').write_bytes(b'base-xy')
        (self.root / 'xy-forever/workspaces' / BASE / 'workspace.oxy').write_bytes(b'base-oxy')
        (self.root / WS_STATE).write_bytes(ws_record(state='parking', **{'from': MINE, 'to': BASE}))
        self.power_plain()
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'base-xy')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'base-oxy')
        self.assertEqual((self.root / 'xy-forever/workspaces' / MINE / 'workspace.xy').read_bytes(), b'mine-xy')
        self.assertEqual((self.root / 'xy-forever/workspaces' / MINE / 'workspace.oxy').read_bytes(), b'mine-oxy')
        self.assertEqual(json.loads((self.root / WS_STATE).read_bytes())['state'], 'active')

        # Case B: interrupted mid-restoring (same target BASE): .xy restored, .oxy still parked.
        (self.root / 'projects/workspace.oxy').unlink()
        (self.root / 'xy-forever/workspaces' / BASE / 'workspace.oxy').write_bytes(b'base-oxy-2')
        (self.root / WS_STATE).write_bytes(ws_record(state='restoring', **{'from': MINE, 'to': BASE}))
        self.power_plain()
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'base-xy')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'base-oxy-2')
        self.assertEqual(json.loads((self.root / WS_STATE).read_bytes())['entry'], BASE)

        # Case C: interrupted mid-restoring (changed target: was restoring MINE, now booting BASE).
        # MINE's .xy is already in projects/, MINE's .oxy is still in workspaces/mine/, BASE's files are parked.
        (self.root / 'xy-forever/workspaces' / BASE / 'workspace.xy').write_bytes(b'base-xy-3')
        (self.root / 'xy-forever/workspaces' / BASE / 'workspace.oxy').write_bytes(b'base-oxy-3')
        (self.root / 'projects/workspace.xy').write_bytes(b'mine-xy-partial')
        (self.root / 'projects/workspace.oxy').unlink()
        (self.root / 'xy-forever/workspaces' / MINE / 'workspace.xy').unlink()
        (self.root / 'xy-forever/workspaces' / MINE / 'workspace.oxy').write_bytes(b'mine-oxy-kept')
        (self.root / WS_STATE).write_bytes(ws_record(state='restoring', **{'from': BASE, 'to': MINE}))
        self.power_plain()
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'base-xy-3')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'base-oxy-3')
        self.assertEqual((self.root / 'xy-forever/workspaces' / MINE / 'workspace.xy').read_bytes(), b'mine-xy-partial')
        self.assertEqual((self.root / 'xy-forever/workspaces' / MINE / 'workspace.oxy').read_bytes(), b'mine-oxy-kept')

        # Case D: newer schema_version > 1 is never overwritten and does not trigger doubt_workspace.
        newer = b'{"schema":"xy-forever.workspace-state","schema_version":2,"state":"active","entry":"other"}\n'
        (self.root / WS_STATE).write_bytes(newer)
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts_before)
        self.assertEqual((self.root / WS_STATE).read_bytes(), newer)

    def test_settings_off_disables_swapping_and_doubt(self):
        self.power_plain()
        (self.root / 'xy-forever/settings.json').write_bytes(settings_record(workspaces=False))
        (self.root / WS_STATE).write_bytes(ws_record(state='active', entry=MINE))
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts_before)
        self.assertEqual(json.loads((self.root / WS_STATE).read_bytes())['entry'], MINE)
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'stock-xy-v1')

    def test_delete_library_entry_removes_parked_workspace(self):
        self.power_plain()
        # Seed parked workspaces for OLD (deleted on-device) and MINE (deleted via host library-remove).
        for entry_id in (OLD, MINE):
            ws = self.root / 'xy-forever/workspaces' / entry_id
            ws.mkdir(parents=True, exist_ok=True)
            (ws / 'workspace.xy').write_bytes(entry_id.encode())
        # On-device delete of OLD via delete mark + boot.
        self.power_menu()
        self.save('delete', OLD, (None, OLD))
        self.boot()
        self.assertFalse((self.root / 'xy-forever/firmware' / OLD).exists())
        self.assertFalse((self.root / 'xy-forever/workspaces' / OLD).exists())
        # Host library-remove of MINE removes its parked workspace too.
        self.power_menu()
        args = SimpleNamespace(command='library-remove', id=MINE)
        self.assertEqual(library_add.write(self.dev, args, None, False, None, out=lambda *_: None), 0)
        self.assertFalse((self.root / 'xy-forever/firmware' / MINE).exists())
        self.assertFalse((self.root / 'xy-forever/workspaces' / MINE).exists())


@pytest.mark.gate
@pytest.mark.uses('sim/')
@unittest.skipIf(U.UNAVAILABLE, U.UNAVAILABLE)
class WorkspacesUninstall(U.UninstallBase):
    def test_uninstall_restores_stock_workspace_even_when_disabled(self):
        # Active workspace is another entry, stock's workspace is parked, AND workspaces setting is OFF.
        proj = self.root / 'projects'
        proj.mkdir(exist_ok=True)
        (proj / 'workspace.xy').write_bytes(b'other-live-xy')
        (proj / 'workspace.oxy').write_bytes(b'other-live-oxy')
        parked = self.root / 'xy-forever/workspaces/opxy-121'
        parked.mkdir(parents=True, exist_ok=True)
        (parked / 'workspace.xy').write_bytes(b'stock-parked-xy')
        (parked / 'workspace.oxy').write_bytes(b'stock-parked-oxy')
        (self.root / WS_STATE).write_bytes(ws_record(state='active', entry='other'))
        (self.root / 'xy-forever/settings.json').write_bytes(settings_record(workspaces=False))

        code, payload = self.dev.call(ids.UNINSTALL_START, struct.pack('<I', 1))
        self.assertEqual(code, ids.S_OK)
        job_id = struct.unpack('<I', payload[:4])[0]
        deadline = time.monotonic() + bounds.WAIT_S
        while True:
            st, body = self.dev.call(ids.JOB_STATUS, struct.pack('<I', job_id))
            if st == ids.S_OK and struct.unpack('<I', body[4:8])[0] in (8, 9):
                self.assertEqual(struct.unpack('<I', body[4:8])[0], 8, body)
                break
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertFalse((self.root / 'xy-forever').exists())
        self.assertEqual((self.root / 'projects/workspace.xy').read_bytes(), b'stock-parked-xy')
        self.assertEqual((self.root / 'projects/workspace.oxy').read_bytes(), b'stock-parked-oxy')


if __name__ == '__main__':
    unittest.main()
