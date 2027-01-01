"""In the simulator: keys on the Sound packs page. A change is saved whatever page shows and holds a boot no longer than
its save takes; the selection stays on its pack while the list changes. Needs clang++ and the private stock 1.2.1 images
(skipped without them). No device access."""

import shutil
import unittest

import pytest
import test_sim_packs_unread as U
from sim_base import UNAVAILABLE
from test_sim_pack_import import CONFIG, row

from xy_forever import native_json
from xyf_dev.host import pack_change as packs
from xyf_dev.host.xyf_host import KEYS

M1, M2, M3, M4 = KEYS['m1'], KEYS['m2'], KEYS['m3'], KEYS['m4']
CANT_SAVE = 'Too many packs to save.'


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PacksPageKeys(U.Driver, unittest.TestCase):
    connect = U.PacksUnread.connect
    start, content, known = U.PacksUnread.start, U.PacksUnread.content, U.PacksUnread.known

    def page(self, start=True):
        """The Sound packs page open, its first pack selected."""
        if start:
            self.start()
        self.known()
        self.dev = self.connect(startup_ready=True)
        self.press(*row(1))
        self.until(
            lambda: self.lines('] pack page: ')[-1:] and self.lines('] pack page: ')[-1].startswith('3 rows'),
            'rows',
            100,
        )

    def at_once(self, *keys):
        """The OP-XY's own keys, all found in one look of the menu's loop."""
        self.sim.set('hold_clock', 1)
        for key in keys:
            for pressed in (1, 0):
                self.assertTrue(self.sim.control(f'realkey {key} {pressed}').get('ok'))
        self.sim.advance(60)
        self.sim.set('hold_clock', 0)

    def off(self):
        """The packs saved off (put there by another tool, they are on until then)."""
        path = self.root / CONFIG
        return list(native_json.config_read(path.read_bytes())['desired'].get('off', ())) if path.exists() else []

    def rows(self):
        """The rows last shown: (name, flags, selected)."""
        said = self.lines('] pack row: ')
        count = int(self.lines('] pack page: ')[-1].split()[0])
        return [(r.split(' | ')[0], int(r.split(' | ')[1]), r.endswith('| selected')) for r in said[-count:]]

    def test_a_change_is_saved_after_its_page_is_left(self):
        self.page()
        first = self.rows()[0][0]
        self.at_once(M3, M1)
        self.until(lambda: self.off() == [first], 'the save', 100)
        self.press(M4)
        self.os_runs()

    def test_a_boot_in_the_same_look_waits_for_the_save(self):
        self.page()
        first = self.rows()[0][0]
        self.at_once(M3, M4)
        self.os_runs()
        self.assertFalse((self.root / 'content/dlc' / first).exists())

    def test_a_save_that_fails_says_so_and_starts_nothing(self):
        full = ','.join('gone-%d' % i for i in range(320))  # no room for another name
        self.start(saved=native_json.config_document(dict(base='opxy-121', off=full)))
        self.page(start=False)
        self.at_once(M3, M4)
        self.until(lambda: any(CANT_SAVE in x for x in self.log()), 'the line', 100)
        self.sim.advance(2000)
        self.assertEqual(self.lines('menu: boots '), [])

    def test_more_packs_than_it_lists(self):
        """260 packs: 256 listed. A host's lists longer than one request turn one off, m2 marks one for deletion, and the
        next start does both; the packs not listed stay."""
        names = ['%03d-pack' % i for i in range(260)]
        self.start(names, bare=True)
        self.known('256 on')
        self.dev = self.connect(startup_ready=True)
        self.press(*row(1))
        page = lambda: self.lines('] pack page: ')[-1:]
        self.until(lambda: page() and page()[0].startswith('256 rows'), 'rows', 100)
        deleted, off = self.rows()[0][0], self.rows()[1][0]
        long = ['%03d-%s' % (i, 'gone' * 14) for i in range(150)]  # (names of no pack: kept until the next start)
        self.assertEqual(packs.save(self.dev, None, [], off=long + [off])[0], 0)
        self.press(M2)
        self.until(lambda: packs.saved(self.dev)[1]['deleted'] == [deleted], 'the mark', 100)
        self.assertEqual(sorted(packs.saved(self.dev)[1]['off']), sorted(long + [off]))
        self.press(M4)
        self.os_runs()
        self.assertEqual({p.name for p in (self.root / 'content/dlc').iterdir()}, set(names) - {deleted, off})
        self.assertEqual([p.name for p in (self.root / 'xy-forever/packs').iterdir()], [off])

    def test_the_selection_and_a_press_stay_on_their_pack(self):
        """The pack above the selected one goes, and the packs are read again: the selection stays on its pack, and m3
        found at any moment of that reading turns that one off."""
        self.start()
        for at in (0, 40, 80, 120, 160, 200, 240, 280):
            with self.subTest(at=at):
                self.page(start=False)
                first, (name, *_), last = self.rows()
                self.press(KEYS['knob1+'])
                self.until(lambda name=name: (name, 1, True) in self.rows(), 'the selection', 100)
                shutil.rmtree(self.root / 'content/dlc' / first[0])
                self.sim.set('a_slow_ms', 15)
                self.sim.set('hold_clock', 1)  # m3 comes `at` ms after the change, however slow the host (at_once: off)
                change = lambda last=last: packs.edit(self.dev, 'disable', last[0], timeout=0)[0]
                self.assertEqual(self.taken(lambda change=change: self.held(change)), 0)
                self.sim.advance(at)
                self.at_once(M3)
                self.sim.set('a_slow_ms', 0)
                self.until(lambda name=name, last=last: sorted(self.off()) == sorted([name, last[0]]), 'saved', 100)
                self.until(lambda: len(self.rows()) == 2, 'read again', 100)
                self.assertEqual([r[0] for r in self.rows() if r[2]], [name])
                # the next: three packs again, nothing saved
                self.sim.settle()
                (self.root / CONFIG).unlink()
                folder = self.root / 'content/dlc' / first[0]
                folder.mkdir()
                (folder / 'manifest.json').write_bytes(b'{"name":"%s"}' % first[0].encode())
                starts = self.content().count('-')
                self.sim.control('power play')
                # (in the log: the row is blank only until the packs are read, which a slow host can miss)
                self.until(lambda starts=starts: self.content().count('-') > starts, 'the menu', 100)
