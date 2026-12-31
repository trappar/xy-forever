"""A library entry's replacement cut after each command that changes something, then left alone long enough for the menu's
own sweep and blob collection, then read by the client: one whole copy, old or new, and nothing left over
(docs/storage/entry-swap.md). The website's client: clients/ts/test/entry-swap.spec.ts."""

import contextlib
import json
import shutil
import tempfile
import unittest
from pathlib import Path

import pytest
from sim_base import Driver, tree
from test_ldr import image
from test_sim_package_store import package

from xy_forever import package_store as S
from xy_forever import usb_proto as P
from xy_forever import xyf_entry
from xyf_dev import sim
from xyf_dev.host import xyf_host as host

ID = 'user-mine'
CHANGES = (P.ids.MAKE_DIR, P.ids.REMOVE_DIR, P.ids.DELETE_FILE, P.ids.RENAME_FILE, P.ids.WRITE_END)
SESSION_MS = 10_500  # the menu ends a cut client's session after 10 s
IDLE_MS = 14_000  # then it sweeps tmp/, and collects blobs 8 s later


class Cut(OSError):
    pass


@pytest.mark.gate  # the menu's sweep and collection between the cut and the recovery are the point
@unittest.skipIf(sim.available(), sim.available())
class EntrySwap(Driver, unittest.TestCase):
    old_content, new_content = {'display/a.svg': b'old'}, {'display/a.svg': b'new'}
    old, new = package('Mine', old_content), package('Mine', new_content)

    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix='xyf-sim-swap-'))
        self.addCleanup(shutil.rmtree, self.dir)
        self.root = sim.seed(self.dir / 'yaffs2', image([(4, 0x1000, 2, 0, b'base')]))
        self.library, self.tmp = self.root / 'xy-forever/firmware', self.root / 'xy-forever/tmp'
        boot, log = self.dir / 'boot.bin', self.dir / 'sim.log'
        self.sim = sim.Simulator(self.root, boot, binary=sim.build(), log=log).start()
        self.addCleanup(self.sim.stop)
        self.dev = self.connect()
        self.addCleanup(lambda: self.dev.t.close())

    def connect(self):
        dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(dev.hello()[0], 0)
        return dev

    def put(self, files, content, stop=None, **options):
        """One transaction as the clients do it; the number of changes. stop: the cable goes after that many."""
        call, changes, self.upload = self.dev.call, 0, None

        def counted(kind, *args, **kwargs):
            nonlocal changes
            if changes == stop:
                raise Cut()
            if kind == P.ids.RENAME_FILE and self.upload is None:
                self.upload = changes  # the changes before the first in the library
            reply = call(kind, *args, **kwargs)
            changes += kind in CHANGES
            return reply

        self.dev.call = counted
        try:
            with S.Session(self.dev) as session:
                session.retain(xyf_entry.read_files_sha256(files['content.sha256']), content)
                session.replace(S.LIBRARY + '/' + ID, files, **options)
        finally:
            self.dev.call = call
        return changes

    def seeded(self, entry=True):
        """The old package in place, by hand: no command."""
        for name in [name for name in self.library.iterdir() if name.name.startswith('user-')]:
            shutil.rmtree(name)
        shutil.rmtree(self.tmp, ignore_errors=True)
        if not entry:
            return
        (self.library / ID).mkdir()
        for name, data in self.old.items():
            (self.library / ID / name).write_bytes(data)
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(exist_ok=True)
        for sha, rel in xyf_entry.read_files_sha256(self.old['content.sha256']):
            (blobs / sha).write_bytes(self.old_content[rel])

    def test_the_next_client_comes_at_once(self):
        """The cut client's session still held: waited out, not kept alive by the asking."""
        self.seeded()
        steps = self.put(self.new, self.new_content)
        self.seeded()
        with self.assertRaises(Cut):
            self.put(self.new, self.new_content, self.upload + 2)
        self.assertLess(self.upload + 2, steps)
        self.dev.t.close()
        self.dev = self.connect()
        self.whole(self.new)

    def left_alone(self):
        self.dev.t.close()
        swapping = any('.' in path.name for path in self.library.iterdir())
        self.sim.advance(SESSION_MS + (IDLE_MS if swapping else 0))
        self.dev = self.connect()

    def whole(self, *packages):
        """One of packages is the library's only entry of the kind, with its content's blobs."""
        code, names = S.library(self.dev)
        self.assertEqual((code, [name for name in names if name.startswith('user-')]), (0, [ID]))
        self.assertEqual([p.name for p in self.library.iterdir() if p.name.startswith(ID)], [ID])
        found = tree(self.library / ID)
        self.assertIn(found, packages)
        for sha, _ in xyf_entry.read_files_sha256(found['content.sha256']):
            self.assertTrue((self.root / 'xy-forever/blobs' / sha).exists(), 'its content is gone')

    def cut_everywhere(self, entry=True, new=None, upload=True, swap=True, **options):
        new = new or self.new
        self.seeded(entry)
        steps = self.put(new, self.new_content, **options)
        self.whole(new)
        for stop in range(0 if upload else self.upload + 1, steps if swap else self.upload + 1):
            with self.subTest(stop=stop):
                self.seeded(entry)
                with self.assertRaises(Cut):
                    self.put(new, self.new_content, stop, **options)
                self.left_alone()
                if entry:
                    self.whole(self.old, new)
                elif S.library(self.dev)[1].count(ID):
                    self.whole(new)
        self.put(new, self.new_content, **options)  # the same again
        self.whole(new)
        self.assertEqual([p.name for p in self.tmp.glob('*pkg*')], [])

    def test_replace_cut_in_the_upload(self):
        self.cut_everywhere(swap=False)

    def test_replace_cut_in_the_swap(self):
        self.cut_everywhere(upload=False)

    def test_replace_keeping_unchanged_files(self):
        new = dict(self.old, **{'firmware.version': b'test-v2\n'})  # os.ldr, manifest.json and content.sha256 stay
        del new['files.sha256']
        new['files.sha256'] = S.list_text(new)
        self.cut_everywhere(new=new, keep_unchanged=True)

    def test_new_entry(self):
        self.cut_everywhere(entry=False)

    def test_a_cut_recovery(self):
        """The recovery itself cut after each of its changes, and done again."""
        for stop in range(12):
            self.seeded()
            entry = self.library / ID
            entry.rename(self.library / (ID + '.old'))
            shutil.copytree(self.library / (ID + '.old'), self.library / (ID + '.new'))
            (self.library / (ID + '.new/os.ldr')).unlink()  # as while xyf moves the kept files over
            call, changes = self.dev.call, 0

            def counted(kind, *args, **kwargs):
                nonlocal changes
                if changes == stop:
                    raise Cut()
                changes += kind in CHANGES
                return call(kind, *args, **kwargs)

            self.dev.call = counted
            with self.subTest(stop=stop):
                with contextlib.suppress(Cut):
                    S.library(self.dev)
                self.dev.call = call
                self.left_alone()
                self.whole(self.old)
            if changes < stop:
                return
        self.fail('more changes than expected')

    def test_what_earlier_clients_left(self):
        """Their old package in tmp/, whose entry only its name tells: put back when the OP-XY knows that id."""
        config = self.root / 'xy-forever/config.json'
        for known, there in ((True, False), (False, False), (True, True)):
            with self.subTest(known=known, there=there):
                self.seeded()
                old = self.tmp / 'pkg-v1-0123456789abcdef-old'
                self.tmp.mkdir()
                (shutil.copytree if there else shutil.move)(self.library / ID, old)
                if there:
                    (old / 'os.ldr').unlink()  # its removal was cut
                self.addCleanup(config.unlink, missing_ok=True)
                config.write_text(json.dumps({'base': ID if known else 'opxy-121'}))
                if known:
                    self.whole(self.old)
                else:
                    with S.Session(self.dev):
                        self.assertEqual(tree(old), self.old)  # not erased by this client
                    self.assertFalse((self.library / ID).exists())
                self.assertEqual(old.exists(), not known)

    def test_another_clients_session_is_left_alone(self):
        self.seeded()
        (self.library / ID).rename(self.library / (ID + '.old'))
        with S.Session(self.dev, sweep=False) as session:
            pause, waited = S.unless_busy.__globals__['pause'], []

            def renewed(port, seconds):  # the other client goes on
                session.command(1)
                waited.append(seconds)
                pause(port, seconds)

            S.unless_busy.__globals__['pause'] = renewed
            try:
                code, names = S.library(self.dev)
            finally:
                S.unless_busy.__globals__['pause'] = pause
            self.assertEqual((code, ID in names, ID + '.old' in names), (0, False, False))
            self.assertLessEqual(sum(waited), S.ABANDONED_S + 1)
        self.whole(self.old)
