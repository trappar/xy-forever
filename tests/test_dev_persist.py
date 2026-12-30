"""The host side of a persistent development boot. No ports or stock files required."""

import hashlib
import struct
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from xy_forever import dev_entry, package_records, package_store, xyf, xyf_entry
from xy_forever import dev_persist as keep
from xy_forever import native_json as records
from xy_forever import usb_proto as P
from xy_forever.common import sha256_hex


class Memory:
    """Only the package I/O boundary and the menu are faked. Capture the real requests and state readers."""

    def __init__(self):
        self.data = {keep.SLOTS[0]: records.state_slot({'default': 'opxy-121'}, 1)}
        self.calls = []
        self.t = None
        self.error = None
        self.selected = None
        self.token = bytes(range(32))

    def __enter__(self):
        return self

    def __exit__(self, *args):
        pass

    def read(self, path, optional=False):
        return self.data.get(path) if optional else self.data[path]

    def read_file(self, path):
        return (0, self.data[path]) if path in self.data else (P.ids.S_NOT_FOUND, b'')

    def entries(self, path):
        prefix = path + '/'
        names = {key[len(prefix) :].split('/')[0] for key in self.data if key.startswith(prefix)}
        return [(1, 0, name.encode()) for name in names]

    def sha256(self, path, size):
        return hashlib.sha256(self.data[path]).digest()

    def replace(self, folder, files):
        package_store.validate(files)
        if self.error == 'upload':
            raise OSError('interrupted upload')
        self.data = {k: v for k, v in self.data.items() if not k.startswith(folder + '/')}
        self.data.update({folder + '/' + key: value for key, value in files.items()})

    def commit(self):
        slot = self.selected
        folder = package_store.LIBRARY + '/' + slot + '/'
        assets = {name[len(folder) :]: data for name, data in self.data.items() if name.startswith(folder + 'content/')}
        for name, data in assets.items():
            self.data['/yaffs2/' + name] = data
        record = [
            (name.removeprefix('content/'), sha256_hex(data))
            for name, data in sorted(assets.items())
            if name != 'content/op1_factory.json'
        ]
        if self.error == 'extra':
            record.append(('display/stale.svg', sha256_hex(b'stale')))
        if self.error == 'old':
            self.data[dev_entry.CONTENT_STATE + '.old'] = records.content_state('switching', slot)
        user = package_records.parse(self.data[folder + 'manifest.json'])['kind'] == dev_entry.KIND_CUSTOM
        if not user or self.error == 'touched':  # a user image boots as given: its save leaves the content state
            self.data[dev_entry.CONTENT_STATE] = (
                records.content_state('installed', slot, record) if assets else records.content_state('official')
            )
        config = records.config_document({'base': slot})
        self.data[keep.CONFIG] = config
        self.data[keep.MARK] = records.record(records.CONVERGED_SCHEMA, {'inputs': sha256_hex(config), 'default': slot})
        self.data[keep.SLOTS[1]] = records.state_slot({'default': slot}, len(self.calls) + 2)
        if self.error == 'content':
            self.data['/yaffs2/content/op1_factory.json'] = b'damaged'
        if self.error == 'config':
            self.data[keep.CONFIG] = records.config_document({'base': 'opxy-121'})
        if self.error == 'image':
            self.data[folder + 'os.ldr'] = b'damaged'
        if self.error == 'default':
            del self.data[keep.SLOTS[1]]

    def call(self, kind, payload=b'', timeout=None):
        self.calls.append(kind)
        if kind == P.CONTINUE:
            self.continued = True
            return 0, b''
        version, mode = struct.unpack_from('<II', payload)
        token = self.token if mode == keep.SAVE else b''
        if kind != P.ids.MENU_CONVERGE or payload[-32:] != hashlib.sha256(payload[:-32] + token).digest():
            return P.ids.S_SHA, b''
        if version != 1 or mode not in (0, 3):
            raise AssertionError('unexpected menu mode')
        if mode == 3:
            self.selected = payload[8:-33].decode()
            return 0, struct.pack('<III', 1, 1, 0)
        if getattr(self, 'continued', False):  # the saved plan after menu.continue: booting, or the menu stays
            self.continued = False
            if self.error == 'plan':
                return 0, struct.pack('<III', 1, 2, 0) + b'pack import failed'
            return 0, struct.pack('<III', 1, 3, 0)
        if self.error == 'lost':
            raise TimeoutError('USB gone')
        if self.error == 'switch':
            return 0, struct.pack('<III', 1, 2, 0) + b'content refused'
        self.commit()
        return 0, struct.pack('<III', 1, 0, 0)


class Persist(unittest.TestCase):
    def setUp(self):
        self.device = Memory()
        session = mock.patch.object(package_store, 'Session', return_value=self.device)
        session.start()
        self.addCleanup(session.stop)
        self.lines = []
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def install(self, image=b'image', assets=True, kind=dev_entry.KIND_OPEN_XY):
        content = {'op1_factory.json': b'catalog', 'display/test.svg': b'icon'} if assets else {}
        return keep.run(self.device, image, content, kind, self.lines.append)

    def test_opt_in_and_old_firmware(self):
        self.assertFalse(xyf.parser().parse_args(['dev', 'out']).persist)
        self.assertTrue(xyf.parser().parse_args(['dev', '--persist', 'out']).persist)
        hello = 'XYF1;service=usb;role=b;proto=1.40;version=0.2.0;image=00000000;mode=product'
        dev = mock.Mock()
        with mock.patch('xy_forever.device_client.connect', return_value=(dev, 'mock', hello)):
            with self.assertRaisesRegex(xyf.Incompatible, 'needs 1.48'):
                xyf.checked_connect(1)
        dev.t.close.assert_called_once()
        dev.call.assert_not_called()

    def test_previous_firmware_survives_rotation(self):
        previous = None
        for index in range(5):
            image = ('build-%d' % index).encode()
            self.assertEqual(self.install(image), 0, self.lines)
            slot = keep.BUILDS[index % 3]
            self.assertEqual(keep.default(self.device), slot)
            self.assertEqual(
                self.device.calls[-4:], [P.ids.MENU_CONVERGE, P.ids.MENU_CONVERGE, P.CONTINUE, P.ids.MENU_CONVERGE]
            )
            folder = package_store.LIBRARY + '/' + slot
            manifest = package_records.parse(self.device.data[folder + '/manifest.json'])
            self.assertNotIn('generation', manifest)
            self.assertEqual(manifest['content'], 'development')
            self.assertEqual(self.device.data[folder + '/os.ldr'], image)
            if previous:
                name, earlier = previous
                self.assertEqual(self.device.data[name], earlier)
            previous = folder + '/os.ldr', image

    def test_plain_open_xy_image_installs_official_content(self):
        self.assertEqual(self.install(assets=False), 0, self.lines)
        self.assertEqual(self.device.data[dev_entry.CONTENT_STATE], records.content_state('official'))

    def test_a_user_image_boots_as_given(self):
        """Not an Open-XY build: kind custom, os.ldr and the manifest alone, and the content state as it was."""
        before = records.content_state('installed', 'opxy-121', [('display/mine.svg', sha256_hex(b'mine'))])
        self.device.data[dev_entry.CONTENT_STATE] = before
        self.assertEqual(self.install(assets=False, kind=dev_entry.KIND_CUSTOM), 0, self.lines)
        self.assertIn('xyf-keep-a selected for startup: it boots as given', self.lines[-2])
        folder = package_store.LIBRARY + '/xyf-keep-a/'
        self.assertEqual(
            sorted(k[len(folder) :] for k in self.device.data if k.startswith(folder)),
            ['files.sha256', 'manifest.json', 'os.ldr'],
        )
        fields = package_records.parse(self.device.data[folder + 'manifest.json'])
        self.assertEqual((fields['kind'], fields['source'], fields['name']), ('custom', 'xyf-persist', 'Development A'))
        self.assertEqual(self.device.data[dev_entry.CONTENT_STATE], before)
        self.device.calls.clear()
        self.device.error = 'touched'  # a save that changed the content state is not confirmed
        self.assertEqual(self.install(b'other', assets=False, kind=dev_entry.KIND_CUSTOM), 1, self.lines)
        self.assertIn('installed content does not match', self.lines[-1])
        self.assertNotIn(P.CONTINUE, self.device.calls)

    def test_a_user_image_never_ships_content(self):
        with self.assertRaisesRegex(dev_entry.Refused, 'only an Open-XY build ships content'):
            self.install(kind=dev_entry.KIND_CUSTOM)
        self.assertFalse(self.device.calls)

    def test_a_name_taken_by_another_firmware(self):
        """Development A belongs to its slot: another entry of that name (case aside) stops the save."""
        other = package_store.LIBRARY + '/user-dev-a/manifest.json'
        self.device.data[other] = xyf_entry.firmware_document('development a', '', 'custom', b'x')
        with self.assertRaisesRegex(dev_entry.Refused, 'another firmware is named development a'):
            self.install()
        self.assertFalse(self.device.calls)
        del self.device.data[other]
        for path, data in dev_entry.entry_files(b'old', {}, dev_entry.KIND_CUSTOM, slot=keep.BUILDS[0]).items():
            self.device.data[package_store.LIBRARY + '/' + keep.BUILDS[0] + '/' + path] = data
        self.assertEqual(self.install(), 0, self.lines)  # the slot's own name, Development A, is no clash

    def test_named_saves_keep_taking_turns(self):
        """--name: the next save under the same name goes to the next slot, the earlier one still holding it."""
        for slot in keep.BUILDS[:2]:
            code = keep.run(self.device, b'image', {}, dev_entry.KIND_CUSTOM, self.lines.append, name='With Morph32')
            self.assertEqual(code, 0, self.lines)
            self.assertEqual(keep.default(self.device), slot)
            manifest = self.device.data[package_store.LIBRARY + '/' + slot + '/manifest.json']
            self.assertEqual(package_records.parse(manifest)['name'], 'With Morph32')

    def test_content_needs_an_open_xy_build(self):
        """xyf dev refuses content/ with an image that is not Open-XY, or that it can't tell, before connecting."""
        build = Path(self.tmp.name) / 'mine'  # a standalone folder: os.ldr and content/
        (build / 'content').mkdir(parents=True)
        (build / 'os.ldr').write_bytes(b'image')
        (build / 'content' / 'op1_factory.json').write_bytes(b'catalog')
        for found, why in (
            (dev_entry.OTHER, 'not an Open-XY build on stock OS 1.2.1, so it boots as given: remove content/'),
            (dev_entry.UNKNOWN, "can't tell whether the os.ldr is an Open-XY build.*`xyf stock-os`.*--sdk DIR"),
        ):
            with self.subTest(found=found), mock.patch.object(dev_entry, 'check_image'):
                with mock.patch.object(dev_entry, 'which', return_value=found):
                    lines = []
                    args = SimpleNamespace(persist=True, watch=False, stock_os=None, sdk=None)
                    code = xyf.dev_build(args, build, lines.append, connect=lambda *a, **k: self.fail('connected'))
                    self.assertEqual(code, 2)
                    self.assertRegex(lines[0], '^xyf dev: refused: .*' + why)

    def test_interruption_never_sends_continue(self):
        for problem in ('upload', 'switch', 'lost', 'content', 'config', 'image', 'default', 'extra', 'old'):
            with self.subTest(problem=problem):
                self.device.data = {keep.SLOTS[0]: records.state_slot({'default': 'opxy-121'}, 1)}
                self.device.error = problem
                self.assertEqual(self.install(), 1, self.lines)
                self.assertNotIn(P.CONTINUE, self.device.calls)
                if problem in ('upload', 'switch', 'lost'):
                    self.assertEqual(keep.default(self.device), 'opxy-121')
                    self.assertNotIn(keep.CONFIG, self.device.data)

    def test_a_plan_that_stays_in_the_menu_is_a_failure(self):
        """menu.continue runs the saved plan first; when it ends without booting, the boot step says why."""
        self.device.error = 'plan'
        self.assertEqual(self.install(), 1, self.lines)
        self.assertEqual(self.device.calls[-2:], [P.CONTINUE, P.ids.MENU_CONVERGE])
        self.assertEqual(self.lines[-1], 'xyf dev: the OP-XY stayed in its menu: pack import failed')

    def test_never_overwrite_unrelated_firmware_or_interrupted_switch(self):
        path = package_store.LIBRARY + '/' + keep.BUILDS[0] + '/manifest.json'
        self.device.data[path] = dev_entry.entry_files(b'other', {}, dev_entry.KIND_CUSTOM)['manifest.json']
        with self.assertRaisesRegex(dev_entry.Refused, 'already used'):
            self.install()
        self.device.data[dev_entry.CONTENT_STATE] = records.content_state('switching', 'other')
        with self.assertRaisesRegex(dev_entry.Refused, 'needs repair'):
            self.install()
        self.assertFalse(self.device.calls)

    def test_changed_pack_or_mod_settings_are_not_acknowledged(self):
        self.assertEqual(self.install(), 0)
        self.device.calls.clear()
        saved = keep.default(self.device)
        for pending in ({'packs': 'mine.tfw'}, {'memory': 'expanded'}):
            self.device.data[keep.CONFIG] = records.config_document({'base': saved, **pending})
            with self.assertRaisesRegex(dev_entry.Refused, 'pending changes'):
                self.install()
        self.assertFalse(self.device.calls)
        self.assertNotIn(keep.BUILDS[1].encode(), [name for _, _, name in self.device.entries(package_store.LIBRARY)])

    def test_another_session_after_upload_invalidates_confirmation(self):
        (slot, token, _), _ = keep.stage(self.device, b'image', {}, dev_entry.KIND_CUSTOM)
        self.device.token = b'B' * 32
        self.assertFalse(keep.save(self.device, slot, token, self.lines.append)[0])
        self.assertEqual(keep.default(self.device), 'opxy-121')
        self.assertIsNone(self.device.selected)
        self.assertEqual(self.device.calls, [P.ids.MENU_CONVERGE])

    def test_menu_at_power_on_always_is_reported_never_changed(self):
        always = records.record(records.SETTINGS_SCHEMA, {'power_on': 'always'})
        self.device.data[keep.SETTINGS] = always
        self.assertEqual(self.install(), 0, self.lines)
        self.assertEqual(self.device.data[keep.SETTINGS], always)
        self.assertEqual(self.lines[-1], keep.ALWAYS)
        self.assertEqual(self.lines[-2], 'xyf dev: boot requested')

    def test_menu_at_power_on_play_held_or_unreadable_says_nothing_more(self):
        self.assertFalse(keep.menu_always(self.device))  # no settings.json: the default, Play held
        self.device.data[keep.SETTINGS + '.old'] = records.record(records.SETTINGS_SCHEMA, {'power_on': 'always'})
        self.assertTrue(keep.menu_always(self.device))  # between renames the .old record holds it
        self.device.data[keep.SETTINGS] = records.record(records.SETTINGS_SCHEMA, {'power_on': 'play'})
        self.assertFalse(keep.menu_always(self.device))
        self.assertEqual(self.install(), 0, self.lines)
        self.assertNotIn(keep.ALWAYS, self.lines)
