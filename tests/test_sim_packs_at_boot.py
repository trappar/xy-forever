"""Content packs at boot, in the simulator: turning a pack on or off or deleting it only saves the choice
(config.json: desired.packs, one list for every base, and desired.deleted); menu.converge (the boot the menu's PLAY starts) runs the boot
plan, one step at a time, and job.status says which step (plan_step of plan_steps, plan_label). A turned-on .tfw is
imported, linked and deleted from the inbox, the saved name becomes the pack's folder; turned off, it is unlinked
(its files stay); deleted, its folder and records go and the blob collector frees its space. An official firmware
.tfw in the inbox is never a pack. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device
access."""

import hashlib
import struct
import unittest

import pytest
import test_sim_pack_import as I
from sim_base import relabel_firmware
from test_sim_pack_import import row

from xy_forever import menu_log, native_json
from xy_forever import usb_proto as P
from xy_forever.usb_proto import ids
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host

CONFIG = 'xy-forever/config.json'
BASE = 'opxy-121'
M1, M2, M3, M4, SHIFT = (xyf_host.KEYS[k] for k in ('m1', 'm2', 'm3', 'm4', 'shift'))
MANIFEST = b'{"folder":"fixture","name":"Fixture Pack","version":"1.2.3","author":"Tester"}'


def kib(n):
    return (n + 1023) // 1024


def size(k):
    """As the menu shows a size (decimal.cpp size_text): KiB below 1 MiB, MiB (to one decimal below 100), GiB from 1024."""
    if k >= 1 << 20:
        return f'{(k >> 10) * 10 // 1024 / 10} GiB'
    return f'{k >> 10:,} MiB' if k >= 100 << 10 else f'{(k * 10 >> 10) / 10} MiB' if k >= 1024 else f'{k:,} KiB'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class PacksAtBoot(I.PackSetup):
    def seeded(self):
        if 'not_official' in self._testMethodName:  # the default base as a previous OS, not an official one
            relabel_firmware(self.root / 'xy-forever/firmware' / BASE, 'Previous OS', '', 'unverified')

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
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])
        self.assertEqual(sorted(p.name for p in self.live.iterdir()), ['manifest.json', 'samples'])
        self.assertFalse((self.inbox / 'test.tfw').exists())
        record = native_json.parse((self.records / 'xyf-pack.json').read_bytes(), native_json.PACK_SCHEMA)
        unpacked = sum(len(data) for name, data in I.ROWS if '/dlc/' in name)
        self.assertEqual((record['source'], record['runs_on'], record['bytes']), ('test.tfw', 'official', unpacked))
        self.assertEqual(self.saved(), ('fixture', None))  # one identity: the folder from now on
        self.assertEqual(self.listed('fixture')[0]['state'], 'active')
        lines = self.plan_lines()
        self.assertIn('plan: step | 1/2 | Importing a sound pack', lines)
        self.assertIn('plan: done | Importing a sound pack | 2', lines)  # the members it extracted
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

    @pytest.mark.gate
    def test_keys_at_a_question_over_a_running_plan_never_reach_the_plan(self):
        """A computer's request asks while a pack is imported: m1 (STOP on the progress screen) made too early answers
        nothing, and one more m1 with the answer stops nothing; the progress screen is back at once."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.sim.stop()
        head = b'{"schema":"xy-forever.settings","schema_version":1'
        (self.root / 'xy-forever/settings.json').write_bytes(head + b',"confirm":true}\n')
        self.sim.ask = True
        self.sim.start()
        self.dev = self.connect()
        self.sim.settle()
        self.sim.set('a_slow_ms', 20)
        count = lambda line: len(self.lines(line))

        def press(*keys):  # all in one key poll: the clock stands still while they come
            self.sim.set('hold_clock', 1)
            self.sim.advance(1)
            for key in keys:
                for down in (1, 0):
                    self.assertTrue(self.sim.control(f'realkey {key} {down}').get('ok'))
            self.sim.set('hold_clock', 0)

        for key, down in ((SHIFT, 1), (M4, 1), (M4, 0), (SHIFT, 0)):  # apply, no boot
            self.assertTrue(self.sim.control(f'realkey {key} {down}').get('ok'))
        self.until(lambda: count('frame: progress'), 'the progress screen', 5)
        self.sim.set('hold_clock', 1)  # from the question to the m1: a slow host's comes too early as well
        self.assertEqual(self.held(lambda: self.dev.once(ids.JOB_STATUS, struct.pack('<I', 0))[0]), ids.S_WAITING)
        self.assertEqual(count('frame: ask'), 1)
        press(M1)
        self.until(lambda: count('trust: key 6 pressed'), 'the early m1', 5)
        self.until(lambda: count('trust: its keys count'), 'the question read', 5)
        self.assertEqual(count('trust: answer'), 0)
        press(M1, M1)
        self.until(lambda: count('trust: answer refused'), 'the answer', 5)
        # Drawn in the same pass, after the answer's line: the log may be read between the two.
        self.sim.until(lambda: count('frame: progress') > 1, 'the progress screen back', limit_ms=50)
        self.assertEqual((count('frame: progress'), count('progress: key 6')), (2, 0))
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.live.exists(), 'the import', 100)

    def test_a_new_copy_of_a_pack_marked_for_deletion_replaces_it(self):
        """The pack marked for deletion, then its .tfw put in the inbox again and turned on (the web app's upload): the
        next start deletes the old copy and imports the new one, in one start."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])
        self.save('delete', 'fixture', ('fixture', 'fixture'))
        (self.inbox / 'test.tfw').write_bytes(self.data)
        self.save('enable', 'test.tfw', ('fixture,test.tfw', 'fixture'))
        self.assertEqual(
            [label for _, _, label in self.boot()],
            ['Deleting fixture', 'Freeing space', 'Importing a sound pack', 'Saving settings'],
        )
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.assertEqual(sorted(p.name for p in self.live.iterdir()), ['manifest.json', 'samples'])
        self.assertTrue((self.records / 'xyf-pack.json').exists())
        self.assertEqual(self.saved(), ('fixture', None))

    def test_a_tfw_put_in_the_inbox_after_the_reading_counts_once_turned_on(self):
        """A .tfw the host puts in the inbox after the menu read the packs, then turns on (config.set): the packs are
        read again, so Home's Changes count it (m4 then runs the plan; it booted the default without it)."""

        wait = lambda text: self.until(lambda: self.lines('menu: changes ' + text), text, 50)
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
        self.until(lambda: self.saved() == ('test.tfw', 'old.tfw'), 'the change written', 100)
        # written; a device without mods has a selection to save too
        self.until(lambda: not packs.saved(self.dev)[1]['saving'], 'nothing left to save', 100)
        said = [line.split(' at ')[0] for line in self.lines('menu: usb line: ')]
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

    def test_a_pack_deleted_without_a_restart_leaves_the_content_page(self):
        """A pack marked for deletion on Content, then SHIFT + m4 on home: the menu stays, and home's count and the
        Sound packs page, opened again, no longer have it."""
        changes = lambda want: self.until(lambda: self.lines('] menu: changes ')[-1:] == [want], want, 100)
        home_packs = lambda want: self.until(lambda: self.lines('] menu: home packs: ')[-1:] == [want], want, 100)
        page = lambda: [line for line in self.lines('] pack ') if line.startswith(('row:', 'page:'))]

        def apply():
            ended = len(self.lines('menu: plan ended, the menu stays'))
            for name, pressed in ('shift', 1), ('m4', 1), ('m4', 0), ('shift', 0):
                self.key(xyf_host.KEYS[name], pressed)
            # not just "No changes:", which can come while the progress screen still takes the keys
            self.until(lambda: len(self.lines('menu: plan ended, the menu stays')) > ended, 'the plan')
            changes('No changes:')
            self.sim.settle()

        self.save('enable', 'test.tfw', ('test.tfw', None))
        changes('Changes: 1: test.tfw=on')
        apply()
        self.assertTrue(self.live.exists())
        home_packs('1 on')
        self.press(*self.home_row('sound packs'))
        self.until(lambda: page() and page()[-1].startswith('page: 1 rows'), 'the pack listed', 100)
        self.press(M2, M1)
        changes('Changes: 1: fixture=delete')
        apply()
        self.assertFalse(self.live.exists() or self.records.exists())
        home_packs('0 on')
        seen = len(page())
        self.press(*self.home_row('sound packs'))
        self.until(lambda: len(page()) > seen and page()[-1].startswith('page: 0 rows'), 'no pack listed', 100)
        self.assertFalse([line for line in page()[seen:] if line.startswith('row:')])

    @pytest.mark.gate  # the menu driven key by key
    def test_the_content_page_reads_toggles_and_deletes(self):
        """The Sound packs page, beside Mods: a .tfw shows its pack's name and size a moment after the page opens (read
        from its ZIP directory and manifest, nothing written), and the disk free after the next boot in the header; m3
        saves it on (the figure counts its import, less the .tfw the import deletes). A rescan (the save's write ends in
        one) keeps the page, its rows and its result. Review lists the pack turned on, m2 there undoes it; with too little
        disk to unpack it, m4 is refused, nothing started. m2 on the page saves the delete mark at once, the pack listed
        as marked with its on kept; m2 again, or on its row in Review, takes the mark away (the pack on, as it was); marked
        again, the next boot's plan removes it."""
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

        log, press, count = self.log, self.press, lambda text: len(self.lines(text))

        def page(want):
            """The page's last logged rows and line once they are want (a list of 'pack row: ...' / 'pack page: ...')."""

            def shown():
                lines = [line.split('] ', 1)[1] for line in log() if '] pack ' in line]
                last = max((i for i, line in enumerate(lines) if line.startswith('pack page:')), default=-1)
                first = last
                while first > 0 and lines[first - 1].startswith(('pack row:', 'pack result:')):
                    first -= 1
                return lines[first : last + 1] if last >= 0 else []

            self.until(lambda: shown() == want, want, 100)

        # home's content value, before the page was ever opened (it once stayed blank until then)
        changes = lambda want: self.until(lambda: self.lines('] menu: changes ')[-1:] == [want], want, 100)
        saved = lambda want: self.until(lambda: self.saved() == want, want, 100)
        home_packs = lambda: self.lines('] menu: home packs: ')[-1:]
        self.until(lambda: home_packs() == ['0 on'], '0 on', 100)
        # a file write: its end reads the library again, which starts the menu's state afresh; then the next passes
        reads = count('] menu: the library read again')
        self.assertEqual(self.dev.stage(b'x'), 0)
        path, digest = '/yaffs2/xy-forever/tmp/home.txt', hashlib.sha256(b'x').digest()
        self.assertEqual(self.dev.file_write(path, digest, 10.0)[0], 0)
        self.until(lambda: count('] menu: the library read again') > reads, 'the library read', 100)
        self.sim.advance(100)
        self.assertEqual(home_packs(), ['0 on'])
        press(*self.home_row('sound packs'))
        page(
            [
                'pack row: Fixture Pack | 0 | %u KiB | selected' % kib(unpacked),
                'pack page: 1 rows, %s free' % size(free),
            ]
        )
        self.assertIn('content: read | test.tfw', '\n'.join(menu_log.live(self.dev)[3]))
        reading = count('] pack page: reading')
        reads = count('] menu: the library read again')
        press(M3)  # on: saved by its .tfw name, imported at the next boot
        on_after = free - kib(unpacked) + kib(len(data))
        page(
            [
                'pack row: Fixture Pack | 9 | %u KiB | selected' % kib(unpacked),
                'pack page: 1 rows, %s free' % size(on_after),
            ]
        )
        saved(('test.tfw', None))
        self.until(lambda: count('] menu: the library read again') > reads, 'the library read', 100)
        self.sim.advance(500)  # the packs read again after the save's write: the rows stay meanwhile
        self.assertEqual(count('] pack page: reading'), reading)

        # Review counts the pack turned on; m2 on its row undoes it
        press(M1)
        changes('Changes: 1: Fixture Pack=on')
        press(M1, M2)  # Review, its first row undone
        changes('No changes:')
        saved(('', None))
        self.assertIn('] menu: undo change 0: Fixture Pack stays off.', '\n'.join(log()))
        # B7: too little disk to unpack it: m4 says why, nothing starts
        self.sim.set('statfs_free_blocks', 1)
        press(M1, *self.home_row('sound packs'))  # home, the page again: no key counts before its rows are read
        page(['pack row: Fixture Pack | 0 | %u KiB | selected' % kib(unpacked), 'pack page: 1 rows, %s free' % size(2)])
        press(M3)  # on again
        saved(('test.tfw', None))
        changes('Changes: 1: Fixture Pack=on')
        started = count('] progress: ')
        press(M1, M4)  # m4: boot
        short = kib(unpacked) - 2
        short = size(short + (102 if short >= 1024 else 0))  # never less than what is missing
        self.until(lambda: count('menu: line: Not enough space: free %s more.' % short), 'refused', 100)
        self.sim.settle()
        self.assertEqual(count('] progress: '), started)  # nothing started
        self.sim.set('statfs_free_blocks', 1000000)
        press(*self.home_row('sound packs'))  # read again
        page(
            [
                'pack row: Fixture Pack | 9 | %u KiB | selected' % kib(unpacked),
                'pack page: 1 rows, %s free' % size(on_after),
            ]
        )
        listed = 'pack row: Fixture Pack | %%d | %u KiB | selected' % kib(unpacked)
        marked = [  # no line saying so: the row and the free space after the next boot show it
            listed % 24,  # still listed, marked (and its change), no longer on
            'pack page: 1 rows, %s free' % size(free + kib(len(data))),
        ]
        press(M2)  # marked at once, no hold
        page(marked)
        saved(('test.tfw', 'test.tfw'))  # its on kept
        press(M2)  # undone on the page: on, as it was
        page([listed % 9, 'pack page: 1 rows, %s free' % size(on_after)])
        saved(('test.tfw', None))
        press(M2)
        page(marked)
        saved(('test.tfw', 'test.tfw'))
        # The delete's row; its undo keeps the pack (on, as it was before the mark)
        press(M1)
        changes('Changes: 1: Fixture Pack=delete')
        press(M1, M2)  # Review, its first row undone: the mark goes, its on comes back
        changes('Changes: 1: Fixture Pack=on')
        saved(('test.tfw', None))
        # marked again: the next boot removes it (the plan's step), the mark and its on go with it
        press(M1, *self.home_row('sound packs'))
        page([listed % 9, 'pack page: 1 rows, %s free' % size(on_after)])
        press(M2)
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
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])

        def installed():
            self.assertTrue((self.live / 'manifest.json').exists() and (self.records / 'xyf-pack.json').exists())
            self.assertFalse(self.retained.exists())
            self.assertEqual([row['state'] for row in self.listed('fixture')], ['active'])

        def pick(base, turn, steps=((1, 1, 'Saving settings'),)):
            self.pick_on_home(base, turn)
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

        press = self.press
        until = lambda got, want: self.until(lambda: got() == want, want, 100)
        changes = lambda: (self.lines('] menu: changes ') or [None])[-1]

        def saved():  # the saved base, once written and read back (None: busy)
            f = packs.saved(self.dev)[1]
            return f and (f['base'], f['record'], f['saving'])

        until(changes, 'No changes:')
        press(*row(0)[:-1], xyf_host.KEYS['knob2+'])  # home's firmware row: knob 2 picks the next base
        until(saved, ('opxy-121-stock', 1, 0))
        until(changes, 'Changes: 1: firmware=OP-XY (stock copy) 1.2.1')
        press(M1, M2)  # its one row undone at once
        until(changes, 'No changes:')
        until(saved, (BASE, 1, 0))
        after = '\n'.join(self.log()).split('] menu: undo change 0: ', 1)[1]
        drawn = [line.split('] menu: changes ', 1)[1] for line in after.splitlines() if '] menu: changes ' in line]
        self.assertEqual(drawn, ['No changes:'])  # straight there: no "other changes" while the pick is saved
        press(M4)  # on Review: the base the last boot started, nothing to do
        self.os_runs()
        self.assertEqual(self.lines('menu: boots the default '), [BASE])
        self.assertEqual(self.lines('frame: progress'), [])

    def test_review_stays_once_nothing_is_left_on_it(self):
        """Its last change undone, by m2, m3 or a computer, it shows that nothing changes; a change that comes in is
        listed there again. m1 leaves it, and opens it only once there is a change; SHIFT + m4 leaves it for Home."""
        press = self.press
        changes = lambda want: self.until(lambda: self.lines('] menu: changes ')[-1:] == [want], want, 100)
        pages = lambda: [line.split()[0] for line in self.lines('] menu: screen ')]
        changes('No changes:')
        on = 'Changes: 1: test.tfw=on'
        self.save('enable', 'test.tfw', ('test.tfw', None))
        changes(on)
        press(M1)
        for undo in (lambda: press(M2), lambda: press(M3), lambda: self.change('disable', 'test.tfw')):
            undo()
            changes('No changes:')
            press(M2, M3)  # nothing to undo
            self.assertEqual(pages()[-1], '7')
            self.sim.settle()
            self.save('enable', 'test.tfw', ('test.tfw', None))
            changes(on)  # listed on the page that stayed: m2 and m3 undo it
        press(M2)
        changes('No changes:')
        press(M1)
        self.until(lambda: pages()[-1] == '0', 'Home', 100)
        seen = len(pages())
        press(M1)
        self.sim.settle()
        self.assertEqual(pages()[seen:], [])
        self.save('enable', 'test.tfw', ('test.tfw', None))
        changes(on)
        press(M1)
        self.until(lambda: pages()[-1] == '7', 'Review', 100)
        self.key(SHIFT, 1)
        press(M4)
        self.key(SHIFT, 0)
        self.until(lambda: self.lines('menu: plan ended, the menu stays'), 'the plan', 100)
        changes('No changes:')
        seen = len(pages())
        press(M1)  # on Home: nothing to leave or to open
        self.sim.settle()
        self.assertEqual(pages()[seen:], [])

    def test_a_pack_teenage_engineering_installed_counts_as_installed(self):
        """A pack folder in content/dlc without our records (teenage engineering's updater put it there) is installed
        and on: its .tfw turned on is used up at the next boot, the folder untouched, and the plan goes on."""
        theirs = self.live / 'samples/theirs.wav'
        theirs.parent.mkdir(parents=True)
        theirs.write_bytes(b'theirs')
        self.save('enable', 'test.tfw', ('fixture,test.tfw', None))  # the first save: the packs on stay on
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.assertEqual(
            [p.relative_to(self.live).as_posix() for p in self.live.rglob('*')], ['samples', 'samples/theirs.wav']
        )
        self.assertFalse(self.retained.exists() or self.records.exists())
        self.assertEqual(self.saved(), ('fixture', None))  # the name saved on is the pack's, never its file's
        self.press(*row(1))  # home's Sound packs row: the pack, on and not ours
        shown = self.until(lambda: self.lines('] pack row: '), 'the Sound packs page', 100)
        self.assertEqual(shown[-1].split(' | ')[:2], ['fixture', '1'])

    def test_the_developers_three_packs_copied_into_the_inbox_show_once_each(self):
        """A hands-on pass in small: one pack imported and on (fixture), one folder in content/dlc
        without our records (theirs), then three .tfw copied into the inbox (both packs again, and a new one) and the
        Sound packs page opened. One pack is one row, by its folder: the two .tfw of packs already here have none and go
        from the inbox without a plan step; nothing is imported twice. After turning the pack off and two boots, the
        second boot plans nothing, each pack is still one row, and no .tfw is read again (inbox-packs.json). The
        new one turned on, its import step has its pack's name."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])  # fixture: on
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
            """The Sound packs page opened, until its rows (as it last logged them, sorted) are want."""
            self.press(*row(1))  # home's Sound packs row

            def shown():
                lines = [x.split('] ', 1)[1] for x in self.log()]
                first = last = max((i for i, x in enumerate(lines) if x.startswith('pack page: ')), default=0)
                while first > 0 and lines[first - 1].startswith('pack row: '):
                    first -= 1
                return sorted(x.split(' | ')[0][len('pack row: ') :] for x in lines[first:last])

            self.until(lambda: shown() == want, want, 100)

        inbox_is = lambda want: self.until(lambda: sorted(p.name for p in self.inbox.iterdir()) == want, want, 100)
        names = ['New', 'Theirs', 'fixture']  # (the fixture's manifest has no name)
        rows_are(names)
        inbox_is(['new.tfw'])  # the two duplicates removed, quietly
        self.assertEqual(self.change('disable', 'fixture'), ids.S_OK)
        self.until(lambda: not self.saved()[0], 'fixture off', 100)
        self.assertEqual(self.boot(shown=False), [(1, 1, 'Turning off fixture')])  # no step for a duplicate
        self.assertEqual(self.boot(shown=False), [])  # the next boot: nothing left to do
        rows_are(names)
        inbox_is(['new.tfw'])
        self.assertNotIn('content: read', '\n'.join(menu_log.live(self.dev)[3]))  # its facts kept: never peeked again
        listed = {d: sorted(p.name for p in (self.root / d).iterdir()) for d in ('xy-forever/packs', 'content/dlc')}
        self.assertEqual(listed, {'xy-forever/packs': ['fixture'], 'content/dlc': ['theirs']})  # nothing twice
        self.assertEqual(sorted(p.name for p in (self.root / 'xy-forever/pack-records').iterdir()), ['fixture'])
        (self.inbox / 'new.tfw').write_bytes(tfw('other', b'Other'))  # a copy over it: another pack, read anew
        self.press(*[xyf_host.KEYS['m1']] * 2)  # back home
        rows_are(['Other', 'Theirs', 'fixture'])
        # Turned on, its import step is named as the page names it (its kept facts), not by its file
        self.assertEqual(self.change('enable', 'new.tfw'), ids.S_OK)
        self.until(lambda: 'new.tfw' in (self.saved()[0] or ''), 'new.tfw on', 100)
        self.assertEqual(self.boot(shown=False)[0], (1, 2, 'Importing Other'))

    def test_a_pack_sent_again_under_another_name_turns_on_and_no_name_is_left_naming_nothing(self):
        """A pack turned off, then its .tfw sent again under another name, on (the web app's upload): the menu
        removes the .tfw as a duplicate and the name saved on becomes the pack's, so the next start turns it on.
        A name that names no pack (one left by an older build) is forgotten at that start."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])
        self.assertEqual(self.change('disable', 'fixture'), ids.S_OK)
        self.assertEqual([label for _, _, label in self.boot(shown=False)], ['Turning off fixture'])
        self.save('enable', 'gone.tfw', ('gone.tfw', None))
        (self.inbox / 'copy.tfw').write_bytes(self.data)
        self.assertEqual(self.change('enable', 'copy.tfw'), ids.S_OK)
        self.press(*row(1))  # the Sound packs page reads the packs: copy.tfw is fixture's
        renamed = lambda: not (self.inbox / 'copy.tfw').exists() and self.saved() == ('gone.tfw,fixture', None)
        self.until(renamed, "the pack's name saved on", 100)
        self.press(*[xyf_host.KEYS['m1']] * 2)  # back home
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
        self.until(lambda: logged('content: read'), 'test.tfw peeked', 10)  # its facts are written next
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

        def save(on):
            code, fields = self.held(lambda: packs.saved(self.dev))
            self.assertEqual(code, ids.S_OK)
            request = packs.save_request(fields, on, [])
            self.assertEqual(self.held(lambda: self.dev.call(ids.CONFIG_SET, request))[0], ids.S_OK)

        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        advance_until = lambda done: self.until(done, 'the write', 50)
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
        """A pack turned on on the Sound packs page, then m4 on home while its save is still written (the config
        job, at the quiet moment after the toggle): the boot is taken, never "Busy"; the save ends, then the plan
        imports the pack and boots, with no other key. Its progress screen is the last frame before the OS."""

        log, press = self.log, self.press
        press(*row(1))  # home's Sound packs row: the page, its .tfw row read
        self.until(lambda: self.lines('] pack row: '), 'the Sound packs page', 100)
        press(M3, M1)  # on: saved at the quiet moment; home
        self.sim.set('a_slow_ms', 150)  # the save's write takes a while

        def writing():
            jobs = [x.split(' | ') for x in menu_log.live(self.dev)[3] if ' job | ' in x]
            started = [j[1] for j in jobs if j[2:4] == ['record write', '/yaffs2/xy-forever/config.json']]
            return started and not any(j[1] == started[-1] and j[2] == 'done' for j in jobs)

        self.until(writing, 'the write')
        since = len(log())
        press(M4)  # boot
        self.sim.set('a_slow_ms', 0)
        self.os_runs()
        self.assertFalse([line for line in log() if 'Busy' in line])
        # The frames drawn from the press to the OS (sim frame log): home while the save ends, then the plan's
        # progress screen, then the starting screen (the logo), nothing between them (no home)
        self.assertEqual(
            [x.split('frame: ', 1)[1].split(' at ')[0] for x in log()[since:] if 'frame: ' in x],
            ['progress', 'starting'],
        )
        self.menu_again()
        self.assertEqual(
            self.plan_lines()[:2], ['plan: steps | 2 | opxy-121', 'plan: step | 1/2 | Importing a sound pack']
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
        self.held(lambda: self.press(M4))
        self.assertEqual(self.held(lambda: packs.edit(self.dev, 'disable', 'one.tfw', timeout=0))[0], ids.S_BOOTING)
        self.os_runs()
        self.sim.set('hold_clock', 0)
        self.menu_again()
        self.assertEqual(
            sorted(p.name for p in (self.root / 'content/dlc').iterdir() if p.name in names), sorted(names)
        )
        self.assertEqual(sorted((self.saved()[0] or '').split(',')), sorted(names))

    def test_menu_continue_runs_the_saved_plan_as_m4_does(self):
        """menu.continue (xyf-host continue, the npm client's continueBoot) boots through the saved plan, as m4
        on home does: a pack turned on is imported before the OS starts, never left for a later boot."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.dev.call(ids.CONTINUE, b'')[0], ids.S_OK)
        self.os_runs()
        self.assertTrue(self.live.exists())
        self.assertFalse((self.inbox / 'test.tfw').exists())
        self.menu_again()
        self.assertIn('plan: step | 1/2 | Importing a sound pack', self.plan_lines())
        self.assertEqual(self.saved(), ('fixture', None))

    def test_a_delete_mark_goes_with_its_file_or_a_new_copy(self):
        """A delete mark stays while PLAY boots without the plan. It goes when its .tfw is gone (the next reading of
        the packs) or when a new copy comes in under its name (an MTP copy): the new copy is not the one marked."""
        import test_mtp_responder as R
        import test_sim_mtp_session as T

        unmarked = lambda: self.until(lambda: not self.saved()[1], 'the mark gone', 100)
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
        self.press(*row(1))  # the Sound packs page reads the packs
        unmarked()

    def space(self):
        """The blobs' bytes (the space a pack's import takes and its delete frees)."""
        blobs = self.root / 'xy-forever/blobs'
        return sum(p.stat().st_size for p in blobs.iterdir()) if blobs.exists() else 0


if __name__ == '__main__':
    unittest.main()
