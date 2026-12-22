"""Per-firmware workspace swapping in the simulator on /fat32: adoption, swap on switch and Boot Once,
zero-write fast path, menu continue_boot promotion, power-cut recovery (parking, restoring same/changed
target, .old fallback, newer schema), unmountable /fat32 graceful skip, settings toggle off, library entry
deletion (on-device and host), and uninstall restoration + /fat32/xy-forever cleanup even when workspaces
is toggled off. No device access."""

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

from xy_forever import bounds, device_jobs, host_write, native_json
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document
from xyf_dev import sim
from xyf_dev.host import library_add, xyf_host
from xyf_dev.host import pack_change as packs

MINE, OLD, BASE = 'mine', 'a-old', 'opxy-121'
WS_STATE = 'xy-forever/workspace-state.json'
FAT_PROJECTS = '/fat32/projects'
FAT_WS = '/fat32/xy-forever/workspaces'
M4 = xyf_host.KEYS['track4']


def ws_record(**fields):
    return native_json.record(native_json.WORKSPACE_STATE_SCHEMA, fields)


def settings_record(**fields):
    base = {'confirm': False, 'power_on': 'play', 'usb': 'mtp_serial', 'saver': '1', 'workspaces': True}
    base.update(fields)
    return native_json.record(native_json.SETTINGS_SCHEMA, base)


class FatHelpers:
    """Read/write /fat32 through the connected menu USB device."""

    def fat_write(self, path, data):
        self.assertEqual(host_write.write_stream(self.dev, path, data)[0], ids.S_OK)

    def fat_read(self, path):
        code, data = self.dev.read_file(path)
        return data if code == ids.S_OK else None

    def fat_unlink(self, path):
        code, _ = self.dev.change(ids.DELETE_FILE, path)
        self.assertIn(code, (ids.S_OK, ids.S_NOT_FOUND))

    def fat_list(self, path):
        code, entries = self.dev.list_dir(path)
        if code == ids.S_NOT_FOUND:
            return None
        self.assertEqual(code, ids.S_OK)
        return [name.decode('utf-8') for _, _, name in entries]


@pytest.mark.gate
@pytest.mark.uses('host/sim/')
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class WorkspacesSim(FatHelpers, unittest.TestCase):
    connect = S.SimulatorTest.connect
    wait = S.SimulatorTest.wait

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xyf-workspaces-')
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name)
        self.root = sim.seed(path / 'yaffs2')
        self.bootpart = path / 'bootpart.bin'
        self.fat_image = Path(str(self.bootpart) + '.fat32')
        image = sim.STOCK_OS.read_bytes()
        for entry_id, name in ((MINE, 'Mine'), (OLD, 'Old')):
            entry = self.root / 'xy-forever/firmware' / entry_id
            entry.mkdir(parents=True)
            (entry / 'os.ldr').write_bytes(image)
            (entry / 'manifest.json').write_bytes(firmware_document(name, '', 'custom', image))
        self.sim = sim.Simulator(self.root, self.bootpart, otp=I.OTP, log=path / 'sim.log').start()
        self.addCleanup(self.sim.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])
        self.dev = self.connect()
        self.sim.settle()
        self.fat_write(FAT_PROJECTS + '/workspace.xy', b'stock-xy-v1')
        self.fat_write(FAT_PROJECTS + '/workspace.oxy', b'stock-oxy-v1')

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
                desired = native_json.config_read(path.read_bytes())['desired']
                on = ','.join(desired['packs']) if 'packs' in desired else None
                if (on, ','.join(desired.get('deleted', ())) or None) == want:
                    return
            self.sim.advance(100)

    def boot(self):
        deadline = time.monotonic() + bounds.WAIT_S
        while (code := self.held(lambda: device_jobs.converge(self.dev, 1)[0])) == ids.S_BUSY:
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
        send = (
            (lambda: self.dev.library_boot(entry)) if by_name else (lambda: device_jobs.converge(self.dev, 2, entry)[0])
        )
        while (code := self.held(send)) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)
        self.wait_os()

    def test_adopt_swap_boot_once_menu_continue_and_fast_path(self):
        # First-time adoption on plain power-on: preserves live /fat32/projects/workspace.{xy,oxy} in place.
        self.power_plain()
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', BASE))

        # Same-entry plain power-on stays zero-write fast path (no new doubt line).
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts_before)

        # Verify live files preserved on /fat32, then Boot Once (menu.converge mode 2) to a user firmware: swaps.
        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'stock-xy-v1')
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.oxy'), b'stock-oxy-v1')
        self.boot_once(MINE)
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', MINE))

        # Inspect /fat32 and create only workspace.xy (no .oxy) for MINE, then plain power-on -> doubt_workspace.
        self.power_menu()
        self.assertEqual(self.fat_read(f'{FAT_WS}/{BASE}/workspace.xy'), b'stock-xy-v1')
        self.assertEqual(self.fat_read(f'{FAT_WS}/{BASE}/workspace.oxy'), b'stock-oxy-v1')
        self.assertIsNone(self.fat_read(FAT_PROJECTS + '/workspace.xy'))
        self.assertIsNone(self.fat_read(FAT_PROJECTS + '/workspace.oxy'))
        self.fat_write(FAT_PROJECTS + '/workspace.xy', b'mine-xy-only')

        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        doubts = self.lines('menu: power-on converge: doubt ')
        self.assertEqual(len(doubts), doubts_before + 1)
        self.assertEqual(int(doubts[-1]) & 512, 512)

        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'stock-xy-v1')
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.oxy'), b'stock-oxy-v1')
        self.assertEqual(self.fat_read(f'{FAT_WS}/{MINE}/workspace.xy'), b'mine-xy-only')
        self.assertIsNone(self.fat_read(f'{FAT_WS}/{MINE}/workspace.oxy'))

        # library.boot (by name) to MINE, then open menu and press m4 (continue_boot) -> promotes to converge & swaps back.
        self.boot_once(MINE, by_name=True)
        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'mine-xy-only')
        for pressed in (1, 0):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', M4, pressed))[0], ids.S_OK)
        self.wait_os()
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', BASE))
        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'stock-xy-v1')
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.oxy'), b'stock-oxy-v1')

    def test_shift_m4_applies_everything_and_stays_then_the_boot_does_nothing(self):
        """SHIFT + m4 on Home: the workspace alone (after a boot once), then a firmware pick with a pack turned on, then
        the firmware that was the startup deleted for another, all in one menu session. Each plan runs once and the menu
        stays, Home clean, its label right with SHIFT held on or let go meanwhile; m4 and a plain power-on then start the
        OS with nothing left to do."""

        def key(name, *pressed):
            for p in pressed:
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', xyf_host.KEYS[name], p))[0], ids.S_OK)

        def until(cond, what):
            deadline = time.monotonic() + bounds.WAIT_S
            while not cond():
                self.assertLess(time.monotonic(), deadline, what)
                self.sim.advance(20)

        def label(want):
            until(
                lambda: self.lines('frame: home shift ')[-1:] == [want], (want, self.lines('frame: home shift ')[-3:])
            )

        def changes(want):
            until(lambda: self.lines('menu: changes ')[-1][: len(want)] == want, self.lines('menu: changes ')[-2:])

        def apply(let_go):
            ended = len(self.lines('menu: plan ended, the menu stays'))
            key('shift', 1)
            label('held, m4 apply')
            key('m4', 1, 0)
            if let_go:
                key('shift', 0)
            until(lambda: len(self.lines('menu: plan ended, the menu stays')) > ended, 'the plan')
            label('up' if let_go else 'held')
            changes('No changes:')
            self.sim.settle()
            self.assertEqual(device_jobs.converge(self.dev, 0)[1]['state'], 0)
            label('up' if let_go else 'held')  # and still, once everything is read again
            key('shift', 0)
            mark = json.loads((self.root / 'xy-forever/converged.json').read_bytes())
            return mark['default'], json.loads((self.root / WS_STATE).read_bytes())['entry']

        (self.root / WS_STATE).write_bytes(ws_record(state='active', entry=BASE))
        self.boot_once(MINE)
        self.power_menu()
        key('shift', 1)  # the workspace alone: no Changes row
        label('held, m4 apply')
        self.assertEqual(self.lines('menu: changes ')[-1][:11], 'No changes:')
        key('shift', 0)
        self.assertEqual(apply(let_go=False), (BASE, BASE))
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'stock-xy-v1')

        inbox = self.root / 'xy-forever/inbox'
        inbox.mkdir(exist_ok=True)
        (inbox / 'test.tfw').write_bytes(I.fixture())
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.dev.set_startup(OLD), ids.S_OK)
        changes('Changes: 2')
        self.assertEqual(apply(let_go=True), (OLD, OLD))
        self.assertTrue((self.root / 'content/dlc/fixture').exists())
        self.assertEqual(self.fat_read(f'{FAT_WS}/{BASE}/workspace.xy'), b'stock-xy-v1')
        self.assertIsNone(self.fat_read(FAT_PROJECTS + '/workspace.xy'))
        self.fat_write(FAT_PROJECTS + '/workspace.xy', b'old')

        self.assertEqual(self.dev.set_startup(MINE), ids.S_OK)
        self.save('delete', OLD, ('fixture', OLD))
        changes('Changes: 2')
        self.assertEqual(apply(let_go=False), (MINE, MINE))
        self.assertFalse((self.root / 'xy-forever/firmware' / OLD).exists())

        plans, doubts = len(self.lines('progress: job=')), len(self.lines('menu: power-on converge: doubt '))
        self.fat_write(FAT_PROJECTS + '/workspace.xy', b'mine')
        key('shift', 1)
        label('held')
        key('m4', 1, 0)  # nothing to apply: nothing
        key('shift', 0)
        self.sim.settle()
        key('m4', 1)
        self.wait_os()
        self.power_plain()
        self.assertEqual(self.lines('menu: boots the default ')[-1], MINE)
        self.assertEqual(len(self.lines('progress: job=')), plans)
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts)
        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'mine')

    def test_power_cut_recovery_parking_restoring_and_newer_schema(self):
        # Adopt first so converged.json is valid for BASE.
        self.power_plain()

        # Case A: interrupted mid-parking (from=MINE, to=BASE): .xy already parked, .oxy still live.
        self.power_menu()
        self.fat_write(f'{FAT_WS}/{MINE}/workspace.xy', b'mine-xy')
        self.fat_unlink(FAT_PROJECTS + '/workspace.xy')
        self.fat_write(FAT_PROJECTS + '/workspace.oxy', b'mine-oxy')
        self.fat_write(f'{FAT_WS}/{BASE}/workspace.xy', b'base-xy')
        self.fat_write(f'{FAT_WS}/{BASE}/workspace.oxy', b'base-oxy')
        (self.root / WS_STATE).write_bytes(ws_record(state='parking', **{'from': MINE, 'to': BASE}))
        self.power_plain()
        self.assertEqual(json.loads((self.root / WS_STATE).read_bytes())['state'], 'active')

        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'base-xy')
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.oxy'), b'base-oxy')
        self.assertEqual(self.fat_read(f'{FAT_WS}/{MINE}/workspace.xy'), b'mine-xy')
        self.assertEqual(self.fat_read(f'{FAT_WS}/{MINE}/workspace.oxy'), b'mine-oxy')

        # Case B: interrupted mid-restoring (same target BASE): .xy restored, .oxy still parked.
        self.fat_unlink(FAT_PROJECTS + '/workspace.oxy')
        self.fat_write(f'{FAT_WS}/{BASE}/workspace.oxy', b'base-oxy-2')
        (self.root / WS_STATE).write_bytes(ws_record(state='restoring', **{'from': MINE, 'to': BASE}))
        self.power_plain()
        self.assertEqual(json.loads((self.root / WS_STATE).read_bytes())['entry'], BASE)

        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'base-xy')
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.oxy'), b'base-oxy-2')

        # Case C: interrupted mid-restoring (changed target: was restoring MINE, now booting BASE).
        # MINE's .xy is already in projects/, MINE's .oxy is still in workspaces/mine/, BASE's files are parked.
        self.fat_write(f'{FAT_WS}/{BASE}/workspace.xy', b'base-xy-3')
        self.fat_write(f'{FAT_WS}/{BASE}/workspace.oxy', b'base-oxy-3')
        self.fat_write(FAT_PROJECTS + '/workspace.xy', b'mine-xy-partial')
        self.fat_unlink(FAT_PROJECTS + '/workspace.oxy')
        self.fat_unlink(f'{FAT_WS}/{MINE}/workspace.xy')
        self.fat_write(f'{FAT_WS}/{MINE}/workspace.oxy', b'mine-oxy-kept')
        (self.root / WS_STATE).write_bytes(ws_record(state='restoring', **{'from': BASE, 'to': MINE}))
        self.power_plain()

        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'base-xy-3')
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.oxy'), b'base-oxy-3')
        self.assertEqual(self.fat_read(f'{FAT_WS}/{MINE}/workspace.xy'), b'mine-xy-partial')
        self.assertEqual(self.fat_read(f'{FAT_WS}/{MINE}/workspace.oxy'), b'mine-oxy-kept')

        # Case D: newer schema_version > 1 is never overwritten and does not trigger doubt_workspace.
        newer = b'{"schema":"xy-forever.workspace-state","schema_version":2,"state":"active","entry":"other"}\n'
        (self.root / WS_STATE).write_bytes(newer)
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts_before)
        self.assertEqual((self.root / WS_STATE).read_bytes(), newer)

    def test_unmountable_fat32_skips_swap_and_still_boots(self):
        self.power_plain()
        # Corrupt the FAT32 image so mount fails with EIO, and ask to swap from MINE to BASE.
        self.fat_image.write_bytes(b'\x00' * 4096)
        (self.root / WS_STATE).write_bytes(ws_record(state='active', entry=MINE))
        # Plain power-on must still boot the OS cleanly without bricking or mutating workspace-state.json.
        self.power_plain()
        state = json.loads((self.root / WS_STATE).read_bytes())
        self.assertEqual((state['state'], state['entry']), ('active', MINE))

    def test_settings_off_disables_swapping_and_doubt(self):
        self.power_plain()
        (self.root / 'xy-forever/settings.json').write_bytes(settings_record(workspaces=False))
        (self.root / WS_STATE).write_bytes(ws_record(state='active', entry=MINE))
        doubts_before = len(self.lines('menu: power-on converge: doubt '))
        self.power_plain()
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts_before)
        self.assertEqual(json.loads((self.root / WS_STATE).read_bytes())['entry'], MINE)
        self.power_menu()
        self.assertEqual(self.fat_read(FAT_PROJECTS + '/workspace.xy'), b'stock-xy-v1')

    def test_delete_library_entry_removes_parked_workspace(self):
        self.power_plain()
        # Seed parked workspaces on /fat32 for OLD (deleted on-device) and MINE (deleted via host library-remove).
        self.power_menu()
        for entry_id in (OLD, MINE):
            self.fat_write(f'{FAT_WS}/{entry_id}/workspace.xy', entry_id.encode())
        # On-device delete of OLD via delete mark + boot.
        self.save('delete', OLD, (None, OLD))
        self.boot()
        self.assertFalse((self.root / 'xy-forever/firmware' / OLD).exists())
        self.power_menu()
        self.assertIsNone(self.fat_list(f'{FAT_WS}/{OLD}'))
        # Host library-remove of MINE removes its parked workspace on /fat32 too.
        args = SimpleNamespace(command='library-remove', id=MINE)
        self.assertEqual(library_add.write(self.dev, args, None, out=lambda *_: None), 0)
        self.assertFalse((self.root / 'xy-forever/firmware' / MINE).exists())
        self.assertIsNone(self.fat_list(f'{FAT_WS}/{MINE}'))


@pytest.mark.gate
@pytest.mark.uses('host/sim/')
@unittest.skipIf(U.UNAVAILABLE, U.UNAVAILABLE)
class WorkspacesUninstall(FatHelpers, U.UninstallBase):
    def test_uninstall_restores_stock_workspace_even_when_disabled(self):
        # Active workspace is another entry, stock's workspace is parked on /fat32, AND workspaces setting is OFF.
        self.fat_write(FAT_PROJECTS + '/workspace.xy', b'other-live-xy')
        self.fat_write(FAT_PROJECTS + '/workspace.oxy', b'other-live-oxy')
        self.fat_write(f'{FAT_WS}/opxy-121/workspace.xy', b'stock-parked-xy')
        self.fat_write(f'{FAT_WS}/opxy-121/workspace.oxy', b'stock-parked-oxy')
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
        # Re-enter menu on the same simulator (during un_done, file commands return S_BUSY) to inspect /fat32.
        self.dev.t.close()
        self.dev = None
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.connect()
        self.sim.settle()
        # The first start's settings save (a config job, deferred to idle) answers file commands S_BUSY while it runs.
        self.assertEqual(
            self.unbusy(self.dev.read_file, FAT_PROJECTS + '/workspace.xy'), (ids.S_OK, b'stock-parked-xy')
        )
        self.assertEqual(
            self.unbusy(self.dev.read_file, FAT_PROJECTS + '/workspace.oxy'), (ids.S_OK, b'stock-parked-oxy')
        )
        self.assertEqual(self.unbusy(self.dev.list_dir, '/fat32/xy-forever')[0], ids.S_NOT_FOUND)

    def unbusy(self, call, path):
        deadline = time.monotonic() + bounds.WAIT_S
        while (reply := call(path))[0] == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        return reply


if __name__ == '__main__':
    unittest.main()
