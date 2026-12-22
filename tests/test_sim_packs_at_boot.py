"""Content packs at boot, in the simulator: turning a pack on or off or deleting it only saves the choice
(config.json: desired.packs, one list for every base, and desired.deleted); menu.converge (the boot the menu's PLAY starts) runs the boot
plan, one step at a time, and job.status says which step (plan_step of plan_steps, plan_label). A turned-on .tfw is
imported, linked and deleted from the inbox, the saved name becomes the pack's folder; turned off, it is unlinked
(its files stay); deleted, its folder and records go and the blob collector frees its space. An official firmware
.tfw in the inbox is never a pack. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device
access."""

import hashlib
import struct
import time
import unittest

import pytest
import test_sim_pack_import as I

from xy_forever import bounds, menu_log, native_json
from xy_forever import usb_proto as P
from xy_forever.usb_proto import ids
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host

CONFIG = 'xy-forever/config.json'
BASE = 'opxy-121'
PLAY, SHIFT, STOP, M1, M4, CLICK2 = (xyf_host.KEYS[k] for k in ('play', 'shift', 'stop', 'm1', 'm4', 'click2'))
KNOB1 = 10  # its push (menu key_knob1)
KNOB1_BACK, KNOB1_ON = xyf_host.KEYS['knob1-'], xyf_host.KEYS['knob1+']  # knob 1 one row (injected only)


def row(n):
    """home's row n from the top, knob 1's push (the rows: home_row)."""
    return [KNOB1_BACK] * 5 + [KNOB1_ON] * n + [KNOB1]


MANIFEST = b'{"folder":"fixture","name":"Fixture Pack","version":"1.2.3","author":"Tester"}'


def kib(n):
    return (n + 1023) // 1024


def size(k):
    """As the Content page shows a size (pack_plan.hpp size_text): KiB below 1 MiB, else MiB to one decimal."""
    return '%d.%d MiB' % (k >> 10, (k & 1023) * 10 >> 10) if k >= 1024 else '%d KiB' % k


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class PacksAtBoot(I.PackSetup):
    def seeded(self):
        if 'not_official' in self._testMethodName:  # the default base as a previous OS, not an official one
            from xy_forever.xyf_entry import firmware_document

            entry = self.root / 'xy-forever/firmware' / BASE
            image = (entry / 'os.ldr').read_bytes()
            (entry / 'manifest.json').write_bytes(firmware_document('Previous OS', '', 'unverified', image))

    @pytest.mark.gate  # a simulator sweep: four boots in a chain
    def test_turn_on_import_at_boot_turn_off_then_delete(self):
        """The whole life of a pack, every change a save that the next boot applies. Freeing
        the space among many blobs another pack keeps reads the blob folder once (a listing by index read it again for
        every blob: minutes on the device); a step's line is in the menu log's file while the step runs."""
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(parents=True, exist_ok=True)
        kept = sorted(hashlib.sha256(b'kept %d' % i).hexdigest() for i in range(300))
        for digest in kept:
            (blobs / digest).write_bytes(b'k')
        keeper = self.root / 'xy-forever/pack-records/keeper'
        keeper.mkdir(parents=True)
        (keeper / 'xyf-pack-v1.sha256').write_text(''.join('%s  s/%s\n' % (d, d) for d in kept))
        before = self.space()
        # on: saved by its .tfw name; nothing imported yet
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertFalse(self.retained.exists() or self.live.exists())
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])
        self.assertEqual(sorted(p.name for p in self.live.iterdir()), ['manifest.json', 'samples'])
        self.assertFalse((self.inbox / 'test.tfw').exists())
        record = native_json.parse((self.records / 'xyf-pack.json').read_bytes(), native_json.PACK_SCHEMA)
        unpacked = sum(len(data) for name, data in I.ROWS if '/dlc/' in name)
        self.assertEqual((record['source'], record['runs_on'], record['bytes']), ('test.tfw', 'official', unpacked))
        self.assertEqual(self.saved(), ('fixture', None))  # one identity: the folder from now on
        self.assertEqual(self.listed('fixture')[0]['state'], 'active')
        lines = self.plan_lines()
        self.assertIn('plan: step | 1/2 | Importing a content pack', lines)
        self.assertIn('plan: done | Importing a content pack | 2', lines)  # the members it extracted
        # off: unlinked at the next boot, its files kept
        self.save('disable', 'fixture', ('', None))
        self.assertEqual(self.boot(), [(1, 1, 'Turning off fixture')])
        self.assertFalse(self.live.exists())
        self.assertEqual(sorted(p.name for p in self.retained.iterdir()), ['manifest.json', 'samples'])
        # on again: links only
        self.save('enable', 'fixture', ('fixture', None))
        self.assertEqual(self.boot(), [(1, 1, 'Turning on fixture')])
        self.assertTrue(self.live.exists())
        # deleted: a mark, then at the next boot its folder and records leave; the idle menu frees its blobs (and those
        # nothing keeps) after that, however many, then the folder
        for i in range(2000):
            (blobs / hashlib.sha256(b'lost %d' % i).hexdigest()).write_bytes(b'x')
        self.save('delete', 'fixture', ('fixture', 'fixture'))  # its on kept until the plan deletes it
        for name in '1', '2-records':  # of deletes before an earlier start
            (self.root / f'xy-forever/tmp/pkg-v1-delete-{name}').mkdir(parents=True)
        filed = set()
        self.sim.set('a_slow_ms', 1)  # A works only as the test moves the clock: a slow host sees the short step too
        self.assertEqual(self.boot(filed), [(1, 2, 'Deleting fixture'), (2, 2, 'Saving settings')])
        self.sim.set('a_slow_ms', 0)
        self.assertIn((2, 2, 'Saving settings'), filed)
        self.assertFalse(self.live.exists() or self.retained.exists() or self.records.exists())
        left = lambda: list((self.root / 'xy-forever/tmp').glob('pkg-v1-delete-*'))
        self.assertIn('pkg-v1-delete-3', [p.name for p in left()])
        waiting = len(list(blobs.iterdir()))
        for k in range(10):  # not while a key was just used
            self.assertTrue(self.sim.control(f'realkey {M1} {(k + 1) % 2}').get('ok'))
            self.sim.advance(300)
        self.assertGreater(waiting, 2300)
        self.assertEqual(len(list(blobs.iterdir())), waiting)
        staged = self.root / 'xy-forever/tmp/staged'  # a computer's, which no list names yet
        staged.mkdir()
        self.dev.list_dir('/yaffs2/xy-forever/tmp')  # any storage request starts the cleanup over
        for _ in range(20):
            self.sim.advance(500)
        self.assertEqual(len(list(blobs.iterdir())), waiting)
        staged.rmdir()
        self.sim.until(lambda: not left(), 'the cleanup', 60000)
        self.assertEqual(sorted(p.name for p in blobs.iterdir()), kept)
        self.assertEqual(self.saved(), ('', None))  # the mark cleared
        self.assertEqual(self.space(), before)

    def test_a_new_copy_of_a_pack_marked_for_deletion_replaces_it(self):
        """The pack marked for deletion, then its .tfw put in the inbox again and turned on (the web app's upload): the
        next start deletes the old copy and imports the new one, in one start."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])
        self.save('delete', 'fixture', ('fixture', 'fixture'))
        (self.inbox / 'test.tfw').write_bytes(self.data)
        self.save('enable', 'test.tfw', ('fixture,test.tfw', 'fixture'))
        self.assertEqual(
            [label for _, _, label in self.boot()],
            ['Deleting fixture', 'Freeing space', 'Importing a content pack', 'Saving settings'],
        )
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.assertEqual(sorted(p.name for p in self.live.iterdir()), ['manifest.json', 'samples'])
        self.assertTrue((self.records / 'xyf-pack.json').exists())
        self.assertEqual(self.saved(), ('fixture', None))

    def test_a_tfw_put_in_the_inbox_after_the_reading_counts_once_turned_on(self):
        """A .tfw the host puts in the inbox after the menu read the packs, then turns on (config.set): the packs are
        read again, so Home's Changes count it (m4 then runs the plan; it booted the default without it)."""

        def changes(text):
            log = open(self.sim.log, errors='replace').read()
            return 'menu: changes ' + text in log

        def wait(text):
            hang_deadline = time.monotonic() + bounds.WAIT_S
            while not changes(text):
                self.assertLess(time.monotonic(), hang_deadline, text)
                self.sim.advance(50)

        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        wait('Changes: 1: test.tfw=on')  # the inbox read, test.tfw in it
        (self.inbox / 'late.tfw').write_bytes(self.data)
        self.assertEqual(self.change('enable', 'late.tfw'), ids.S_OK)
        wait('Changes: 2: ')

    def test_config_version_2_saves_the_packs_with_the_selection(self):
        """config.get and config.set version 2 (protocol 1.36): the base, the packs on (one list for every base)
        and the delete marks, saved with the selection, an empty Mods page's too (the next boot applies them, as above);
        a malformed pack line (a base's own, as in the older per-base lists), another base and version 3 change nothing."""
        code, f = packs.saved(self.dev)
        self.assertEqual(code, ids.S_OK)
        self.assertEqual((f['version'], f['base'], f['on'], f['deleted']), (2, BASE, None, []))
        on = ['test.tfw']
        (self.inbox / 'old.tfw').write_bytes(self.data)  # a mark names a pack on the device (else it goes)
        self.assertEqual(packs.save(self.dev, on, ['old.tfw']), (ids.S_OK, ''))
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while self.saved() != ('test.tfw', 'old.tfw'):
            self.assertLess(time.monotonic(), hang_deadline, self.saved())
            self.sim.advance(100)
        while packs.saved(self.dev)[1]['saving']:  # written; a device without mods has a selection to save too
            self.assertLess(time.monotonic(), hang_deadline, packs.saved(self.dev)[1]['saving'])
            self.sim.advance(100)
        log = self.log_path.read_text(errors='replace').splitlines()
        said = [line.split('usb line: ')[1].split(' at ')[0] for line in log if 'menu: usb line: ' in line]
        self.assertIn('USB: saving changes', said)  # what config.set does: not the mods (XY Forever has none)
        self.assertFalse([line for line in said if 'mods' in line or 'Open-XY' in line], said)
        code, body = self.dev.call(ids.CONFIG_GET, struct.pack('<I', 1))  # version 1 still answers
        _, f = P.decode_reply(ids.CONFIG_GET, struct.pack('<I', code) + body)
        self.assertEqual((code, f['version']), (0, 1))
        code, f = packs.saved(self.dev)
        self.assertEqual((code, f['on'], f['deleted']), (ids.S_OK, on, ['old.tfw']))

        def set2(f, text):
            body = struct.pack('<II', 2, f['flags']) + b''.join(t + b'\0' for t in (f['base'].encode(), b'', text))
            return self.dev.call(ids.CONFIG_SET, body + hashlib.sha256(body).digest())

        code, body = set2(f, b'packs:%s=a\n' % BASE.encode())
        self.assertEqual(code, ids.S_BAD_REQUEST)
        code, body = set2(dict(f, base='opxy-125'), b'')
        self.assertEqual((code, body[4:]), (ids.S_REFUSED, b'Another base is saved now: read the saved inputs again.'))
        self.assertEqual(self.dev.call(ids.CONFIG_GET, struct.pack('<I', 3))[0], ids.S_UNSUPPORTED)
        self.assertEqual(packs.saved(self.dev)[1]['on'], on)  # unchanged

    @pytest.mark.gate  # the menu driven key by key
    def test_the_content_page_reads_toggles_and_deletes(self):
        """The Content page, beside Mods: a .tfw shows its pack's name, size, version and author a moment after
        the page opens (read from its ZIP directory and manifest, nothing written), and the disk free after the next
        boot in the header; knob 2's push saves it on (the figure counts its import, less the .tfw the import
        deletes), knob 1's push opens its page. A rescan (the save's write ends in one) keeps the page, its rows and its
        result. Home's Changes row lists the pack turned on, holding m4 there undoes it; with too little disk to
        unpack it, m4 on home is refused, nothing started. m4 on Content saves the delete mark at once, the
        pack listed as marked with its on kept; m4 again, or holding m4 on its Changes row, takes the mark away (the pack
        on, as it was); marked again, the next boot's plan removes it."""
        rows = [
            (I.PREFIX + 'partial_upgrade', b''),
            (I.PREFIX + 'dlc/fixture/manifest.json', MANIFEST),
            (I.PREFIX + 'dlc/fixture/samples/hand.wav', I.SAMPLE * 40),
        ]
        data = I.signed(I.container(I.package(rows)))
        (self.inbox / 'test.tfw').write_bytes(data)
        unpacked = len(MANIFEST) + len(I.SAMPLE) * 40
        self.sim.set('statfs_block_bytes', 2048)
        self.sim.set('statfs_free_blocks', 1000000)
        self.sim.set('statfs_override', 1)
        free = 2048 * 1000000 // 1024

        def log():
            return self.sim.log.read_text(errors='replace').splitlines()

        def home_row(name):
            """Home's row name, from the rows the menu shows now (the simulator's 'menu: rows' line: firmware, content,
            mods with mods on, changes while there are some, settings), as row's keys."""
            deadline = time.monotonic() + bounds.WAIT_S
            while True:
                shown = [line.split('] menu: rows ', 1)[1] for line in log() if '] menu: rows ' in line]
                names = shown[-1].split(' | ', 1)[0].split() if shown else []
                if name in names:
                    return row(names.index(name))
                self.assertLess(time.monotonic(), deadline, (name, names))
                self.sim.advance(100)

        def key(k, pressed):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, pressed))[0], ids.S_OK)

        def press(k, shift=False):
            if shift:
                key(SHIFT, 1)
            key(k, 1)
            key(k, 0)
            if shift:
                key(SHIFT, 0)

        def page(want):
            """The page's last logged rows and line once they are want (a list of 'pack row: ...' / 'pack page: ...')."""
            deadline = time.monotonic() + bounds.WAIT_S
            while True:
                lines = [line.split('] ', 1)[1] for line in log() if '] pack ' in line]
                last = max((i for i, line in enumerate(lines) if line.startswith('pack page:')), default=-1)
                first = last
                while first > 0 and lines[first - 1].startswith(('pack row:', 'pack result:')):
                    first -= 1
                shown = lines[first : last + 1] if last >= 0 else []
                if shown == want:
                    return
                self.assertLess(time.monotonic(), deadline, (shown, want))
                self.sim.advance(100)

        # home's content value, before the page was ever opened (it once stayed blank until then)
        def home_content():
            return [line.split('] menu: home content: ', 1)[1] for line in log() if '] menu: home content: ' in line]

        def home_content_is(want):
            deadline = time.monotonic() + bounds.WAIT_S
            while home_content()[-1:] != [want]:
                self.assertLess(time.monotonic(), deadline, home_content()[-3:])
                self.sim.advance(100)

        home_content_is('0 on')
        # a file write: its end reads the library again, which starts the menu's state afresh; then the next passes
        reads = sum('] menu: the library read again' in line for line in log())
        self.assertEqual(self.dev.stage(b'x'), 0)
        path, digest = '/yaffs2/xy-forever/tmp/home.txt', hashlib.sha256(b'x').digest()
        self.assertEqual(self.dev.file_write(path, digest, 10.0)[0], 0)
        deadline = time.monotonic() + bounds.WAIT_S
        while sum('] menu: the library read again' in line for line in log()) == reads:
            self.assertLess(time.monotonic(), deadline, 'the library read')
            self.sim.advance(100)
        self.sim.advance(100)
        self.assertEqual(home_content()[-1], '0 on')
        for k in home_row('content'):
            press(k)
        page(
            [
                'pack row: Fixture Pack | 0 | %s | official firmware | 1.2.3 | Tester' % size(kib(unpacked)),
                'pack page: 1 rows, %s free, the list' % size(free),
            ]
        )
        self.assertIn('content: read | test.tfw', '\n'.join(menu_log.live(self.dev)[3]))
        reading = sum('] pack page: reading' in line for line in log())
        reads = sum('] menu: the library read again' in line for line in log())
        press(CLICK2)  # on: saved by its .tfw name, imported at the next boot
        on_after = free - kib(unpacked) + kib(len(data))
        page(
            [
                'pack row: Fixture Pack | 9 | %s | official firmware | 1.2.3 | Tester' % size(kib(unpacked)),
                'pack page: 1 rows, %s free, the list' % size(on_after),
            ]
        )
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while (
            self.saved() != ('test.tfw', None)
            or sum('] menu: the library read again' in line for line in log()) == reads
        ):
            self.assertLess(time.monotonic(), hang_deadline, self.saved())
            self.sim.advance(100)
        self.sim.advance(500)  # the packs read again after the save's write: the rows stay meanwhile
        self.assertEqual(sum('] pack page: reading' in line for line in log()), reading)
        press(KNOB1)
        page(
            [
                'pack row: Fixture Pack | 9 | %s | official firmware | 1.2.3 | Tester' % size(kib(unpacked)),
                "pack page: 1 rows, %s free, a pack's page" % size(on_after),
            ]
        )
        press(M1)

        def changes(want):
            """home's Changes row and the list, as last logged, once they are want."""
            deadline = time.monotonic() + bounds.WAIT_S
            while True:
                got = [line.split('] menu: changes ', 1)[1] for line in log() if '] menu: changes ' in line]
                if got and got[-1] == want:
                    return
                self.assertLess(time.monotonic(), deadline, (got[-1:], want))
                self.sim.advance(100)

        def saved(want):
            deadline = time.monotonic() + bounds.WAIT_S
            while self.saved() != want:
                self.assertLess(time.monotonic(), deadline, self.saved())
                self.sim.advance(100)

        # The Changes row (after Content) counts the pack turned on; m4's press on its row undoes it (no
        # hold, as on Content)
        press(M1)
        changes('Changes: 1: Fixture Pack=on')
        for k in home_row('changes'):
            press(k)
        press(M4)  # its first row undone
        changes('No changes:')
        saved(('', None))
        self.assertIn('] menu: undo change 0: Fixture Pack stays off.', '\n'.join(log()))
        # B7: too little disk to unpack it: m4 says why, nothing starts
        self.sim.set('statfs_free_blocks', 1)
        for k in [M1] + home_row('content') + [CLICK2]:  # home, Content (read again), on again
            press(k)
        saved(('test.tfw', None))
        changes('Changes: 1: Fixture Pack=on')
        started = sum('] progress: ' in line for line in log())
        for k in (M1, M4):  # m4: boot
            press(k)
        short = size(kib(unpacked) - 2)
        deadline = time.monotonic() + bounds.WAIT_S
        while 'menu: line: Too little space for the packs: %s short.' % short not in '\n'.join(log()):
            self.assertLess(time.monotonic(), deadline, 'refused')
            self.sim.advance(100)
        self.sim.settle()
        self.assertEqual(sum('] progress: ' in line for line in log()), started)  # nothing started
        self.sim.set('statfs_free_blocks', 1000000)
        for k in home_row('content'):  # read again
            press(k)
        page(
            [
                'pack row: Fixture Pack | 9 | %s | official firmware | 1.2.3 | Tester' % size(kib(unpacked)),
                'pack page: 1 rows, %s free, the list' % size(on_after),
            ]
        )
        listed = 'pack row: Fixture Pack | %%d | %s | official firmware | 1.2.3 | Tester' % size(kib(unpacked))
        marked = [  # no line saying so: the row and the free space after the next boot show it
            listed % 24,  # still listed, marked (and its change), no longer on
            'pack page: 1 rows, %s free, the list' % size(free + kib(len(data))),
        ]
        press(M4)  # marked at once, no hold
        page(marked)
        saved(('test.tfw', 'test.tfw'))  # its on kept
        press(M4)  # undone on Content: on, as it was
        page([listed % 9, 'pack page: 1 rows, %s free, the list' % size(on_after)])
        saved(('test.tfw', None))
        press(M4)
        page(marked)
        saved(('test.tfw', 'test.tfw'))
        # The delete's row; its undo keeps the pack (on, as it was before the mark)
        press(M1)
        changes('Changes: 1: Fixture Pack=delete')
        for k in home_row('changes'):
            press(k)
        press(M4)  # its first row undone: the mark goes, its on comes back
        changes('Changes: 1: Fixture Pack=on')
        saved(('test.tfw', None))
        # marked again: the next boot removes it (the plan's step), the mark and its on go with it
        for k in [M1] + home_row('content'):
            press(k)
        page([listed % 9, 'pack page: 1 rows, %s free, the list' % size(on_after)])
        press(M4)
        saved(('test.tfw', 'test.tfw'))
        self.assertEqual(self.boot(), [(1, 2, 'Removing Fixture Pack'), (2, 2, 'Saving settings')])
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.assertEqual(self.saved(), ('', None))

    def test_a_pack_on_a_base_that_is_not_official_reaches_the_os_and_stays_across_switches(self):
        """A sound pack is only data the OS reads from content/dlc/: turned on with the previous OS (or Open-XY) as the
        base, the plan imports and links it as on OS 1.2.1. A base switch never moves content/dlc/: the pack stays,
        once, on the other base and back. The packs are one choice for every base: turned off on the other base,
        it stays off back on the first (no base turns it on again)."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])

        def installed():
            self.assertTrue((self.live / 'manifest.json').exists() and (self.records / 'xyf-pack.json').exists())
            self.assertFalse(self.retained.exists())
            self.assertEqual([row['state'] for row in self.listed('fixture')], ['active'])

        def pick(base, turn, steps=((1, 1, 'Saving settings'),)):
            for k in [KNOB1_BACK] * 5 + [xyf_host.KEYS[turn]]:  # home's firmware row: knob 2 picks a base
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
            deadline = time.monotonic() + bounds.WAIT_S
            while (f := packs.saved(self.dev))[0] or f[1]['base'] != base:
                self.assertLess(time.monotonic(), deadline, f)
                self.sim.advance(100)
            self.assertEqual(self.boot(shown=False), list(steps))  # no pack step

        installed()
        pick('opxy-121-stock', 'knob2+')
        installed()
        self.save('disable', 'fixture', ('', None))  # off, on this base
        self.assertEqual(self.boot(), [(1, 1, 'Turning off fixture')])
        pick(BASE, 'knob2-')  # back: still off (with a list per base, its own list turned it on again)
        self.assertTrue(self.retained.exists())
        self.assertFalse(self.live.exists())

    def test_a_firmware_pick_is_its_own_row_and_one_press_undoes_it(self):
        """A firmware picked on home is a Changes row naming the firmware (it read "saved setup = apply" while no
        boot had written the applied record, and could not be undone); m4's press on it picks the firmware the last
        boot started again, saved, and the next boot starts that one as if nothing had changed: no plan step."""

        def log():
            return self.sim.log.read_text(errors='replace').splitlines()

        def press(*keys):
            for k in keys:
                for pressed in (1, 0):
                    self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, pressed))[0], ids.S_OK)

        def until(got, want):
            deadline = time.monotonic() + bounds.WAIT_S
            while got() != want:
                self.assertLess(time.monotonic(), deadline, (got(), want))
                self.sim.advance(100)

        def changes():
            got = [line.split('] menu: changes ', 1)[1] for line in log() if '] menu: changes ' in line]
            return got[-1] if got else None

        def saved():  # the saved base, once written and read back (None: busy)
            f = packs.saved(self.dev)[1]
            return f and (f['base'], f['record'], f['saving'])

        until(changes, 'No changes:')
        press(*[KNOB1_BACK] * 5, xyf_host.KEYS['knob2+'])  # home's firmware row: knob 2 picks the next base
        until(saved, ('opxy-121-stock', 1, 0))
        until(changes, 'Changes: 1: firmware=OP-XY 1.2.1 (stock copy) 1.2.1')
        press(*row(2), M4)  # the Changes row, its one row undone at once
        until(changes, 'No changes:')
        until(saved, (BASE, 1, 0))
        after = '\n'.join(log()).split('] menu: undo change 0: ', 1)[1]
        drawn = [line.split('] menu: changes ', 1)[1] for line in after.splitlines() if '] menu: changes ' in line]
        self.assertEqual(drawn, ['No changes:'])  # straight there: no "other changes" while the pick is saved
        self.assertEqual(self.boot(shown=False), [])  # the base the last boot started: nothing to do

    def test_a_pack_teenage_engineering_installed_counts_as_installed(self):
        """A pack folder in content/dlc without our records (teenage engineering's updater put it there) is installed
        and on: its .tfw turned on is used up at the next boot, the folder untouched, and the plan goes on."""
        theirs = self.live / 'samples/theirs.wav'
        theirs.parent.mkdir(parents=True)
        theirs.write_bytes(b'theirs')
        self.save('enable', 'test.tfw', ('fixture,test.tfw', None))  # the first save: the packs on stay on
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.assertEqual(
            [p.relative_to(self.live).as_posix() for p in self.live.rglob('*')], ['samples', 'samples/theirs.wav']
        )
        self.assertFalse(self.retained.exists() or self.records.exists())
        self.assertEqual(self.saved(), ('fixture', None))  # the name saved on is the pack's, never its file's
        for k in row(1):  # home's Content row: the pack, on and not ours
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while not (rows := [x for x in self.sim.log.read_text(errors='replace').splitlines() if '] pack row: ' in x]):
            self.assertLess(time.monotonic(), deadline, 'the Content page')
            self.sim.advance(100)
        self.assertEqual(rows[-1].split('] pack row: ', 1)[1].split(' | ')[:2], ['fixture', '1'])

    def test_the_developers_three_packs_copied_into_the_inbox_show_once_each(self):
        """A hands-on pass in small: one pack imported and on (fixture), one folder in content/dlc
        without our records (theirs), then three .tfw copied into the inbox (both packs again, and a new one) and the
        Content page opened. One pack is one row, by its folder: the two .tfw of packs already here have none and go
        from the inbox without a plan step; nothing is imported twice. After turning the pack off and two boots, the
        second boot plans nothing, each pack is still one row, and no .tfw is read again (inbox-packs.json). The
        new one turned on, its import step has its pack's name."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])  # fixture: on
        theirs = self.root / 'content/dlc/theirs'
        (theirs / 'samples').mkdir(parents=True)
        (theirs / 'manifest.json').write_bytes(b'{"folder":"theirs","name":"Theirs"}')
        (theirs / 'samples/hand.wav').write_bytes(I.SAMPLE)

        def tfw(folder, name):
            rows = [
                (I.PREFIX + 'partial_upgrade', b''),
                (I.PREFIX + 'dlc/%s/manifest.json' % folder, b'{"folder":"%s","name":"%s"}' % (folder.encode(), name)),
                (I.PREFIX + 'dlc/%s/samples/hand.wav' % folder, I.SAMPLE),
            ]
            return I.signed(I.container(I.package(rows)))

        (self.inbox / 'test.tfw').write_bytes(self.data)  # the imported pack's .tfw again
        (self.inbox / 'theirs.tfw').write_bytes(tfw('theirs', b'Theirs'))  # the unrecorded pack's
        (self.inbox / 'new.tfw').write_bytes(tfw('newpack', b'New'))

        def rows_are(want):
            """The Content page opened, until its rows (as it last logged them, sorted) are want."""
            for k in row(1):  # home's Content row
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
            deadline = time.monotonic() + bounds.WAIT_S
            while True:
                lines = [x.split('] ', 1)[1] for x in self.sim.log.read_text(errors='replace').splitlines()]
                pages = [i for i, x in enumerate(lines) if x.startswith('pack page: ')]
                shown = []
                if pages:
                    first = pages[-1]
                    while first > 0 and lines[first - 1].startswith('pack row: '):
                        first -= 1
                    shown = sorted(x.split(' | ')[0][len('pack row: ') :] for x in lines[first : pages[-1]])
                if shown == want:
                    return
                self.assertLess(time.monotonic(), deadline, shown)
                self.sim.advance(100)

        def inbox_is(want):
            deadline = time.monotonic() + bounds.WAIT_S
            while sorted(p.name for p in self.inbox.iterdir()) != want:
                self.assertLess(time.monotonic(), deadline, sorted(p.name for p in self.inbox.iterdir()))
                self.sim.advance(100)

        names = ['New', 'Theirs', 'fixture']  # (the fixture's manifest has no name)
        rows_are(names)
        inbox_is(['new.tfw'])  # the two duplicates removed, quietly
        self.assertEqual(self.change('disable', 'fixture'), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while self.saved()[0] not in ('', None):
            self.assertLess(time.monotonic(), deadline, self.saved())
            self.sim.advance(100)
        self.assertEqual(self.boot(shown=False), [(1, 1, 'Turning off fixture')])  # no step for a duplicate
        self.assertEqual(self.boot(shown=False), [])  # the next boot: nothing left to do
        rows_are(names)
        inbox_is(['new.tfw'])
        self.assertNotIn('content: read', '\n'.join(menu_log.live(self.dev)[3]))  # its facts kept: never peeked again
        listed = {d: sorted(p.name for p in (self.root / d).iterdir()) for d in ('xy-forever/packs', 'content/dlc')}
        self.assertEqual(listed, {'xy-forever/packs': ['fixture'], 'content/dlc': ['theirs']})  # nothing twice
        self.assertEqual(sorted(p.name for p in (self.root / 'xy-forever/pack-records').iterdir()), ['fixture'])
        (self.inbox / 'new.tfw').write_bytes(tfw('other', b'Other'))  # a copy over it: another pack, read anew
        for k in [xyf_host.KEYS['m1']] * 2:  # back home
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
        rows_are(['Other', 'Theirs', 'fixture'])
        # Turned on, its import step is named as the page names it (its kept facts), not by its file
        self.assertEqual(self.change('enable', 'new.tfw'), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while 'new.tfw' not in (self.saved()[0] or ''):
            self.assertLess(time.monotonic(), deadline, self.saved())
            self.sim.advance(100)
        self.assertEqual(self.boot(shown=False)[0], (1, 2, 'Importing Other'))

    def test_a_pack_sent_again_under_another_name_turns_on_and_no_name_is_left_naming_nothing(self):
        """A pack turned off, then its .tfw sent again under another name, on (the web app's upload): the menu
        removes the .tfw as a duplicate and the name saved on becomes the pack's, so the next start turns it on.
        A name that names no pack (one left by an older build) is forgotten at that start."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])
        self.assertEqual(self.change('disable', 'fixture'), ids.S_OK)
        self.assertEqual([label for _, _, label in self.boot(shown=False)], ['Turning off fixture'])
        self.save('enable', 'gone.tfw', ('gone.tfw', None))
        (self.inbox / 'copy.tfw').write_bytes(self.data)
        self.assertEqual(self.change('enable', 'copy.tfw'), ids.S_OK)
        for k in row(1):  # the Content page reads the packs: copy.tfw is fixture's
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while (self.inbox / 'copy.tfw').exists() or self.saved() != ('gone.tfw,fixture', None):
            self.assertLess(time.monotonic(), deadline, self.saved())
            self.sim.advance(100)
        for k in [xyf_host.KEYS['m1']] * 2:  # back home
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
        self.assertIn('Turning on fixture', [label for _, _, label in self.boot(shown=False)])
        self.assertEqual(self.saved(), ('fixture', None))

    def test_a_pack_saved_while_the_menu_writes_a_tfws_facts_is_written(self):
        """test.tfw turned on (config.set, the web app's save after its upload) as the menu, reading the inbox on its
        own, starts writing the .tfw's facts: that change waits on A (its read-write mount, held) past the save's
        quiet moment. The save's record write waits for it: had it started meanwhile, the facts' end would close A's
        write window under it (job FAILED: error 16, status 7), and config.json would miss the pack config.get
        reports."""

        def logged(text):
            return any(text in x for x in self.held(lambda: menu_log.live(self.dev))[3])

        def mounts():
            return self.sim.log.read_text(errors='replace').count('the read-write mount takes')

        def clock():
            return self.sim.status()['clock_ms']

        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        while not logged('content: read'):  # test.tfw peeked: its facts are written next
            self.assertLess(clock(), 10000)
            self.sim.advance(10)
        code, fields = self.held(lambda: packs.saved(self.dev))
        self.assertEqual(code, ids.S_OK)
        request = packs.save_request(fields, ['test.tfw'], [])
        seen = mounts()
        self.sim.set('rw_mount_ms', 600000)
        self.assertEqual(self.held(lambda: self.dev.call(ids.CONFIG_SET, request))[0], ids.S_OK)
        quiet = clock() + 1000  # mods_io quiet_ms
        while mounts() == seen:  # the facts' change held on A from before the quiet moment
            self.assertLess(clock(), quiet)
            self.sim.advance(10)
        self.sim.advance(quiet + 100 - clock())  # past it, A's answer still within a claim's bound
        self.sim.set('rw_mount_ms', 0)
        self.sim.until(lambda: self.saved() == ('test.tfw', None), 'test.tfw saved on', limit_ms=10000)
        self.assertFalse(logged('FAILED'))

    def test_a_pack_save_that_fails_is_written_again_then_reported_failed(self):
        """A pack turned on (config.set) while A has no room to write (space 0): its record write fails and is written
        again at the next quiet moment, so one that failed once is saved, never reported failed. A change whose writes
        keep failing stops after three, reported failed (config.get saving 2: never "saved"); the next change writes
        it. Before, a failed write was never written again and config.get reported the change saved."""

        def saving():
            code, f = self.held(lambda: packs.saved(self.dev))
            return f['saving'] if code == ids.S_OK else None  # (busy while a write runs)

        def failed():  # the config.json writes that failed
            lines = self.held(lambda: menu_log.live(self.dev))[3]
            jobs = {x.split(' | ')[1] for x in lines if 'record write | /yaffs2/xy-forever/config.json' in x}
            return sum(1 for x in lines if ' | FAILED' in x and x.split(' | ')[1] in jobs)

        def advance_until(done):
            deadline = time.monotonic() + bounds.WAIT_S
            while not done():
                self.assertLess(time.monotonic(), deadline)
                self.sim.advance(50)

        def save(on):
            code, fields = self.held(lambda: packs.saved(self.dev))
            self.assertEqual(code, ids.S_OK)
            request = packs.save_request(fields, on, [])
            self.assertEqual(self.held(lambda: self.dev.call(ids.CONFIG_SET, request))[0], ids.S_OK)

        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.sim.set('space', 0)
        save(['test.tfw'])
        advance_until(lambda: failed() == 1)
        advance_until(lambda: saving() is not None)
        self.assertEqual(saving(), 1)  # written again at the next quiet moment
        self.sim.set('space', -1)
        advance_until(lambda: self.saved() == ('test.tfw', None))
        advance_until(lambda: saving() == 0)
        self.sim.set('space', 0)
        save(['fixture'])
        advance_until(lambda: failed() == 4)  # three writes of this change
        advance_until(lambda: saving() == 2)
        self.sim.advance(5000)  # no more writes
        self.assertEqual((failed(), saving(), self.saved()), (4, 2, ('test.tfw', None)))
        self.sim.set('space', -1)
        save(['fixture'])  # the next change writes it
        advance_until(lambda: self.saved() == ('fixture', None))
        advance_until(lambda: saving() == 0)

    def test_boot_right_after_a_toggle_waits_for_its_save_then_boots(self):
        """A pack turned on on the Content page, then m4 on home while its save is still written (the config
        job, at the quiet moment after the toggle): the boot is taken, never "Busy"; the save ends, then the plan
        imports the pack and boots, with no other key. Its progress screen is the last frame before the OS."""

        def log():
            return self.sim.log.read_text(errors='replace').splitlines()

        def press(k):
            for pressed in (1, 0):
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, pressed))[0], ids.S_OK)

        for k in row(1):  # home's Content row: the page, its .tfw row read
            press(k)
        deadline = time.monotonic() + bounds.WAIT_S
        while not any('] pack row: ' in line for line in log()):
            self.assertLess(time.monotonic(), deadline, 'the Content page')
            self.sim.advance(100)
        press(CLICK2)  # on: saved at the quiet moment
        press(M1)  # home
        self.sim.set('a_slow_ms', 150)  # the save's write takes a while

        def writing():
            jobs = [x.split(' | ') for x in menu_log.live(self.dev)[3] if ' job | ' in x]
            started = [j[1] for j in jobs if j[2:4] == ['record write', '/yaffs2/xy-forever/config.json']]
            return started and not any(j[1] == started[-1] and j[2] == 'done' for j in jobs)

        deadline = time.monotonic() + bounds.WAIT_S
        while not writing():
            self.assertLess(time.monotonic(), deadline, menu_log.live(self.dev)[3][-8:])
            self.sim.advance(20)
        since = len(log())
        press(M4)  # boot
        self.sim.set('a_slow_ms', 0)
        deadline = time.monotonic() + bounds.WAIT_S
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            self.assertFalse([line for line in log() if 'Busy' in line])
            if time.monotonic() > deadline:  # (the log read only now: the boot may have ended the connection already)
                self.fail(menu_log.live(self.dev)[3][-8:])
            self.sim.advance(50)
        self.assertFalse([line for line in log() if 'Busy' in line])
        # The frames drawn from the press to the OS (sim frame log): home while the save ends, then the plan's
        # progress screen, then the starting screen (the logo), nothing between them (no home)
        self.assertEqual(
            [x.split('frame: ', 1)[1].split(' at ')[0] for x in log()[since:] if 'frame: ' in x],
            ['progress', 'starting'],
        )
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.sim.settle()  # the menu writes its log at its start
        self.assertEqual(
            self.plan_lines()[:2], ['plan: steps | 2 | opxy-121', 'plan: step | 1/2 | Importing a content pack']
        )

    def test_three_quick_pack_saves_then_boot_at_once_boot_with_all_three(self):
        """The developer's pass: every pack off, three turned on from the web app in quick succession, then m4 on
        home at once. The OP-XY takes each pack-only save at once (no package list read, no wait for the earlier
        save's write), so the boot's plan has all three; a save that comes after the boot's key is refused as such
        (booting), never left waiting until USB goes away."""
        names = ('one', 'two', 'three')
        for name in names:
            rows = [
                (I.PREFIX + 'partial_upgrade', b''),
                (I.PREFIX + 'dlc/%s/manifest.json' % name, b'{"folder":"%s"}' % name.encode()),
                (I.PREFIX + 'dlc/%s/samples/hand.wav' % name, I.SAMPLE),
            ]
            (self.inbox / ('%s.tfw' % name)).write_bytes(I.signed(I.container(I.package(rows))))
        for name in names:  # each taken at once: the device time stands still between them
            self.assertEqual(packs.edit(self.dev, 'enable', '%s.tfw' % name, timeout=0)[0], ids.S_OK, name)
        self.sim.set('hold_clock', 1)  # the plan runs only as the test advances it
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        for pressed in (1, 0):
            self.assertEqual(self.held(lambda: self.dev.call(ids.KEY, struct.pack('<II', M4, pressed)))[0], ids.S_OK)
        self.assertEqual(self.held(lambda: packs.edit(self.dev, 'disable', 'one.tfw', timeout=0))[0], ids.S_BOOTING)
        deadline = time.monotonic() + bounds.WAIT_S
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.sim.set('hold_clock', 0)
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.assertEqual(
            sorted(p.name for p in (self.root / 'content/dlc').iterdir() if p.name in names), sorted(names)
        )
        self.assertEqual(sorted((self.saved()[0] or '').split(',')), sorted(names))

    def test_menu_continue_runs_the_saved_plan_as_m4_does(self):
        """menu.continue (xyf-host continue, the npm client's continueBoot) boots through the saved plan, as m4
        on home does: a pack turned on is imported before the OS starts, never left for a later boot."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.dev.call(ids.CONTINUE, b'')[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertTrue(self.live.exists())
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.sim.settle()
        self.assertIn('plan: step | 1/2 | Importing a content pack', self.plan_lines())
        self.assertEqual(self.saved(), ('fixture', None))

    def test_a_delete_mark_goes_with_its_file_or_a_new_copy(self):
        """A delete mark stays while PLAY boots without the plan. It goes when its .tfw is gone (the next reading of
        the packs) or when a new copy comes in under its name (an MTP copy): the new copy is not the one marked."""
        import test_mtp_responder as R
        import test_sim_mtp_session as T

        def unmarked():
            deadline = time.monotonic() + bounds.WAIT_S
            while self.saved()[1]:
                self.assertLess(time.monotonic(), deadline, self.saved())
                self.sim.advance(100)

        self.save('delete', 'test.tfw', (None, 'test.tfw'))
        c = T.TunnelClient(self.dev, self.sim)
        self.assertEqual(c.tunnel(0)[0], ids.S_OK)  # the MTP session (the composite's, on the device)
        self.assertEqual(c.transaction(0x1002, 1)[0], R.OK)
        inbox = c.named(c.named()['xy-forever'])['inbox']
        code, _, _ = c.transaction(0x100C, R.STORAGE, inbox, data=R.object_info('test.tfw', len(self.data)))
        self.assertEqual((code, c.transaction(0x100D, data=self.data)[0]), (R.OK, R.OK))
        unmarked()
        self.save('delete', 'test.tfw', (None, 'test.tfw'))
        (self.inbox / 'test.tfw').unlink()
        for k in row(1):  # the Content page reads the packs
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
        unmarked()

    def space(self):
        """The blobs' bytes (the space a pack's import takes and its delete frees)."""
        blobs = self.root / 'xy-forever/blobs'
        return sum(p.stat().st_size for p in blobs.iterdir()) if blobs.exists() else 0

    # PackImport's own tests run in their file
    test_import_retains_one_tree_then_forgets_it = None
    test_corrupt_source_never_publishes = None
    test_failed_member_write_reports_its_site_and_removes_scratch = None
    test_blob_already_there_and_a_stale_link_name = None
    test_preflight_refuses_insufficient_space_before_writes = None
    test_seed_cut_leaves_no_partial_pack_and_retry_recovers = None
    test_failed_member_open_reports_bs_log = None
    test_requests_per_mib_of_members_stay_bounded = None


if __name__ == '__main__':
    unittest.main()
