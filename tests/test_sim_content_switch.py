"""The content switch on processor B in the simulator: config.startup with prepare of an entry whose content
is not installed makes /yaffs2/content/ match it first (a job), then writes the default.

official -> Open-XY build A -> Open-XY build B -> official, /yaffs2/content/ compared byte for byte (files and folders)
with the expected tree at each step: official files untouched, the catalog exact, A's own files gone under B,
everything of the builds gone at the end, content/dlc/ and an unknown file left alone. A fault, a power cut and A
going silent at every rename of a switch: the record says the old state, switching or the new one (never
absent), nothing is bootable while it says switching, B answers, the window closes, the default stays; a repeat
repairs. Refusals before any change; boot once refused; a plain power-on with content not usable changes no content,
record or default (it converges first, nothing to apply with no setup saved) and the menu says why.
Synthetic builds (sim_base's stock image, test_xyf's assembly), each pushed with its content as `xyf dev` pushes one
(package_store: its content retained as blobs, then the entry published). Needs clang++ and the private stock 1.2.1
images (skipped without them). No device access."""

import contextlib
import hashlib
import shutil
import sys
import tempfile
import threading
import unittest
from pathlib import Path

import pytest
import sim_disks
from sim_base import CATALOG, INSERTS, LIB, OFFICIAL, UNAVAILABLE, Base, profile_for, stock
from test_sim_stop_resume import PLAN_RUNNING
from test_xyf import assemble

from xy_forever import dev_entry, dev_persist, menu_log, native_json, package_store
from xy_forever import device_jobs as MS
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xy_forever.common import sha256_hex
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host as host

CONFIG = 'xy-forever/config.json'
RECORD = 'xy-forever/content-state.json'
MARK = 'xy-forever/converged.json'
SAVED = 'xy-forever/content-official'
PACK = b'{"folder":"mine"}'
STRAY = {'dlc/pack.bin': b'a dlc pack', 'stray.txt': b'not ours'}
PLAY, SHIFT = 51, 55
M1, M2, M3, M4, KNOB1, KNOB1_ON, KNOB1_BACK = (
    host.KEYS[k] for k in ('m1', 'm2', 'm3', 'm4', 'click1', 'knob1+', 'knob1-')
)


def with_machine(catalog, machine):
    """catalog as an Open-XY build leaves it: its machine's entry after the official engines."""
    at = INSERTS['engine_types']
    return catalog[:at] + (',\n    {"type": "%s"}\n' % machine).encode() + catalog[at:]


BUILDS = {  # each build's own content: A has files B lacks
    'alpha': {
        'op1_factory.json': with_machine(CATALOG, 'alpha'),
        'display/alpha.svg': b'<svg id="alpha"/>',
        'presets/alpha/default.json': b'{"alpha": 1}',
    },
    'gamma': {
        'op1_factory.json': with_machine(CATALOG, 'gamma'),
        'display/gamma.svg': b'<svg id="gamma"/>',
    },
}


def official_list():
    """content.sha256 of the seeded official content: each file's bytes are its path, the catalog CATALOG."""
    body = {p: (CATALOG if p == 'op1_factory.json' else p.encode()) for p in OFFICIAL}
    return body, ''.join('%s  %s\n' % (hashlib.sha256(body[p]).hexdigest(), p) for p in sorted(body))


def content(root):
    """/yaffs2/content/: {path: bytes} and the set of folders."""
    c = Path(root) / 'content'
    return (
        {p.relative_to(c).as_posix(): p.read_bytes() for p in c.rglob('*') if p.is_file()},
        {p.relative_to(c).as_posix() for p in c.rglob('*') if p.is_dir()},
    )


class Switch(Base):
    @classmethod
    def seed_content(cls):
        body, text = official_list()
        for path, data in {**body, **STRAY}.items():
            target = cls.seeded / 'content' / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        (cls.seeded / 'xy-forever/firmware' / cls.base / 'content.sha256').write_text(text)
        cls.official = content(cls.seeded)
        cls.official_text = text

    def build(self, name, saved=False):
        """Library entry name: an Open-XY build with content of its own (BUILDS[name]), pushed as `xyf dev` pushes
        one, its content not installed. saved: as `xyf dev --save` pushes it, a firmware the Firmware page lists."""
        stock_bytes = (self.root / LIB / self.base / 'os.ldr').read_bytes()
        image = assemble(stock_bytes, profile_for(stock_bytes), module=name.encode() * 16)
        own = BUILDS[name]
        files = dev_entry.entry_files(
            image, own, dev_entry.KIND_OPEN_XY, needs_os=sha256_hex(stock_bytes), **self.saved_as(name, saved)
        )
        with package_store.Session(self.dev) as session:
            session.retain([(sha256_hex(data), rel) for rel, data in own.items()], own)
            session.publish('%s/%s' % (package_store.LIBRARY, name), files)
        self.assertIn(MS.served(self.dev, out=lambda line: None), (0, ids.S_NOT_FOUND))
        return name

    def saved_as(self, name, saved):
        return dict(slot='A', name=name.title()) if saved else {}

    def expected(self, entry):
        """content/ after a finished switch to entry (None: the official content)."""
        files, dirs = dict(self.official[0]), set(self.official[1])
        if entry:
            mine = content(self.root / LIB / entry)
            files.update(mine[0])
            dirs |= mine[1]
        return files, dirs

    def record(self):
        path = self.root / RECORD
        return path.read_text() if path.exists() else None

    def state(self):
        """content-state.json's state ("official", "installed", "switching"), None without one."""
        path = self.root / RECORD
        return (native_json.content_state_head(path.read_bytes()) or {}).get('state', '?') if path.exists() else None

    def default(self):
        found = self.catalog()
        return found['items'][found['default']]['id'] if found['default'] < len(found['items']) else None

    def switch(self, entry):
        """config.startup with prepare; for a started switch, its job.status until the end (and the window closed)."""
        code = self.dev.set_startup(entry, prepare=True)
        return code, (self.finished(0) if code == ids.S_STARTED else None)

    def switched(self, entry, official=False, installed=False):
        """A switch to entry that succeeds (installed: its content may be in already, then no switch runs)."""
        code, f = self.switch(entry)
        if not (installed and code == 0):
            self.assertEqual(code, ids.S_STARTED)
            self.assertEqual((MS.PHASES[f['phase']], f['error'], f['detail']), ('done', 0, entry), f)
            self.assertEqual(f['done'], f['total'], f)
            # the menu's line: the progress, never the entry's id, then blank (the menu shows the new default itself;
            # its pass after the job's end sets it)
            self.sim.until(lambda: self.menu_lines()[-1:] == [' '], 'the menu line blank', 2000)
            lines = self.menu_lines()
            self.assertEqual(lines[-1], ' ', lines)
            self.assertEqual([line for line in lines if entry in line], [], lines)
        self.assertEqual(content(self.root), self.expected(None if official else entry))
        self.assertEqual(self.default(), entry)
        self.assertEqual(self.sim.status()['rw_open'], 0)
        if official:
            self.assertEqual(self.record().encode(), native_json.content_state('official'))
        return f

    def menu_lines(self):
        """Home's status line, each time the menu set it (the simulator's "menu: line:", as key_ui's status)."""
        return self.lines('] menu: line: ')

    def usable(self):
        return {i['id']: (i['usable'], i['content_missing']) for i in self.catalog()['items']}

    def replayed(self):
        """The menu finished what the journal holds, a host greeting it all along."""
        journal = self.root / 'xy-forever/job.json', self.root / 'xy-forever/job.json.old'
        self.until(lambda: self.dev.hello() and not any(p.exists() for p in journal), 'automatic replay')


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class SyntheticSwitch(Switch, unittest.TestCase):
    base = 'modbase'

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-simswitch-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.seed_base(stock(), CATALOG, official_list()[1])
        cls.seed_content()

    @pytest.mark.sim
    def test_round_trip_official_a_b_official(self):
        """Kept: The content switch round trip official, A, B, official."""
        a = self.build('alpha')
        self.assertEqual(self.record(), None)
        self.assertEqual(self.usable()[a], (False, True))
        f = self.switched(a)
        own = {p: b for p, b in content(self.root / LIB / a)[0].items() if p != 'op1_factory.json'}
        self.assertTrue(own, 'the synthetic build installs files of its own')
        for path, data in own.items():  # the kept and live paths share the blob, sealed read-only on the way
            blob = self.blob(data).stat()
            self.assertEqual(blob.st_mode & 0o777, 0o444, path)
            self.assertEqual(
                ((self.root / 'content' / path).stat().st_ino, (self.root / LIB / a / 'content' / path).stat().st_ino),
                (blob.st_ino, blob.st_ino),
                path,
            )
        self.assertEqual(
            self.record().encode(),
            native_json.content_state(  # each file's SHA-256 written
                'installed', a, [(p, hashlib.sha256(own[p]).hexdigest()) for p in sorted(own)]
            ),
        )
        log = (self.root / 'xy-forever/log/save-times.txt').read_text().splitlines()[-1]  # the switch's line
        fields = dict(f.split('=', 1) for f in log.split())
        self.assertEqual(
            (fields['kind'], fields['result'], fields['written'], fields['read']),
            ('switch', 'ok', str(len(own) + 1), '0'),
            log,
        )
        self.assertEqual((self.root / SAVED / 'content.sha256').read_text(), self.official_text)
        self.assertEqual((self.root / SAVED / 'op1_factory.json').read_bytes(), CATALOG)
        self.assertEqual(self.usable()[a], (True, False))
        self.assertEqual(self.usable()['opxy-121'], (False, True))  # stock entries need the official content
        self.assertEqual(self.dev.library_boot('opxy-121'), ids.S_NO_CONTENT)  # boot once: never installs
        print(
            '\nswitch to %s: %d steps, longest pass %d ms, %d ms device clock'
            % (a, f['steps'], f['longest_ms'], f['elapsed_ms']),
            file=sys.stderr,
        )
        b = self.build('gamma')  # pushed while A's content is installed
        rel, data = next(iter(own.items()))
        live = self.root / 'content' / rel
        live.unlink()
        live.write_bytes(data)
        self.assertNotEqual(live.stat().st_ino, self.blob(data).stat().st_ino)
        self.switched('opxy-121', official=True)
        live.parent.mkdir(parents=True, exist_ok=True)
        live.write_bytes(data)
        self.switched(a)
        self.assertEqual(live.stat().st_ino, self.blob(data).stat().st_ino)
        self.assertNotEqual(a, b)
        self.switched(b)
        gone = set(own) - set(content(self.root / LIB / b)[0])
        self.assertTrue(gone, 'A has files B lacks')
        self.assertFalse(gone & set(content(self.root)[0]))
        self.assertEqual(self.usable()[a], (False, True))
        self.switched('opxy-121', official=True)  # the Undo
        self.assertEqual(content(self.root), self.official)  # byte for byte, folders too
        self.assertTrue(all(self.blob(data).read_bytes() == data for data in own.values()))  # kept: A's entry
        self.assertEqual(self.record().encode(), native_json.content_state('official'))
        self.assertEqual(self.usable()['opxy-121'], (True, False))
        self.assertEqual(self.dev.set_startup('opxy-121-stock', prepare=True), 0)  # official: no switch
        self.assertEqual(self.dev.call(P.STATUS)[0], 0)

    def blob(self, data):
        return self.root / 'xy-forever/blobs' / hashlib.sha256(data).hexdigest()

    @pytest.mark.sim
    def test_a_damaged_blob_is_never_published(self):
        """Kept: the content switch's guard. A damaged blob, writable or read-only, whose entry's own file is damaged too fails
        the switch before any live path changes, and is left as it was. With the entry's file right again it is made
        again from that."""
        a = self.build('alpha')
        path, data = next((p, b) for p, b in content(self.root / LIB / a)[0].items() if p != 'op1_factory.json')
        blob, kept = self.blob(data), self.root / LIB / a / 'content' / path
        corrupt = bytes([data[0] ^ 1]) + data[1:]
        blob.unlink()
        blob.write_bytes(corrupt)
        kept.unlink()
        kept.write_bytes(corrupt)
        for read_only in (False, True):
            with self.subTest(read_only=read_only):
                if read_only:
                    blob.chmod(0o444)
                code, f = self.switch(a)
                self.assertEqual(
                    (code, MS.PHASES[f['phase']], MS.ERRORS[f['error']]), (ids.S_STARTED, 'failed', 'sha256'), f
                )
                self.assertEqual(blob.read_bytes(), corrupt)
                self.assertEqual(blob.stat().st_mode & 0o222 != 0, not read_only)
                self.assertFalse((self.root / 'content' / path).exists())
        kept.write_bytes(data)
        self.switched(a)
        self.assertEqual((blob.read_bytes(), blob.stat().st_mode & 0o777), (data, 0o444))

    def test_a_factory_file_an_open_xy_build_needs_is_named_as_121_s(self):
        for data in {path.read_bytes() for path in (self.root / 'content').rglob('*') if path.is_file()}:
            blob = self.blob(data)
            blob.parent.mkdir(exist_ok=True)
            blob.write_bytes(data)
            blob.chmod(0o444)
        saved = self.root / SAVED
        saved.mkdir(exist_ok=True)
        for name in 'managed.sha256', 'content.sha256':
            (saved / name).write_text(self.official_text)
        (saved / 'op1_factory.json').write_bytes(CATALOG)
        a = self.build('alpha')
        path = next(p for p in OFFICIAL if p != 'op1_factory.json')
        self.blob(path.encode()).unlink()
        f = self.switch(a)[1]
        self.assertEqual((MS.ERRORS[f['error']], f['code']), ('content', 6), f)
        self.assertIn('A file is missing or damaged. Add its .tfw again.', '\n'.join(menu_log.live(self.dev)[3]))
        self.assertEqual(self.dev.set_startup(a), 0)
        self.until(lambda: self.config_base() == a, 'the pick written')
        self.sim.settle()
        self.plan()
        self.until(lambda: MS.converge(self.dev, 0)[1]['state'] == MS.ENDED, 'the plan ended')
        self.assertEqual(
            MS.converge(self.dev, 0)[1]['reason'],
            'OP-XY 1.2.1 is incomplete: add its .tfw again.',
        )

    # -- the boot plan of a picked startup firmware (content, record, default, journal, workspace, fingerprint) --
    def firmware_row(self, entry):
        """From Home, the Firmware page with entry selected."""
        rows = [i['id'] for i in self.catalog()['items']]
        self.press(*[KNOB1_BACK] * 9, KNOB1, *[KNOB1_BACK] * 9, *[KNOB1_ON] * rows.index(entry))

    def version_of(self, entry, text):
        item = self.listed(entry)
        return text % ('%s %s' % (item['name'], item['version']))

    def changes(self, want):
        self.until(lambda: (self.lines('] menu: changes ') or [''])[-1] == want, want, 100)

    def test_boot_once_from_the_firmware_page(self):
        """m4 there: the firmware finds its own content, and the next power-on the startup one's again. What waits is done
        first, and only then."""
        a, b = self.build('alpha', saved=True), self.build('gamma', saved=True)
        startup = self.default()
        self.sim.settle()
        for waiting in (False, True):
            if waiting:
                self.firmware_row(b)
                self.press(M2)
                self.changes(self.version_of(b, 'Changes: 1: %s=delete'))
                self.press(M1)
            self.firmware_row(a)
            boots = len(self.lines('menu: boots '))
            self.press(M4)
            self.os_runs()
            self.assertEqual(content(self.root), self.expected(a))
            self.assertEqual(self.lines('menu: boots ')[boots:], ['once alpha'])
            self.assertRegex(
                self.lines('] menu: starting screen: ')[-1], r'^Alpha \w+ \| OP-XY 1\.2\.1'
            )  # (the startup's name)
            self.assertEqual((self.root / LIB / b).exists(), not waiting)
            self.assertEqual(len(self.lines('menu: boot once: the changes first')), waiting)
            if (
                waiting
            ):  # the menu before the next plain power-on: nothing to review, and m4 starts the startup firmware
                self.menu_again()
                self.changes('No changes:')
                self.assertEqual(self.default(), startup)
                self.press(M4)
            else:
                self.sim.control('power plain')
            self.os_runs()
            self.assertEqual(content(self.root), self.expected(None))
            self.assertEqual(self.lines('menu: boots ')[-1], 'the default ' + startup)
            self.menu_again()

    def test_a_boot_once_stopped_in_its_changes_starts_nothing(self):
        a, b = self.build('alpha', saved=True), self.build('gamma', saved=True)
        self.sim.settle()
        self.firmware_row(b)
        self.press(M3)  # its content is what the plan installs first
        self.until(lambda: self.config_base() == b, 'the pick written')
        self.changes(self.version_of(b, 'Changes: 1: firmware=%s'))
        self.press(M1)
        self.firmware_row(a)
        self.press(M4)
        # Its first change begun: STOP any earlier leaves the content as it was.
        self.until(lambda: self.lines(' plan_now=1 '), 'the first change', 1)
        self.press(M1)
        self.until(lambda: self.lines('menu: plan ended, the menu stays') or self.lines('menu: save failed'), 'the end')
        self.sim.settle()
        self.assertEqual(self.lines('menu: boots '), [])
        self.assertEqual(content(self.root), self.expected(b))
        self.assertEqual(self.default(), b)
        # nor does a later plan that ends in the menu, a computer's here
        ended = len(self.lines('menu: plan ended, the menu stays'))
        with package_store.Session(self.dev) as session:  # `xyf dev --save`: a session, then its plan (mode 3)
            pass
        self.assertEqual(
            self.taken(lambda: MS.converge(self.dev, dev_persist.SAVE, b, token=session.token)[0]), ids.S_OK
        )
        self.until(lambda: len(self.lines('menu: plan ended, the menu stays')) > ended, 'its end')
        self.sim.settle()
        self.assertEqual(self.lines('menu: boots '), [])
        # the startup firmware marked for deletion: another one still boots, once
        self.firmware_row(b)
        self.press(M2)
        self.changes(self.version_of(b, 'Changes: 1: %s=delete'))
        self.press(KNOB1_BACK, M4)
        self.os_runs()
        self.assertEqual(self.lines('menu: boots '), ['once alpha'])
        self.assertFalse((self.root / LIB / b).exists())
        self.assertEqual(content(self.root), self.expected(a))

    def owner(self, *keys):
        """The owner's own keys, 170 ms apart, with the clock held."""
        for key in keys:
            for pressed in (1, 0):
                self.assertTrue(self.sim.control('realkey %d %d' % (key, pressed)).get('ok'))
            self.sim.advance(170)

    def test_a_stop_at_the_very_end_of_the_changes_starts_nothing(self):
        a, b = self.build('alpha', saved=True), self.build('gamma', saved=True)
        self.sim.settle()
        self.firmware_row(b)
        self.press(M2)
        self.changes(self.version_of(b, 'Changes: 1: %s=delete'))
        self.press(M1)
        self.firmware_row(a)
        self.sim.set('hold_clock', 1)
        for pressed in (1, 0):
            self.assertTrue(self.sim.control('realkey %d %d' % (M4, pressed)).get('ok'))
        self.sim.set('a_slow_ms', 20)  # its last steps take longer than this test's looks
        mark = self.root / MARK  # the plan's last file
        before = mark.read_bytes() if mark.exists() else None
        done = lambda: mark.exists() and mark.read_bytes() != before and b'"plan"' not in mark.read_bytes()
        for _ in range(3000):
            if done():
                break
            self.sim.advance(5)
        self.assertTrue(done())
        self.assertEqual(self.lines('menu: plan ended'), [])  # the plan is done, its end not taken
        self.owner(M1)
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.sim.settle()
        self.assertIn('acts', self.lines('progress: key %d pressed: ' % M1))
        self.assertEqual(self.lines('menu: plan ended, the menu stays: '), ['Stopped after the changes.'])
        self.assertEqual(self.lines('menu: boots '), [])
        self.assertFalse((self.root / LIB / b).exists())

    def test_m4_again_keeps_the_boot_that_waits(self):
        """A boot once that waits for a save, m4 again on Home: still that firmware. The same for the startup one."""
        a, b = self.build('alpha', saved=True), self.build('gamma', saved=True)
        startup = self.default()
        self.sim.settle()
        for row, boots in ((a, 'once alpha'), (startup, 'the default ' + startup)):
            rows = [i['id'] for i in self.catalog()['items']]
            self.firmware_row(b)
            waits = len(self.lines('menu: boot waits for a save'))
            self.sim.set('hold_clock', 1)
            self.sim.set('a_slow_ms', 400)
            self.owner(M2)
            self.sim.until(lambda: self.sim.status()['rw_open'], "the mark's save began", most=20)
            self.assertTrue(self.sim.control('knob 1 %d' % (2 * (rows.index(row) - rows.index(b)))).get('ok'))
            self.sim.advance(60)
            self.owner(M4)
            self.until(lambda: len(self.lines('menu: boot waits for a save')) > waits, 'the boot waits')
            self.owner(M4, M4)
            self.sim.set('a_slow_ms', 0)
            self.sim.set('hold_clock', 0)
            self.os_runs()
            self.assertEqual(self.lines('menu: boots ')[-1], boots)
            if row == a:
                self.menu_again()
                b = self.build('gamma', saved=True)
                self.sim.settle()

    def test_after_a_boot_once_that_cannot_boot_the_next_start_names_its_own_firmware(self):
        a = self.build('alpha', saved=True)
        self.sim.settle()
        image = self.entry(a) / 'os.ldr'
        data = bytearray(image.read_bytes())
        data[len(data) // 2] ^= 0xFF
        image.chmod(0o644)
        image.write_bytes(data)
        self.firmware_row(a)
        homes = len(self.lines('frame: home firmware '))
        self.press(M4)
        self.until(lambda: self.lines('menu: boots ') == ['once alpha'], 'the boot once')
        self.until(lambda: len(self.lines('frame: home firmware ')) > homes, 'the menu again', 100)
        self.reconnect()
        self.sim.settle()
        self.press(M4)
        self.os_runs()
        self.assertRegex(self.lines('] menu: starting screen: ')[-1], r'^OP-XY 1\.2\.1[^|]* \| $')

    def picked(self):
        """Build alpha as the startup firmware in config.json, nothing else changed; the disk to start each case from."""
        a = self.build('alpha')
        self.assertEqual(self.dev.set_startup(a), 0)
        self.until(lambda: self.config_base() == a, 'the pick written')
        self.sim.settle()
        seed = self.work / ('picked-' + self.id().rsplit('.', 1)[1])
        shutil.copytree(self.root, seed, symlinks=True)
        return a, seed

    def config_base(self):
        path = self.root / 'xy-forever/config.json'
        return native_json.config_read(path.read_bytes())['desired']['base'] if path.exists() else None

    def slot_default(self):
        """The default the state slots on the disk say (the newest one that reads whole)."""
        read = [native_json.parse_state_slot(p.read_bytes()) for p in self.root.glob('xy-forever/state-*.json')]
        return max((slot['seq'], slot['default']) for slot in read if slot)[1]

    def plan(self):
        """menu.converge mode 1, as PLAY on the menu's first row (an early cut may take its answer)."""
        with contextlib.suppress(OSError):
            self.until(lambda: MS.converge(self.dev, 1)[0] == 0, 'the plan started')

    def plan_done(self, entry):
        mark = self.root / 'xy-forever/converged.json'
        return mark.exists() and mark.read_bytes() != self.mark_before and self.slot_default() == entry

    @pytest.mark.gate  # a boot plan with both a content switch and a default change
    def test_a_startup_change_opens_four_write_windows(self):
        """Kept: each window costs time (its open, its close, A's scan). The whole plan opens four: the content and
        config.json, A's own for the default, the journal's removal to the plan's fingerprint, the menu log's last
        lines."""
        a, _ = self.picked()
        before = self.sim.status()['rw_mounts']
        self.sim.set('hold_clock', 1)
        self.plan()
        self.os_runs()
        status = self.sim.status()
        self.assertEqual((status['rw_mounts'] - before, status['rw_open']), (4, 0))
        self.assertEqual(content(self.root), self.expected(a))
        self.assertFalse((self.root / 'xy-forever/job.json').exists())

    @pytest.mark.gate  # a boot plan with both a content switch and a default change
    def test_a_startup_change_stopped_or_failed_closes_its_window(self):
        """Kept: the plan's shared write window never outlives the plan. STOP (the change goes on to its end, the menu
        stays) and a failed write both leave it closed, and the next plan ends the change."""
        a, _ = self.picked()
        self.mark_before = None
        report = lambda: self.held(lambda: MS.converge(self.dev, 0)[1])
        for fault in ('fail', 'stop'):
            with self.subTest(fault=fault):
                self.sim.set('fail_write', 3 if fault == 'fail' else 0)
                self.sim.set('hold_clock', 1)
                self.plan()
                if fault == 'stop':
                    self.until(lambda: self.state() in ('switching', 'installed'), 'the switch', 1)
                    self.held(lambda: self.press(host.KEYS['stop']))
                self.until(lambda: (report() or {'state': 1})['state'] != 1, 'the plan ended')
                self.assertEqual(report()['state'], 2 if fault == 'fail' else 0)
                self.sim.advance(1000)  # the close takes part of it; A alone would close an idle window after 10 s
                self.assertEqual(self.sim.status()['rw_open'], 0)
                self.assertEqual(self.plan_done(a), fault == 'stop')
                self.sim.set('fail_write', 0)
                self.sim.set('hold_clock', 0)
        self.assertEqual(content(self.root), self.expected(a))

    @pytest.mark.sweep  # a serial chain of simulator restarts
    def test_a_power_cut_anywhere_in_a_whole_plan(self):
        """One plan with every kind of step: a pack on, alpha's content installed, the settings, the default, the
        workspace, gamma (which ran) deleted, the fingerprint, on to the menu log's last line. On the disk each storage
        operation leaves: the default's image is there; gamma is touched only once alpha is the default, that only once
        config.json has it and its content is installed (a switch begun has its journal); the fingerprint only after it.
        From each such disk, and from one whose new state slot is cut short, the next plan ends it all. (A pack's
        take-over has its own such test: test_sim_pack_take_over.py.)"""
        a, ran = self.whole_plan()
        after = self.expected(a)
        after[0]['dlc/mine/manifest.json'] = PACK
        after[1].add('dlc/mine')
        before = (self.root / MARK).read_bytes()
        whole = self.under(sim_disks.read(self.root), LIB + '/' + ran)
        disks, moved = {}, []
        for at, disk in enumerate(self.held_disks()):
            text = lambda name, disk=disk: disk.get(name, (0, 0, None))[2]
            default, state = self.newest_slot(disk)[1], (native_json.content_state_head(text(RECORD) or b'') or {})
            ended = text(MARK) not in (None, PLAN_RUNNING.encode(), before)
            self.assertIn('%s/%s/os.ldr' % (LIB, default), disk, at)
            if default == ran:
                self.assertEqual((self.under(disk, LIB + '/' + ran), ended), (whole, False), at)
                if state.get('state') == 'switching':
                    self.assertTrue(any(name.startswith('xy-forever/job.json') for name in disk), at)
            else:
                config = native_json.config_read(text(CONFIG))['desired']['base']
                self.assertEqual((default, config, state.get('state')), (a, a, 'installed'), at)
                moved.append(disk)
            self.assertIn(CONFIG, disk, at)  # never without its record
            disks[self.found(disk)] = disk
        self.assertGreater(at, 90)  # every step was in it
        slot = self.newest_slot(moved[0])[2]
        mode, inode, body = moved[0][slot]
        short = {**moved[0], slot: (mode, inode, body[: len(body) // 2])}
        self.assertEqual(self.newest_slot(short)[1], ran)
        mark = self.root / MARK  # the plan's last write but the menu log's
        ended = lambda: mark.exists() and mark.read_bytes() not in (PLAN_RUNNING.encode(), before)
        for at, disk in enumerate((*disks.values(), short)):
            self.sim.stop()
            sim_disks.restore(self.root, disk)
            self.sim.start()
            self.reconnect()
            if not ended():
                self.plan()
                self.until(ended, 'the plan ended')
            self.assertEqual(content(self.root), after, at)
            self.assertFalse((self.root / LIB / ran).exists(), at)
            self.assertEqual(self.slot_default(), a, at)
            wishes = self.wishes()
            self.assertEqual((wishes['base'], wishes['packs'], wishes.get('deleted', [])), (a, ['mine'], []), at)

    def held_disks(self):
        """The plan run once, on to the OS: the disk as each storage operation leaves it."""
        self.sim.set('hold_after', 1)
        self.plan()
        while True:
            held = lambda: self.sim.status()['hold_after'] < 0
            runs = lambda: set(map(self.sim.status().get, 'ab')) == {'os'}
            self.sim.until(lambda: held() or runs(), 'a storage operation or the OS', 60000)
            if not held():
                return self.sim.set('hold_after', 0)
            yield sim_disks.read(self.root)
            self.sim.set('hold_after', 1)

    def under(self, disk, folder):
        return {name: (mode, body) for name, (mode, _, body) in disk.items() if name.startswith(folder + '/')}

    def newest_slot(self, disk):
        """The newest state slot that reads whole: (sequence, default, name)."""
        slots = [(native_json.parse_state_slot(f[2]), n) for n, f in disk.items() if n.startswith('xy-forever/state-')]
        return max((slot['seq'], slot['default'], name) for slot, name in slots if slot)

    def found(self, disk):
        """What the next start goes by on a disk: every name, its mode, bytes and links, but the logs and unfinished
        files (NAME.part, tmp/put-*: never read, only removed or written anew)."""
        first, facts = {}, []
        for name, (mode, inode, body) in sorted(disk.items()):
            if '/log/' not in name and not name.endswith('.part') and '/tmp/put-' not in name:
                facts.append((name, mode, body, first.setdefault(inode, name)))
        return tuple(facts)

    def whole_plan(self):
        """The plan's changes saved: gamma ran and is marked for deletion, alpha is picked, a pack is turned on."""
        a, ran = self.build('alpha'), self.build('gamma')
        self.switched(ran)
        pack = self.root / 'content/dlc/mine'
        pack.mkdir(parents=True)
        (pack / 'manifest.json').write_bytes(PACK)
        edit = lambda action, name: self.until(lambda: packs.edit(self.dev, action, name, timeout=0)[0] == 0, action)
        for change in ('disable', 'enable'):  # turned off, the pack is taken over
            self.menu_again()
            edit(change, 'mine')
            if change == 'disable':
                self.until(lambda: self.config_base() is not None, 'the change written')
                self.plan()
                self.os_runs()
        edit('delete', ran)
        self.until(lambda: self.dev.set_startup(a) == 0, 'the pick')
        self.until(lambda: self.config_base() == a and self.wishes()['deleted'] == [ran], 'the changes written')
        self.sim.settle()
        return a, ran

    def wishes(self):
        return native_json.config_read((self.root / 'xy-forever/config.json').read_bytes())['desired']

    # -- faults at every rename of a switch (official -> A) ------------------------------------------------
    def renames(self, entry):
        """Renames from official with a sealed cache and no saved content state."""
        assets = sum(p != 'op1_factory.json' for p in content(self.root / LIB / entry)[0])
        return assets + 6

    def fresh_official(self):
        """Back to the official state with nothing saved (each case starts the same)."""
        code, f = self.switch('opxy-121')
        self.assertIn(code, (0, ids.S_STARTED))
        self.assertEqual(content(self.root), self.official)
        shutil.rmtree(self.root / SAVED, ignore_errors=True)
        (self.root / RECORD).unlink(missing_ok=True)

    def fault_case(self, entry, n, kind):
        """A switch to entry with the fault kind (1 fail, 2 power cut, 3 A silent) after the nth rename."""
        self.sim.set('rename_fault_kind', kind)
        self.sim.set('rename_fault', n)
        before_default = self.default()
        if kind == 1:
            code, f = self.switch(entry)
            self.assertEqual((code, MS.PHASES[f['phase']]), (ids.S_STARTED, 'failed'), f)
            self.assertEqual(MS.ERRORS[f['error']], 'write' if f['detail'] == 'journal write' else 'rename', f)
        elif kind == 2:
            cuts = self.sim.status()['cuts']
            self.assertEqual(self.dev.set_startup(entry, prepare=True), ids.S_STARTED)
            self.until(lambda: self.sim.status()['cuts'] == cuts + 1, 'the power cut')
            self.reconnect()
        else:
            self.assertEqual(self.dev.set_startup(entry, prepare=True), ids.S_STARTED)
            self.until(lambda: self.sim.status()['a_silent'] == 1, 'A silent at the rename')
            reply = {}
            thread = threading.Thread(target=lambda: reply.setdefault('r', MS.job_status(self.dev, 0)), daemon=True)
            thread.start()
            for _ in range(12):  # the request's bound, then the close's
                self.sim.advance(6000)
                thread.join(0.1)
                if 'r' in reply:
                    break
            thread.join(10.0)
            code, f = reply['r']
            while code == 0 and f['phase'] < MS.DONE:
                self.sim.advance(50)  # before the request: with A silent, only this moves the clock for B
                code, f = MS.job_status(self.dev, 0)
            self.assertEqual((code, MS.PHASES[f['phase']], MS.ERRORS[f['error']]), (0, 'failed', 'link'), f)
            self.assertEqual(self.dev.call(P.STATUS, timeout=5.0)[0], 0)  # B answers
            self.sim.set('a_silent', 0)
            self.sim.control('power play')  # a power cycle holding PLAY
            self.reconnect()
        if kind in (2, 3):
            # The menu replays durable intent itself. Wait for its window close before inspecting files.
            self.replayed()
            self.assertEqual(MS.served(self.dev, out=lambda _: None), 0)
        self.until(lambda: self.sim.status()['rw_open'] == 0, 'the window closed')  # (the menu's log opens it too)
        state = self.state()
        self.assertIn(state, (None, 'switching', 'installed'), self.record())
        if state == 'switching':  # nothing boots from a plain power-on
            self.assertFalse(any(u for u, _ in self.usable().values()), self.usable())
        if kind == 1 or state != 'installed':
            self.assertEqual(self.default(), before_default)  # the default only after a success
        self.sim.set('rename_fault', 0)
        self.switched(entry, installed=state == 'installed')  # a repeat repairs

    def faults(self, kind):
        a = self.build('alpha')
        self.switched(a)  # Start each fault with the same published cache state.
        total = self.renames(a)
        self.assertGreater(total, 6)
        for n in range(1, total + 1):
            with self.subTest(rename=n):
                self.fresh_official()
                self.fault_case(a, n, kind)
        if kind == 1:  # that was every rename: one more never hits
            self.fresh_official()
            self.sim.set('rename_fault_kind', 1)
            self.sim.set('rename_fault', total + 1)
            self.switched(a)
            self.sim.set('rename_fault', 0)

    @pytest.mark.gate  # a simulator sweep
    def test_a_failed_rename_at_each_step(self):
        self.faults(1)

    @pytest.mark.gate  # a simulator sweep
    def test_a_power_cut_at_each_step(self):
        self.faults(2)

    @pytest.mark.sweep  # parked: a serial chain of simulator restarts, the run's critical path
    def test_a_silent_at_each_step(self):
        self.faults(3)


if __name__ == '__main__':
    unittest.main()
