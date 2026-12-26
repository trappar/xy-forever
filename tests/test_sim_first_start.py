"""In the simulator: the first start keeps whatever was on the device. Before the install page copies XY Forever
over the root os.ldr it moves that file to /yaffs2/previous-os.ldr (missing, stock 1.2.1 or an older XY Forever: left
alone). The first start's setup then adds OS 1.2.1 from upgrade/ (when it is OS 1.2.1) and the previous OS as library
entry `previous` (its os.ldr moved in, not copied; "Open-XY <version>" when its boot label says so, else "Previous OS"),
whose content is the content as
found (kept once: its files stay in content/, and a switch away moves them into the entry), and makes it the default;
xy-forever/found.json says whether OS 1.2.1's content differs from official. Nothing is removed, no step says "not
official", and a nearly full device sets up all the same. One test runs the first start on each device state and boots
every entry (menu.converge mode 2), checking its content byte for byte; another picks OS 1.2.1 on the Firmware page and
boots it.
Synthetic images (sim_base's stock, test_xyf's assembly) and content. Needs clang++ and the private stock 1.2.1
images (skipped without them). No device access."""

import hashlib
import os
import struct
import zlib

import pytest
import test_sim_adopt as A
import test_sim_device_uninstall as U
import test_sim_firmware_import as T
from sim_base import CATALOG, OTP, UNAVAILABLE, Base, profile_for, stock
from test_sim_content_set import open_xy
from test_xyf import assemble

from xy_forever import device_jobs, firmware_tfw, native_json, package_store, xyf_entry
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xyf_dev import sim

STOCK = 'opxy-121'
PREVIOUS = 'previous'
UPGRADE = 'upgrade'  # upgrade/'s os.ldr when it is not OS 1.2.1
OPEN_XY = {  # Open-XY's files beside the official ones
    'display/fm2op.svg': b'<svg/>',
    'presets/fm2op/init.json': b'{}',
    'aux_presets/cv/one.json': b'{}',
}
LONG = 'presets/' + 'l' * 150 + '.json'  # a path no list holds: left where it is, shared by every entry
DEEP = 'a/b/c/deep.json'  # deeper than an entry's content/ can hold: left where it is too
# Many files, past the most the previous entry keeps: the rest stay where they are. That bound is 4093 on the device; here
# XYF_SIM_KEPT_MAX lowers it to KEPT, so MANY files take the same paths as thousands do there, at a tenth of the time.
MANY, KEPT = 400, 40
# A nearly full device: ROOM bytes free (the sim's space fault), the setup's own files fit (about 15 KiB here), a copy of
# BIG, the previous OS's own 1 MiB, does not.
BIG = {'samples/open-xy/big%d.wav' % i: bytes([i]) * 0x40000 for i in range(4)}
ROOM = 0x40000


def module(text, size=64):
    return text + b'\x11' * (size - len(text))


@pytest.mark.skipif(bool(UNAVAILABLE), reason=UNAVAILABLE or '-')
class FirstStart(A.AdoptBase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.image = stock()  # the synthetic OS 1.2.1, in upgrade/ (XYF_SIM_STOCK_OS: the adoption takes it)
        profile = profile_for(cls.image)
        cls.images = {
            'open-xy': assemble(cls.image, profile, module(b'OPEN 0.0.6-1.2.1\0')),
            # As large as the simulator's stock writer takes (10 KB and more): one the uninstall restores
            'open-xy-large': assemble(cls.image, profile, module(b'OPEN 0.0.6-1.2.1\0', 12288)),
            'unknown': assemble(cls.image, profile),
            'xyf': assemble(cls.image, profile, module(b'/yaffs2/xy-forever/firmware/')),
            '1.2.5': assemble(cls.image, profile, module(b'OP-XY 1.2.5')),
            '1.2.5-large': assemble(cls.image, profile, module(b'OP-XY 1.2.5', 12288)),
            'stock': cls.image,
        }

    def setUp(self):
        super().setUp()
        env = {
            A.ENV: A.official_env(A.OFFICIAL),
            'XYF_SIM_STOCK_OS': '%s %d' % (hashlib.sha256(self.image).hexdigest(), len(self.image)),
        }
        before = {k: os.environ.get(k) for k in env}
        os.environ.update(env)
        self.addCleanup(
            lambda: [os.environ.pop(k) if v is None else os.environ.update({k: v}) for k, v in before.items()]
        )

    # -- the device ------------------------------------------------------------------------------------
    def seed(
        self,
        previous=None,
        upgrade='stock',
        extras=None,
        catalog=CATALOG,
        removed=(),
        links=False,
        moved=False,
        version=None,
    ):
        """moved: the previous os.ldr where a first start cut after moving it left it (tmp/adopt-previous/); version:
        upgrade/'s os.version."""

        def seed(root):
            A.seeder(extras or {}, catalog)(root)
            for path in removed:
                (root / 'content' / path).unlink()
            if links:
                (root / 'content/display/link.svg').symlink_to('synth.svg')
            if upgrade != 'stock':
                target = root / sim.STOCK_UPGRADE
                if upgrade is None:
                    target.unlink()
                else:
                    target.write_bytes(self.images[upgrade] if upgrade in self.images else upgrade)
            if version is not None:
                (root / sim.STOCK_UPGRADE).with_name('os.version').write_bytes(version)
            if previous:
                path = root / ('xy-forever/tmp/adopt-previous/os.ldr' if moved else 'previous-os.ldr')
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(self.images[previous])
                self.previous_file = (self.images[previous], path.stat().st_ino)

        return seed

    def content(self):
        """/yaffs2/content/'s files and links: {path: bytes, or ('link', target)}."""
        top, out = self.root / 'content', {}
        for folder, dirs, files in os.walk(top):
            for name in files + [d for d in dirs if os.path.islink(os.path.join(folder, d))]:
                path = os.path.join(folder, name)
                rel = os.path.relpath(path, top).replace(os.sep, '/')
                out[rel] = ('link', os.readlink(path)) if os.path.islink(path) else open(path, 'rb').read()
        return out

    def first_start(self, seed, faults=None):
        """Run setup to the end and return the original content."""
        found = {}

        def seeded(root):
            seed(root)
            found.update(self.content())

        self.start(seed=seeded, faults=faults)
        self.finished()
        return found

    def boot_once(self, entry, again=True):
        """menu.converge mode 2 of entry, then both processors in the OS; the content then; the menu again (again)."""
        code, fields = device_jobs.converge(self.dev, device_jobs.ONCE, entry)
        self.assertEqual(code, 0, fields)
        self.wait(self.in_os, 'booted ' + entry)
        content = self.content()
        if not again:
            return content
        self.menu_again()
        return content

    def default(self):
        """The default the state slots on disk name (the newer valid slot), as A's scan picks it."""
        best = (-1, None)
        for name in ('state-a.json', 'state-b.json'):
            path = self.root / 'xy-forever' / name
            slot = native_json.parse_state_slot(path.read_bytes()) if path.exists() else None
            if slot is not None:
                best = max(best, (slot['seq'], slot.get('default')))
        return best[1]

    def library(self):
        folder = self.root / 'xy-forever/firmware'
        return sorted(p.name for p in folder.iterdir()) if folder.is_dir() else []

    def manifest(self, image, name, version, kind):
        fields = {'type': 'firmware', 'name': name, 'version': version, 'kind': kind, 'bytes': str(len(image))}
        fields.update({'crc32': '%08x' % (zlib.crc32(image) & 0xFFFFFFFF), 'sha256': hashlib.sha256(image).hexdigest()})
        return native_json.package_document({**fields, 'content': 'found'})

    def kept(self, found, bound=4096 - 3):
        """The files the previous entry keeps: regular files outside dlc/ and user/ that are not official content, at
        most two folders deep, with a path a list holds; the first ones (bytewise) up to its bound."""
        paths = sorted(
            p.encode()
            for p, data in found.items()
            if p not in A.OFFICIAL
            and not isinstance(data, tuple)
            and p.split('/')[0] not in ('dlc', 'user')
            and p.count('/') <= 2
            and len(p) + 8 <= 160
        )
        return {p.decode() for p in paths[:bound]}

    # -- the matrix ----------------------------------------------------------------------------------
    # -- the first firmware of an OP-XY whose setup found none ----------------------------------------
    def without_os(self):
        self.first_start(self.seed(upgrade=None))
        self.restart()
        (self.root / 'xy-forever/firmware').mkdir(exist_ok=True)

    def restart(self, play=True):
        if self.dev:
            self.dev.t.close()
            self.dev = None
        self.sim.stop()
        self.power_on(OTP, play)
        self.sim.settle()

    def startup(self):
        self.sim.settle()
        return native_json.config_read((self.root / 'xy-forever/config.json').read_bytes())['desired']['base']

    def publish(self, *names, remove=()):
        """As the website and xyf add send a bare os.ldr or an Open-XY .zip (and xyf dev its xyf-dev)."""
        with package_store.Session(self.dev) as session:
            for name in remove:
                session.remove(package_store.LIBRARY + '/' + name)
            for name in names:
                files = {
                    'os.ldr': self.image,
                    'manifest.json': xyf_entry.firmware_document(name, '1', 'custom', self.image),
                }
                files['files.sha256'] = package_store.list_text(files)
                session.publish(package_store.LIBRARY + '/' + name, files)

    def test_only_a_librarys_first_firmware_becomes_the_startup_by_itself(self):
        self.without_os()
        self.publish('xyf-dev')  # a trial
        self.assertEqual(self.startup(), '')
        self.publish('one', 'two')  # which one: the owner's to say
        self.assertEqual(self.startup(), '')
        self.publish('mine', remove=('one', 'two'))  # beside xyf dev's, the only one
        self.wait(lambda: self.startup() == 'mine', 'saved as the startup firmware')
        self.publish('later')
        self.assertEqual(self.startup(), 'mine')
        self.publish('new', remove=('mine', 'later'))  # the last one gone, then another
        self.wait(lambda: self.startup() == 'new', 'saved as the startup firmware')
        self.dev.t.close()
        self.dev = None
        self.sim.stop()
        self.power_on(OTP, play=False)
        self.wait(self.in_os, 'the startup firmware')

    def test_a_first_tfw_becomes_the_startup_and_boots(self):
        self.without_os()
        firmware_tfw.add_firmware(self.dev, bytes(T.firmware()))  # as xyf add
        self.press(U.M4)
        self.wait(self.in_os, 'the added firmware')
        self.restart()
        self.assertEqual(self.startup(), 'opxy-126')

    def test_a_first_tfw_in_the_inbox_boots_at_a_plain_power_on_or_is_set_aside(self):
        self.without_os()
        self.dev.t.close()
        self.dev = None
        self.sim.stop()
        inbox = self.root / 'xy-forever/inbox'
        inbox.mkdir(exist_ok=True)
        (inbox / 'bad.tfw').write_bytes(T.firmware(image=b'bad image' * 100))  # nobody picked it: not kept
        self.power_on(OTP, play=False)
        self.wait(lambda: (inbox / 'bad.tfw.failed').exists(), 'the bad file set aside')
        self.sim.settle()
        self.sim.stop()
        (inbox / 'good.tfw').write_bytes(T.firmware())
        self.power_on(OTP, play=False)
        self.wait(self.in_os, 'the added firmware')

    @pytest.mark.gate  # the first start keeps what it finds: a first start on each device state, every entry booted (a chain of ten)
    def test_every_device_state_completes_onboarding_with_the_content_kept(self):
        open_xy_extras = {**OPEN_XY, LONG: b'long', DEEP: b'deep'}
        many = {'kits/%02d/%04d.json' % (i % 8, i): b'%d' % i for i in range(MANY)}  # 50 a folder, as kits are
        states = {
            # name: (seed, previous name or None, OS 1.2.1 entry?, differ, the note)
            'clean stock; root os.ldr missing': (
                self.seed(),
                None,
                True,
                False,
                'OP-XY 1.2.1 is in the library and is the startup firmware.',
            ),
            'Open-XY': (
                self.seed('open-xy', extras=open_xy_extras, catalog=open_xy(), links=True),
                ('Open-XY', '0.0.6', 'open-xy'),
                True,
                False,
                'Startup: Open-XY 0.0.6; OP-XY 1.2.1 is on Firmware.',
            ),
            'stock file changed and deleted; root os.ldr stock': (  # previous-os.ldr: stock 1.2.1, not kept
                self.seed(
                    'stock',
                    extras={'samples/kick/one.wav': A.OFFICIAL['samples/kick/one.wav'] + b'!'},
                    removed=('display/synth.svg',),
                ),
                None,
                True,
                True,
                'OP-XY 1.2.1 is in the library and is the startup firmware.',
            ),
            'many files, long paths, links; root os.ldr unknown bytes': (
                self.seed('unknown', extras={**many, LONG: b'long', DEEP: b'deep'}, links=True),
                ('Previous OS', None, 'unverified'),
                True,
                False,
                'Startup: Previous OS; OP-XY 1.2.1 is on Firmware.',
            ),
            'cut after moving the previous os.ldr in': (
                self.seed('open-xy', extras=OPEN_XY, catalog=open_xy(), moved=True),
                ('Open-XY', '0.0.6', 'open-xy'),
                True,
                False,
                'Startup: Open-XY 0.0.6; OP-XY 1.2.1 is on Firmware.',
            ),
            "nearly full: no room for a copy of the previous OS's files": (
                self.seed('open-xy', extras={**OPEN_XY, **BIG}, catalog=open_xy()),
                ('Open-XY', '0.0.6', 'open-xy'),
                True,
                False,
                'Startup: Open-XY 0.0.6; OP-XY 1.2.1 is on Firmware.',
            ),
            'upgrade os.ldr changed': (
                self.seed('open-xy', upgrade=self.image[:-1] + bytes([self.image[-1] ^ 1]), extras=OPEN_XY),
                ('Open-XY', '0.0.6', 'open-xy'),
                False,
                None,
                'Startup: Open-XY 0.0.6; no OP-XY 1.2.1 in upgrade/.',
            ),
            'upgrade os.ldr missing': (
                self.seed('open-xy', upgrade=None, extras=OPEN_XY),
                ('Open-XY', '0.0.6', 'open-xy'),
                False,
                None,
                'Startup: Open-XY 0.0.6; no OP-XY 1.2.1 in upgrade/.',
            ),
            'official 1.2.5': (
                self.seed('1.2.5', upgrade='1.2.5', catalog=CATALOG.replace(b'"f1"', b'"f5"')),
                ('Previous OS', None, 'unverified'),
                False,
                None,
                'Startup: Previous OS; no OP-XY 1.2.1 in upgrade/.',
            ),
            'no OS at all; root os.ldr an older XY Forever': (
                self.seed('xyf', upgrade=None),
                None,
                False,
                None,
                'Add firmware anytime. Stock recovery is optional.',
            ),
        }
        upgrade_entry = {'upgrade os.ldr changed'}  # upgrade/'s OS, not OS 1.2.1 nor the previous one, kept too
        for name, (seed, previous, stock_entry, differs, note) in states.items():
            with self.subTest(state=name):
                if self.sim:
                    self.tearDown()
                    self.setUp()
                bound = KEPT if name.startswith('many') else 4096 - 3
                full = name.startswith('nearly full')  # room for the setup's own files, not for BIG again
                os.environ['XYF_SIM_KEPT_MAX'] = str(bound)
                try:
                    found = self.first_start(seed, {'space': ROOM} if full else None)
                finally:
                    del os.environ['XYF_SIM_KEPT_MAX']
                self.assertEqual(self.lines('menu: save failed: '), [], name)
                self.assertIn(note, self.lines('menu: line: '))
                self.sim.advance(5100)
                gone = [line.split(' at ', 1)[0] for line in self.lines('menu: line gone: ')]
                self.assertEqual(gone, [note])
                log = (self.dir / 'log.txt').read_text(errors='replace').lower()
                self.assertNotIn('not official', log)
                self.assertNotIn('not the official', log)
                want = ([STOCK] if stock_entry else []) + ([PREVIOUS] if previous else [])
                self.assertEqual(self.library(), sorted(want + ([UPGRADE] if name in upgrade_entry else [])))
                # A previous-os.ldr is moved in, or (stock 1.2.1, held by the OS 1.2.1 entry) removed
                self.assertEqual((self.root / 'previous-os.ldr').exists(), name.startswith('no OS'))
                if want:
                    self.assertEqual(self.default(), PREVIOUS if previous else STOCK)
                note_file = self.root / 'xy-forever/found.json'
                self.assertEqual(
                    note_file.read_bytes() if note_file.exists() else None,
                    None if differs is None else sim.found_text(differs),
                )
                self.assertEqual(self.content(), found)  # nothing removed, nothing moved
                if stock_entry:  # XY Forever's official copy, the OS 1.2.1 entry's list and the catalog it names
                    saved = self.root / 'xy-forever/content-official'
                    self.assertEqual(
                        ((saved / 'op1_factory.json').read_bytes(), (saved / 'content.sha256').read_bytes()),
                        (CATALOG, (self.root / 'xy-forever/firmware' / STOCK / 'content.sha256').read_bytes()),
                    )
                kept = self.kept(found, bound) if previous else set()
                if previous:
                    image, inode = self.previous_file
                    self.assertEqual(
                        (self.root / 'xy-forever/firmware/previous/manifest.json').read_bytes(),
                        self.manifest(image, *previous),
                    )
                    own_image = self.root / 'xy-forever/firmware/previous/os.ldr'
                    self.assertEqual(own_image.read_bytes(), image)
                    self.assertEqual(own_image.stat().st_ino, inode)  # moved in, not copied: no second copy
                    self.assertFalse((self.root / 'previous-os.ldr').exists())
                    self.assertFalse((self.root / 'xy-forever/tmp/adopt-previous').exists())
                    self.assertEqual(len(kept) == KEPT, name.startswith('many'))  # the rest: left in content/
                    own = self.root / 'xy-forever/firmware/previous/content'  # kept once: only the catalog copied
                    self.assertEqual(sorted(p.name for p in own.rglob('*') if p.is_file()), ['op1_factory.json'])
                # each entry boots its own content: the previous one as found; OS 1.2.1 without what the previous
                # entry keeps, its op1_factory.json put back when Open-XY added to it
                stock_content = {p: d for p, d in found.items() if p not in kept}
                if stock_content.get('op1_factory.json') == open_xy():
                    stock_content['op1_factory.json'] = CATALOG
                expected = {STOCK: stock_content, PREVIOUS: found}
                for (
                    entry
                ) in want:  # OS 1.2.1 first: from the previous entry's content (moved, no room needed), then back
                    if full and entry == PREVIOUS:
                        self.sim.set('space', -1)  # its files into the blob store: a copy each, as every switch
                    self.assertEqual(self.boot_once(entry, entry != want[-1]), expected[entry], entry)

    @pytest.mark.gate
    def test_each_os_file_is_read_only_as_often_as_it_is_checked(self):
        """upgrade/'s stock os.ldr read twice (hashed, then copied: its copy read back against that hash), never
        hashed again for the upgrade entry; the previous OS moved in is not read back (a rename moves no bytes)."""
        watched = ['/yaffs2/' + sim.STOCK_UPGRADE, '/yaffs2/xy-forever/tmp/adopt-opxy-121/os.ldr']
        watched.append('/yaffs2/xy-forever/tmp/adopt-previous/os.ldr')
        os.environ['XYF_SIM_WATCH_READS'] = ','.join(watched)
        self.addCleanup(os.environ.pop, 'XYF_SIM_WATCH_READS')
        self.first_start(self.seed('open-xy', extras=OPEN_XY, catalog=open_xy()))
        self.assertEqual(self.library(), [STOCK, PREVIOUS])
        self.assertEqual(self.sim.status()['watched_reads'][:3], [2 * len(self.image), len(self.image), 0])

    @pytest.mark.gate
    def test_no_os_setup_preserves_the_stock_files_and_stays_usable(self):
        self.first_start(self.seed(upgrade=None))
        self.assertEqual(self.library(), [])
        self.assertEqual(self.lines('menu: save failed: '), [])
        self.assertEqual((self.root / 'xy-forever/recovery/content.sha256').read_bytes(), A.official_list())
        code, payload = self.dev.call(ids.RECOVERY, bytes(4))
        self.assertEqual(code, 0)
        self.assertEqual(struct.unpack('<5I', payload), (0, 1, 0, 1, 839))
        self.menu_again()
        self.assertEqual(self.setup_record(), A.SETUP_DONE)
        self.assertEqual(self.lines('menu: save failed: '), [])
        self.assertEqual(self.dev.call(ids.RECOVERY, bytes(4))[0], 0)

    @pytest.mark.gate
    def test_a_stock_check_from_a_computer_waits_until_the_setup_ended(self):
        """boot.recovery 1 asked from the first moment on, over every gap between two setup jobs: busy until the
        setup ended (it would take the job slot from the next step), then the check runs."""
        self.start(seed=self.seed('open-xy'), slow_ms=5)
        while (code := self.dev.call(ids.RECOVERY, struct.pack('<I', 1))[0]) == ids.S_BUSY:
            self.assertEqual(self.lines('menu: save failed: '), [])
            self.sim.advance(1 if self.lines('setup: due') else 5)
        self.assertEqual(code, 0)
        self.assertTrue(self.lines('setup: ended'))
        self.finished()
        self.assertEqual(self.library(), [STOCK, PREVIOUS])

    @pytest.mark.gate
    def test_upgrade_os_missing_adopts_a_stock_root_os(self):
        """upgrade/firmware/blackfin/bin/os.ldr missing, the root os.ldr stock 1.2.1 (as an uninstall leaves it):
        the OS 1.2.1 entry is made from it, byte-exact, and is the default."""
        seed = self.seed(upgrade=None)

        def stock_root(root):
            seed(root)
            (root / 'os.ldr').write_bytes(self.image)

        self.first_start(stock_root)
        self.assertEqual(self.library(), [STOCK])
        self.assertEqual(self.default(), STOCK)
        entry = self.root / 'xy-forever/firmware' / STOCK
        self.assertEqual((entry / 'os.ldr').read_bytes(), self.image)
        self.assertEqual((self.root / 'os.ldr').read_bytes(), self.image)  # copied, the root left as it was

    @pytest.mark.gate
    def test_a_stock_previous_os_is_removed_once_adopted(self):
        """upgrade/ without os.ldr, previous-os.ldr stock 1.2.1 (the install page moved it there): the OS 1.2.1
        entry is made from it, then the file is removed (we made it)."""
        self.first_start(self.seed('stock', upgrade=None))
        self.assertEqual(self.library(), [STOCK])
        self.assertEqual((self.root / 'xy-forever/firmware' / STOCK / 'os.ldr').read_bytes(), self.image)
        self.assertFalse((self.root / 'previous-os.ldr').exists())

    @pytest.mark.gate
    def test_an_upgrade_os_other_than_1_2_1_gets_its_own_entry(self):
        """upgrade/'s os.ldr official 1.2.5 (an unknown hash) beside a stock previous-os.ldr: entry `upgrade`
        too, copied (upgrade/ as it was), named from upgrade/'s os.version, else "Official firmware"; never the default
        (OS 1.2.1 is), and it boots."""
        image = self.images['1.2.5']
        for version, name, number in ((b'1.2.5+0@0123abcd\n', 'OP-XY', '1.2.5'), (None, 'Official firmware', None)):
            with self.subTest(version=version):
                if self.sim:
                    self.tearDown()
                    self.setUp()
                found = self.first_start(self.seed('stock', upgrade='1.2.5', version=version))
                self.assertEqual(self.library(), [STOCK, UPGRADE])
                self.assertEqual(self.default(), STOCK)
                entry = self.root / 'xy-forever/firmware' / UPGRADE
                self.assertEqual((entry / 'os.ldr').read_bytes(), image)
                self.assertEqual((self.root / sim.STOCK_UPGRADE).read_bytes(), image)  # copied
                fields = {
                    'type': 'firmware',
                    'name': name,
                    'version': number,
                    'kind': 'unverified',
                    'bytes': str(len(image)),
                }
                fields = {k: v for k, v in fields.items() if v is not None}
                fields['crc32'] = '%08x' % (zlib.crc32(image) & 0xFFFFFFFF)
                fields['sha256'] = hashlib.sha256(image).hexdigest()
                self.assertEqual((entry / 'manifest.json').read_bytes(), native_json.package_document(fields))
                if version:
                    self.assertEqual(self.boot_once(UPGRADE, again=False), found)

    @pytest.mark.gate
    def test_an_upgrade_os_alone_boots_with_the_content_as_found(self):
        """upgrade/'s os.ldr official 1.2.5, no other OS file: it is copied in as the previous entry (named from
        upgrade/'s os.version, the content as found), the default, and it boots with that content."""
        image = self.images['1.2.5']
        found = self.first_start(self.seed(upgrade='1.2.5', version=b'1.2.5+0@0123abcd\n'))
        self.assertEqual(self.lines('menu: save failed: '), [])
        self.assertEqual(self.library(), [PREVIOUS])
        self.assertEqual(self.default(), PREVIOUS)
        self.assertIn('Startup: OP-XY 1.2.5; no OP-XY 1.2.1 in upgrade/.', self.lines('menu: line: '))
        entry = self.root / 'xy-forever/firmware' / PREVIOUS
        fields = {
            'type': 'firmware',
            'name': 'OP-XY',
            'version': '1.2.5',
            'kind': 'unverified',
            'bytes': str(len(image)),
        }
        fields['crc32'] = '%08x' % (zlib.crc32(image) & 0xFFFFFFFF)
        fields['sha256'] = hashlib.sha256(image).hexdigest()
        self.assertEqual(
            (entry / 'manifest.json').read_bytes(), native_json.package_document({**fields, 'content': 'found'})
        )
        self.assertEqual((self.root / sim.STOCK_UPGRADE).read_bytes(), image)  # copied
        self.assertEqual(self.boot_once(PREVIOUS, again=False), found)

    catalog, listed = Base.catalog, Base.listed  # B's menu catalog, read over USB

    def as_0_4_0(self, entry_id):
        """Entry entry_id's record as 0.4.0 wrote it (kind "custom", today's unverified), its files.sha256 line to
        match; then a restart, so the library is read again."""
        entry = self.root / 'xy-forever/firmware' / entry_id
        record = (entry / 'manifest.json').read_bytes()
        old = record.replace(b'"kind":"unverified"', b'"kind":"custom"')
        self.assertNotEqual(old, record)
        (entry / 'manifest.json').write_bytes(old)
        files = (entry / 'files.sha256').read_bytes()
        was, now = (hashlib.sha256(r).hexdigest().encode() for r in (record, old))
        self.assertIn(was, files)
        (entry / 'files.sha256').write_bytes(files.replace(was, now))
        self.menu_again()

    @pytest.mark.gate
    def test_a_0_4_0_previous_os_still_boots_with_its_own_content(self):
        """The previous entry 0.4.0 added (kind "custom") reads as unverified, not as a firmware the owner added:
        after OS 1.2.1 boots, the previous OS boots with its own content put back."""
        mine = 'presets/mine.json'
        self.first_start(self.seed('unknown', extras={mine: b'mine'}))
        self.assertNotIn(mine, self.boot_once(STOCK))
        self.as_0_4_0(PREVIOUS)
        self.assertEqual(self.listed(PREVIOUS)['kind'], 'unverified')
        self.assertEqual(self.boot_once(PREVIOUS, again=False)[mine], b'mine')

    @pytest.mark.gate
    def test_a_0_4_0_upgrade_entry_without_a_content_set_keeps_the_live_files(self):
        """0.4.0 stored upgrade as custom. An unverified loader without its own list leaves all files in place."""
        mine = 'presets/mine.json'
        self.first_start(self.seed('unknown', upgrade='1.2.5', version=b'1.2.5+0@0123abcd\n', extras={mine: b'mine'}))
        self.assertEqual(self.library(), [PREVIOUS, UPGRADE])
        self.as_0_4_0(UPGRADE)
        self.assertEqual(self.listed(UPGRADE)['kind'], 'unverified')
        before = self.content()
        self.assertEqual(before[mine], b'mine')
        self.assertEqual(self.boot_once(UPGRADE, again=False), before)

    @pytest.mark.gate
    def test_uninstall_restores_the_upgrade_entry_last(self):
        """No verified OS 1.2.1 (upgrade/'s is 1.2.5, the library's damaged) and no previous entry: the uninstall
        restores the upgrade entry's image, the content as it is."""
        found = self.first_start(self.seed('stock', upgrade='1.2.5-large', version=b'1.2.5+0@0123abcd\n'))
        self.assertEqual(self.library(), [STOCK, UPGRADE])
        library = self.root / 'xy-forever/firmware' / STOCK / 'os.ldr'
        data = library.read_bytes()
        library.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
        (self.root / 'xy-forever/recovery/os.ldr').unlink()
        os, _, target, token, name = U.UninstallBase.preview(self)
        self.assertEqual((os, target, name), (0, 3, 'OP-XY 1.2.5'))
        U.UninstallBase.start_job(self, token)
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the upgrade entry restored')
        image = self.images['1.2.5-large']
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(struct.unpack_from('<3I', raw), (3, len(image), zlib.crc32(image)))
        self.assertEqual((self.root / 'firmware.version').read_bytes(), b'1.2.5+0\n')
        self.assertEqual(self.content(), found)
        lines = lambda: [line.split(' at ', 1)[0] for line in self.lines('menu: usb line: ')]
        self.wait(lambda: 'Restarting into OP-XY 1.2.5' in lines(), 'its last line')
        self.assertFalse((self.root / 'os.ldr').exists())  # the uninstall's own copy
        self.assertIn('Restoring OP-XY 1.2.5', lines())

    @pytest.mark.gate
    def test_a_root_os_alone_becomes_the_previous_entry(self):
        """No upgrade/firmware/blackfin/bin/os.ldr, no previous-os.ldr, the root os.ldr Open-XY: it is moved in as the previous entry, the default."""
        seed = self.seed(upgrade=None, extras=OPEN_XY, catalog=open_xy())

        def open_xy_root(root):
            seed(root)
            (root / 'os.ldr').write_bytes(self.images['open-xy'])

        self.first_start(open_xy_root)
        self.assertEqual(self.library(), [PREVIOUS])
        self.assertEqual(self.default(), PREVIOUS)
        own = self.root / 'xy-forever/firmware/previous/os.ldr'
        self.assertEqual(own.read_bytes(), self.images['open-xy'])
        self.assertFalse((self.root / 'os.ldr').exists())  # moved in, not copied

    @pytest.mark.gate
    def test_uninstall_restores_the_previous_os_when_no_stock_copy(self):
        """No OS 1.2.1 anywhere: the uninstall restores the previous entry (Open-XY), its content as found, and
        says so."""
        found = self.first_start(self.seed('open-xy-large', upgrade=None, extras=OPEN_XY, catalog=open_xy()))
        self.assertEqual(self.library(), [PREVIOUS])
        self.assertEqual(self.dev.call(ids.UNINSTALL_START, struct.pack('<I', 1))[0], 0)
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the previous OS restored')
        image = self.images['open-xy-large']
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(struct.unpack_from('<3I', raw), (3, len(image), zlib.crc32(image)))
        self.assertEqual(self.content(), found)
        lines = lambda: [line.split(' at ', 1)[0] for line in self.lines('menu: usb line: ')]
        # The last line comes after the files are gone: wait for it, not for the folder alone.
        self.wait(lambda: lines()[-1:] == ['Restarting into Open-XY 0.0.6'], 'the restart line')
        self.assertFalse((self.root / 'os.ldr').exists())  # the uninstall's own copy
        self.assertIn('Restoring Open-XY 0.0.6', lines())

    @pytest.mark.gate
    def test_uninstall_offers_the_previous_os_when_the_factory_entry_is_gone(self):
        found = self.first_start(
            self.seed('open-xy-large', extras=OPEN_XY, catalog=open_xy(), removed=['display/synth.svg'])
        )
        (self.root / 'xy-forever/firmware' / STOCK).rename(self.dir / 'removed-entry')
        os, content, target, token, name = U.UninstallBase.preview(self)
        self.assertEqual((os, content, target, name), (1, 0, 2, 'Open-XY 0.0.6'))
        U.UninstallBase.start_job(self, token)
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the previous OS restored')
        image = self.images['open-xy-large']
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(struct.unpack_from('<3I', raw), (3, len(image), zlib.crc32(image)))
        self.assertEqual(self.content(), found)

    @pytest.mark.gate
    def test_uninstall_does_not_substitute_an_upgrade_for_the_confirmed_previous_os(self):
        self.first_start(self.seed('open-xy-large', upgrade='1.2.5-large', version=b'1.2.5+0@0123abcd\n'))
        os, _, target, token, name = U.UninstallBase.preview(self)
        self.assertEqual((os, target, name), (0, 2, 'Open-XY 0.0.6'))
        (self.root / 'xy-forever/firmware' / PREVIOUS / 'os.ldr').write_bytes(b'damaged')
        U.UninstallBase.start_job(self, token)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'destination changed')
        self.assertIn('Restore changed', self.job()[1]['detail'])
        self.assertEqual(U.UninstallBase.preview(self)[2], 3)
        raw = self.dir / 'bootpart.bin'
        self.assertFalse(raw.exists() and any(raw.read_bytes()[:512]))

    @pytest.mark.gate
    def test_uninstall_page_names_the_os_its_check_finds(self):
        """With stock copies gone, the page names an installable previous OS.
        If the previous file also fails verification, the page offers no target."""
        for damaged in (False, True):
            with self.subTest(damaged=damaged):
                if self.sim:
                    self.tearDown()
                    self.setUp()
                self.first_start(self.seed('open-xy-large', upgrade=None, extras=OPEN_XY, catalog=open_xy()))
                self.assertEqual(self.library(), [PREVIOUS])
                if damaged:
                    image = self.root / 'xy-forever/firmware' / PREVIOUS / 'os.ldr'
                    data = image.read_bytes()
                    image.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
                before = self.content()
                U.UninstallBase.uninstall_page(self)
                state = 4 if damaged else 3
                self.wait(lambda: self.lines(f'menu: uninstall restores: {state}'), 'the check')
                self.assertEqual(self.content(), before)

    press = U.UninstallBase.press
    until_more = U.UninstallBase.until_more

    # -- the menu --------------------------------------------------------------------------------------
    def key(self, code, presses=(1, 0)):
        for pressed in presses:
            self.assertEqual(self.dev.call(P.KEY, struct.pack('<II', code, pressed))[0], 0)

    @pytest.mark.gate  # setup now runs a second, full stock verification job
    def test_os_1_2_1_is_one_pick_away_on_the_firmware_page(self):
        """Kept: how an owner who had Open-XY goes back to OS 1.2.1, and to Open-XY again."""
        found = self.first_start(self.seed('open-xy', extras=OPEN_XY, catalog=open_xy()))
        self.assertEqual(self.default(), PREVIOUS)
        knob1, knob2, knob1_back, m1, m4 = 10, 11, 56, 6, 9
        for row_key, entry in ((knob1_back, STOCK), (A.KNOB1_FORWARD, PREVIOUS)):
            with self.subTest(entry=entry):
                for _ in range(5):
                    self.key(knob1_back)  # home: up to its first row, firmware
                self.key(knob1)  # Firmware opens, the startup base selected
                self.key(row_key)  # the other one
                self.key(knob2)  # picked: saved as the base
                self.wait(lambda: self.saved_base() == entry, 'the pick saved')
                self.sim.settle()  # read back: the next boot changes the base
                self.key(m1)  # home
                self.key(m4, (1,))  # converges to it and boots (no release reaches B)
                self.wait(self.in_os, 'booted ' + entry)
                content = self.content()
                want = {**{p: d for p, d in found.items() if p not in OPEN_XY}, 'op1_factory.json': CATALOG}
                self.assertEqual(content, want if entry == STOCK else found)
                self.menu_again()
                self.assertEqual(self.default(), entry)

    def saved_base(self):
        path = self.root / 'xy-forever/config.json'
        return native_json.config_read(path.read_bytes())['desired']['base'] if path.exists() else None
