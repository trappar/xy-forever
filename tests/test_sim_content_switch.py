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

import hashlib
import shutil
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

import pytest
from sim_base import CATALOG, INSERTS, LIB, OFFICIAL, UNAVAILABLE, Base, profile_for, stock
from test_xyf import assemble

from xy_forever import bounds, dev_entry, native_json, package_store
from xy_forever import device_jobs as MS
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xy_forever.common import sha256_hex
from xyf_dev.host import xyf_host as host

RECORD = 'xy-forever/content-state.json'
SAVED = 'xy-forever/content-official'
STRAY = {'dlc/pack.bin': b'a dlc pack', 'stray.txt': b'not ours'}
PLAY, PLUS, SHIFT = 51, 54, 55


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

    def reconnect(self):
        self.dev.t.close()
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)

    def build(self, name):
        """Library entry name: an Open-XY build with content of its own (BUILDS[name]), pushed as `xyf dev` pushes
        one, its content not installed."""
        stock_bytes = (self.root / LIB / self.base / 'os.ldr').read_bytes()
        image = assemble(stock_bytes, profile_for(stock_bytes), module=name.encode() * 16)
        own = BUILDS[name]
        files = dev_entry.entry_files(image, own, dev_entry.KIND_OPEN_XY, needs_os=sha256_hex(stock_bytes))
        with package_store.Session(self.dev) as session:
            session.retain([(sha256_hex(data), rel) for rel, data in own.items()], own)
            session.publish('%s/%s' % (package_store.LIBRARY, name), files)
        self.assertIn(MS.served(self.dev, out=lambda line: None), (0, ids.S_NOT_FOUND))
        return name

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

    def switch(self, entry, timeout=bounds.WAIT_S):
        """config.startup with prepare; for a started switch, its job.status until the end (and the window closed)."""
        code = self.dev.set_startup(entry, prepare=True)
        return code, (self.finished(0, timeout) if code == ids.S_STARTED else None)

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
        log = self.sim.log.read_text(errors='replace').splitlines()
        return [line.split('] menu: line: ', 1)[1] for line in log if '] menu: line: ' in line]

    def usable(self):
        return {i['id']: (i['usable'], i['content_missing']) for i in self.catalog()['items']}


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

    # -- faults at every rename of a switch (official -> A) ------------------------------------------------
    def renames(self, entry):
        """Renames from official with a sealed cache and no saved content state."""
        assets = sum(p != 'op1_factory.json' for p in content(self.root / LIB / entry)[0])
        return assets + 7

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
            self.wait_sim(lambda s: s['cuts'] == cuts + 1 and s['listening'], 'power cut and restart')
            self.reconnect()
            self.assertEqual(self.dev.hello()[0], 0)
        else:
            self.assertEqual(self.dev.set_startup(entry, prepare=True), ids.S_STARTED)
            self.wait_sim(lambda s: s['a_silent'] == 1, 'A silent at the rename')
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
                self.sim.advance(50)
                code, f = MS.job_status(self.dev, 0)
            self.assertEqual((code, MS.PHASES[f['phase']], MS.ERRORS[f['error']]), (0, 'failed', 'link'), f)
            self.assertEqual(self.dev.call(P.STATUS, timeout=5.0)[0], 0)  # B answers
            self.sim.set('a_silent', 0)
            self.sim.control('power play')  # a power cycle holding PLAY
            self.sim.wait_listening(30.0)
            self.reconnect()
            self.assertEqual(self.dev.hello()[0], 0)
        if kind in (2, 3):
            # The menu replays durable intent itself. Wait for its window close before inspecting files.
            until = time.monotonic() + 30
            while (self.root / 'xy-forever/job.json').exists() or (self.root / 'xy-forever/job.json.old').exists():
                self.assertLess(time.monotonic(), until, 'automatic replay')
                self.dev.hello()
                self.sim.advance(10)
            self.assertEqual(MS.served(self.dev, out=lambda _: None), 0)
        self.assertEqual(self.sim.status()['rw_open'], 0)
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

    def wait_sim(self, test, what, timeout=30.0):
        deadline = time.monotonic() + timeout
        while True:
            status = self.sim.status()
            if test(status):
                return status
            self.assertLess(time.monotonic(), deadline, what)
            self.sim.advance(50)

    @pytest.mark.gate  # a simulator sweep
    @pytest.mark.uses('host/sim/')
    def test_a_failed_rename_at_each_step(self):
        self.faults(1)

    @pytest.mark.gate  # a simulator sweep
    @pytest.mark.uses('host/sim/')
    def test_a_power_cut_at_each_step(self):
        self.faults(2)

    @pytest.mark.sweep  # parked: a serial chain of simulator restarts, the run's critical path
    def test_a_silent_at_each_step(self):
        self.faults(3)


if __name__ == '__main__':
    unittest.main()
