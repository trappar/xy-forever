"""An Open-XY ZIP tried with `xyf dev` leaves the mods as they were (target/menu/usb_menu_test_mods.cpp): its own set takes
the place of /yaffs2/open-xy for the one start, and goes back at the next start of the menu or the OS, whatever ended the
test. Of the test only the numbers of mods that had none stay, in state.json. A cut after every rename, and each state a cut can leave between
them, both ways. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import json
import shutil
import struct
import unittest
from types import SimpleNamespace
from unittest import mock

import pytest
import test_sim_device_uninstall as U
import test_sim_xyf_dev as X
from sim_base import UNAVAILABLE, tree
from test_open_xy_zip import open_xy_bundle_bytes, xymod
from test_sim_content_switch import Switch

from xy_forever import dev_entry, dev_persist, device_jobs, host_write, native_json, open_xy_mods, xyf
from xy_forever.usb_proto import ids
from xyf_dev.host import xyf_host

OWN, TEST = 'xy-forever/open-xy-own', 'xy-forever/open-xy-test'
M4 = xyf_host.KEYS['track4']
STATES = ('state.json', 'state.previous.json', 'state.damaged.json')
CRASH_AT = 0x8BFFF800, 0x800C1000  # where Open-XY's crash handler leaves its record: standard and full memory
CRASH = 0x52435850, 0xFFFFFFFF ^ 0x52435850  # its first two words


def settings(options=None, **on):
    value = {'schema': 'open-xy.settings', 'schema_version': 1}
    value['modules'] = {i: {'enabled': v} for i, v in on.items()}
    return json.dumps(value | {'options': options or {}}).encode()


def state(skipped=None, **numbers):
    value = {'schema': 'open-xy.state', 'schema_version': 1}
    value['numbers'] = {i: {'engine': n, 'page': n + 20} for i, n in numbers.items()}
    value['skipped'] = {i: {'crc32': '%08x' % crc, 'reason': 'crashed'} for i, crc in (skipped or {}).items()}
    return json.dumps(value).encode()


@pytest.mark.gate
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class DevMods(Switch, unittest.TestCase):
    base = X.DevEntry.base
    wait_os = X.DevEntry.wait_os

    @classmethod
    def setUpClass(cls):
        X.DevEntry.setUpClass.__func__(cls)
        cls.builds = []
        for word in (b'1', b'2'):
            mods = {'modules/dust.xymod': xymod('dust') + word * 4, 'modules/nova.xymod': xymod('nova')}
            mods = {path: cls.whole(data) for path, data in mods.items()}
            machines = {'nova': {'engine': 40, 'page': 60}}
            path = cls.work / ('build-%s.zip' % word.decode())
            path.write_bytes(
                open_xy_bundle_bytes(
                    cls.image,
                    X.BUILD,
                    loader=mods | {'settings.json': settings(dust=True, nova=True)},
                    source_sha256=X.sha256_hex(cls.stock),
                    layout={'format': 'opxy-layout/1', 'profile': 'opxy-1.2.1', 'machines': machines},
                )
            )
            cls.builds.append(path)

    @staticmethod
    def whole(data):
        """A package with its size and checksum made right again."""
        import zlib

        data = bytearray(data)
        struct.pack_into('<II', data, 8, len(data), 0)
        struct.pack_into('<I', data, 12, zlib.crc32(data))
        return bytes(data)

    def prepare(self, root):
        self.live = root / 'open-xy'
        if 'no_folder' in self._testMethodName:
            return
        files = {
            'modules/dust.xymod': xymod('dust'),
            'modules/silt.xymod': xymod('silt'),
            'settings.json': settings({'heap': 1.50}, dust=False, silt=True, gone=False),
            'state.json': state({'silt': 7}, dust=30, silt=31),
            'crash.json': b'{"mine": 1}',
            'logs/status-gui.json': b'{"mine": 2}',
        }
        for name, data in files.items():
            (self.live / name).parent.mkdir(parents=True, exist_ok=True)
            (self.live / name).write_bytes(data)

    def owned(self):
        return {name: data for name, data in tree(self.live).items() if name != 'state.json'}

    def state(self):
        return json.loads((self.live / 'state.json').read_bytes())

    def dev_run(self, build=0, code=0, **given):
        """`xyf dev ZIP`: its lines."""
        lines = []
        args = SimpleNamespace(sdk=self.work, stock_os=None, wait=1.0, verbose=False, watch=False, persist=False)
        vars(args).update(given)

        def connect(*_args, **_kwargs):
            self.dev = self.connect()
            return self.dev, 'sim', self.dev.hello()[1]

        with (
            mock.patch.object(xyf, 'remember_dev'),
            mock.patch.object(dev_entry, 'STOCK_SHA256', X.sha256_hex(self.stock)),
        ):
            found = xyf.dev_build(args, self.builds[build], out=lines.append, connect=connect, menu=lambda *_: False)
        self.assertEqual(found, code, lines)
        return lines

    def trial(self, build=0):
        """`xyf dev ZIP`, until its OS runs on its own set."""
        lines = self.dev_run(build)
        self.wait_os()
        return lines

    def loads(self, **more):
        """What the build's loader leaves: a number for a mod, one of the owner's moved and its old number given to
        another, a skipped one, a crash, its logs. The numbers the owner's state.json has after it."""
        found = self.state()
        numbers = found['numbers'] | {'echo': {'engine': 50, 'page': 70}}
        found['numbers'] = numbers | {'nova': {'engine': 90, 'page': 91}, 'foxt': numbers['nova']}
        found['skipped'] = {'nova': {'crc32': '00000009', 'reason': 'crashed'}}
        for name, data in {
            'state.json': json.dumps(found | more).encode(),
            'crash.json': b'{}',
            'logs/gui.log': b'x',
        }.items():
            (self.live / name).parent.mkdir(exist_ok=True)
            (self.live / name).write_bytes(data)
        return numbers

    def crashed(self):
        """An exception on each processor, in either memory layout: Open-XY's handler leaves its record in SDRAM."""
        for side in 'ab':
            for at in CRASH_AT:
                for k, word in enumerate(CRASH):
                    self.assertTrue(self.sim.control('poke %s %d %d' % (side, at + 4 * k, word))['ok'])

    def crash_records(self):
        """How many of them the next start of the OS would find."""
        return sum(
            self.sim.control('peek %s %d' % (side, at))['words'][:2] == list(CRASH) for side in 'ab' for at in CRASH_AT
        )

    def plain(self):
        previous = self.sim.status()['power_ons']
        self.sim.control('power plain')
        self.wait_os(previous)

    def back(self, owned, numbers, skipped=None):
        """The owner's set is in place, every number with it, and none of the test's records."""
        self.assertEqual(self.owned(), owned)
        self.assertEqual(self.state()['numbers'], numbers)
        self.assertEqual(
            self.state()['skipped'], json.loads(state({'silt': 7} if skipped is None else skipped))['skipped']
        )
        self.assertFalse((self.root / OWN).exists())
        self.assertFalse([name for name in STATES if (self.root / TEST / name).exists()])

    def test_a_test_runs_on_its_own_set_and_a_plain_start_brings_the_owners_back(self):
        owned, held = self.owned(), self.state()['numbers']
        self.trial()
        self.assertEqual(sorted(p.name for p in (self.live / 'modules').iterdir()), ['dust.xymod', 'nova.xymod'])
        self.assertEqual(len((self.live / 'modules/dust.xymod').read_bytes()), len(xymod('dust')) + 4)
        found = json.loads((self.live / 'settings.json').read_bytes())
        self.assertEqual({i: m['enabled'] for i, m in found['modules'].items()}, {'dust': True, 'nova': True})
        self.assertEqual(found['options'], {'heap': 1.5})
        self.assertFalse((self.live / 'crash.json').exists())
        numbers = self.state()['numbers']
        self.assertEqual({i: numbers[i] for i in held}, held)
        self.assertEqual(numbers['nova'], {'engine': 40, 'page': 60})  # the build's own
        numbers = self.loads()
        self.plain()
        self.assertEqual(self.lines('menu: boots the default ')[-1], self.base)
        self.assertTrue(int(self.lines('menu: power-on converge: doubt ')[-1]) & 2048)
        self.back(owned, numbers)
        doubts = len(self.lines('menu: power-on converge: doubt '))
        self.plain()  # and the one after has nothing to do
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), doubts)
        self.back(owned, numbers)

    def test_a_second_run_sends_only_what_changed(self):
        owned = self.owned()
        self.trial()
        numbers = self.loads()
        self.sim.control('power play')  # as the OS restarted into the menu
        self.reconnect()
        lines = self.trial()
        self.assertTrue(any('mod files sent: 0 of 2' in line for line in lines), lines)
        self.assertFalse((self.live / 'crash.json').exists())  # the first test's
        self.assertEqual(self.state()['skipped'], {'silt': {'crc32': '00000007', 'reason': 'crashed'}})
        self.assertEqual(self.state()['numbers'], numbers)
        self.sim.control('power play')
        self.reconnect()
        lines = self.trial(1)
        self.assertTrue(any('mod files sent: 1 of 2' in line for line in lines), lines)
        self.menu_again()
        self.back(owned, numbers)

    def test_the_menu_shows_the_owners_mods_and_their_change_lasts(self):
        self.trial()
        numbers = self.loads()
        self.menu_again()
        changed = settings(silt=False)  # as the website turns one off, between two tests
        self.assertEqual(
            self.taken(lambda: host_write.write_stream(self.dev, open_xy_mods.SETTINGS, changed)[0]), ids.S_OK
        )
        owned = self.owned()
        self.assertEqual(owned['settings.json'], changed)
        self.trial()
        self.menu_again()
        self.back(owned, numbers)
        self.press(M4)  # the normal Open-XY, from the menu
        self.os_runs()
        self.back(owned, numbers)

    def test_a_crash_of_the_test_build(self):
        owned = self.owned()
        self.trial()
        numbers = self.loads()
        self.crashed()
        self.sim.control('os reboot')  # its watchdog's reset: no power cycle
        self.reconnect()
        self.sim.settle()
        self.back(owned, numbers)
        self.assertEqual(self.crash_records(), 0)  # Open-XY would lay it on the owner's mods
        self.press(M4)
        self.os_runs()
        self.back(owned, numbers)

    def test_a_full_drive_keeps_the_owners_state_as_it_was(self):
        owned, held = self.owned(), self.state()['numbers']
        self.trial()
        self.loads()
        self.sim.set('space', 0)
        self.sim.control('os reboot')
        self.reconnect()
        self.sim.settle()
        self.back(owned, held | {'nova': {'engine': 40, 'page': 60}})
        self.sim.set('space', -1)
        self.press(M4)
        self.os_runs()

    def test_state_files_the_swap_must_not_replace(self):
        self.trial()
        self.loads()
        self.menu_again()
        numbers = {'echo': {'engine': 50, 'page': 70}}
        whole = state(dust=30)
        for name, files, kept in (
            ('more than Open-XY reads', {'state.json': whole + b' ' * 40000}, None),
            ('damaged', {'state.json': b'{'}, None),
            ('only the copy left of it', {'state.previous.json': whole}, json.loads(whole)['numbers'] | numbers),
        ):
            with self.subTest(name):
                self.place({'state.json': state(dust=90, echo=50)}, files, None)
                self.plain()
                if kept is None:
                    self.assertEqual({n: d for n, d in tree(self.live).items() if n in STATES}, files)
                else:
                    self.assertEqual(self.state()['numbers'], kept)
                self.assertFalse((self.root / OWN).exists())

    def test_a_first_test_with_no_folder(self):
        self.assertFalse(self.live.exists())
        self.trial()
        numbers = self.loads()
        self.plain()
        self.back({}, numbers, {})

    def test_a_test_build_that_cannot_start_leaves_the_menu_with_the_owners_set(self):
        self.trial()
        numbers = self.loads()
        self.menu_again()
        owned = self.owned()
        self.sim.set('rename_fault_kind', 1)
        for nth in range(1, 40):  # each rename of the plan refused in turn: the content's first, the mods' last
            self.crashed()  # the owner's Open-XY did, and has not read its record yet
            self.sim.set('rename_fault', nth)
            once = self.taken(lambda: device_jobs.converge(self.dev, device_jobs.ONCE, dev_entry.ENTRY)[0])
            self.assertEqual(once, ids.S_OK)
            ended = self.until(self.ended, 'the plan or the OS')
            self.sim.set('rename_fault', 0)
            if len(self.lines('fault: rename failed')) != nth:
                break
            if ended == 'menu':
                self.sim.settle()
                self.back(owned, numbers)
                self.assertEqual(self.crash_records(), 4)  # it still will
            self.plain()  # what else failed is repaired
            self.back(owned, numbers)
            self.menu_again()
        self.assertEqual(ended, 'os')
        self.assertEqual(len(self.lines("menu: save failed: Can't switch to the other mods.")), 3)

    def ended(self):
        if self.sim.status()['b'] == 'os':
            return 'os'
        try:
            code, found = device_jobs.converge(self.dev, device_jobs.REPORT)
        except OSError:
            return None
        return 'menu' if not code and found['state'] in (0, device_jobs.ENDED) else None

    def cut_at_each_rename(self, start):
        """start() with the power cut right after the first rename, the second, ... until none is left; after each the
        owner's set is back by itself."""
        self.left = set()  # which of the live, the owner's and the test's folder a cut left
        for nth in range(1, 60):
            self.sim.set('rename_fault_kind', 3)  # A does nothing after it: the disk stands as the cut leaves it
            self.sim.set('rename_fault', nth)
            yield nth
            start()
            self.until(lambda: self.sim.status()['a_silent'] or self.sim.status()['b'] == 'os', 'a cut or the OS')
            self.sim.set('rename_fault', 0)
            if not self.sim.status()['a_silent']:
                return
            self.left.add(tuple((self.root / name).exists() for name in ('open-xy', OWN, TEST)))
            self.sim.set('a_silent', 0)
            self.plain()

    def test_a_cut_after_each_rename_on_the_way_to_the_test(self):
        self.trial()
        numbers = self.loads()
        self.menu_again()
        owned = self.owned()

        def start():
            try:
                self.taken(lambda: device_jobs.converge(self.dev, device_jobs.ONCE, dev_entry.ENTRY)[0])
            except OSError:
                pass  # the cut came before the answer

        for nth in self.cut_at_each_rename(start):
            if nth > 1:
                self.back(owned, numbers)
                self.menu_again()
        self.assertTrue((self.live / 'modules/nova.xymod').exists())
        self.assertEqual(self.left, {(True, False, True), (False, True, True), (True, True, False)})

    def test_a_cut_after_each_rename_on_the_way_back(self):
        owned = self.owned()
        self.trial()
        numbers = self.loads()
        live, parked = tree(self.live), tree(self.root / OWN)
        for nth in self.cut_at_each_rename(lambda: self.sim.control('power plain')):
            if nth > 1:
                self.back(owned, numbers)
                self.place(live, parked, None)
        self.back(owned, numbers)
        self.assertEqual(self.left, {(True, True, False), (False, True, True), (True, False, True)})

    def place(self, live, own, test):
        """The three folders as a cut could leave them (None: no such folder)."""
        for folder, files in ((self.live, live), (self.root / OWN, own), (self.root / TEST, test)):
            shutil.rmtree(folder, ignore_errors=True)
            if files is not None:
                folder.mkdir(parents=True)
                for name, data in files.items():
                    (folder / name).parent.mkdir(parents=True, exist_ok=True)
                    (folder / name).write_bytes(data)

    def test_every_state_a_cut_can_leave(self):
        owned, before = self.owned(), tree(self.live)
        self.trial()
        numbers = self.loads()
        test = tree(self.live)
        bare = {name: data for name, data in test.items() if name not in STATES}
        merged = before | {'state.json': json.dumps(json.loads(before['state.json']) | {'numbers': numbers}).encode()}
        held = json.loads(before['state.json'])['numbers']
        half = bare | {'state.json': before['state.json']}
        for what, live, own, parked, kept in (
            ('the owner parked', None, before, bare, held),
            ('one record copied', None, before, half, held),
            ('the test in place', half, before, None, held),
            ('numbers taken over', test, merged, None, numbers),
            ('the test parked', None, merged, test, numbers),
            ('its records gone', None, merged, bare, numbers),
            ('another set there too', bare, merged, bare, numbers),
        ):
            with self.subTest(what):
                self.place(live, own, parked)
                self.plain()
                self.back(owned, kept)
                self.assertEqual((self.root / TEST / 'modules/nova.xymod').exists(), True)
        self.place(None, {}, bare)  # the first test of all, cut before the set was in place
        self.plain()
        self.assertEqual((tree(self.live), (self.root / OWN).exists()), ({}, False))

    def test_a_cable_pulled_while_sending(self):
        owned, held = self.owned(), self.state()['numbers']
        put, sent = host_write.put, []

        def pulled(dev, data, path, *args, **kwargs):
            if len(sent) == at:
                raise OSError('the cable was pulled')
            sent.append(path)
            return put(dev, data, path, *args, **kwargs)

        for at in range(4):
            sent.clear()
            with self.subTest(at=at), mock.patch.object(host_write, 'put', pulled):
                self.dev_run(code=1)
            self.assertEqual(self.owned(), owned)
            self.assertEqual({i: self.state()['numbers'][i] for i in held}, held)
            self.assertFalse((self.root / OWN).exists())
        (self.root / OWN).mkdir()  # the menu could not swap the last test's back: nothing is sent
        self.assertIn('restart the OP-XY into its menu', self.dev_run(code=2)[-1])
        (self.root / OWN).rmdir()
        self.trial()
        numbers = self.loads()
        self.plain()
        self.back(owned, numbers)

    def test_other_builds_and_persist_use_the_owners_set(self):
        self.trial()
        self.menu_again()
        live = tree(self.live)
        self.assertEqual(dev_entry.run(self.dev, self.bare, lambda _: None), 0)  # no loader said: a build folder
        self.wait_os()
        self.assertEqual(tree(self.live), live)
        self.assertFalse((self.root / OWN).exists())
        self.menu_again()
        mark = self.root / 'xy-forever/converged.json'
        waits = native_json.record(native_json.CONVERGED_SCHEMA, {'inputs': '0' * 64, 'default': self.base})
        mark.write_bytes(waits)  # a startup change does
        live = tree(self.live)
        with mock.patch.object(dev_persist, 'check_target'):
            self.assertIn('boot the saved setup', self.dev_run(persist=True, code=2)[-1])
            self.assertEqual(tree(self.live), live)  # refused before a mod is sent
            mark.unlink()
            self.dev_run(persist=True)
        self.wait_os()
        self.assertFalse((self.root / OWN).exists())
        self.assertTrue((self.live / 'modules/nova.xymod').exists())  # as before: its mods stay

    def test_an_xy_forever_without_the_swap_says_so_and_works_as_before(self):
        hello = xyf_host.Device.hello

        def older(dev, *args, **kwargs):
            answer = hello(dev, *args, **kwargs)
            dev.hello_info.proto = '1.58'
            return answer

        with mock.patch.object(xyf_host.Device, 'hello', older):
            lines = self.trial()
        self.assertTrue(any('Update XY Forever' in line for line in lines), lines)
        self.assertFalse((self.root / TEST).exists())
        self.assertTrue((self.live / 'modules/silt.xymod').exists())
        self.assertTrue((self.live / 'modules/nova.xymod').exists())


@pytest.mark.gate
@unittest.skipIf(U.UNAVAILABLE, U.UNAVAILABLE)
class DevModsUninstall(U.UninstallBase):
    def test_the_owners_mods_are_back_before_xy_forever_goes(self):
        own, test = {'settings.json': settings(silt=True)}, {'settings.json': settings(nova=True)}
        for folder, files in (('open-xy', test), (OWN, own)):  # as a swap that failed at the menu's start left them
            (self.root / folder).mkdir()
            for name, data in files.items():
                (self.root / folder / name).write_bytes(data)
        self.start_job()
        self.sim.until(lambda: not (self.root / OWN).exists(), 'the mods back', most=5)
        self.assertEqual(tree(self.root / 'open-xy'), own)
        self.assertEqual(tree(self.root / TEST), test)
        self.uninstalled()


if __name__ == '__main__':
    unittest.main()
