"""A full firmware library (16 entries) on the menu: the Firmware page lists every entry (it scrolls), so knob 1
reaches each row, m4 marks each one (and takes the mark away again), knob 1's push and knob 2 pick the last
one, and knob 2 on home's firmware row steps through every entry to the last, also in the pass the library is read
again. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import os
import shutil
import struct
import tempfile
import time
import unittest
from pathlib import Path

import pytest
import test_sim_firmware_delete as F
import test_sim_pack_import as I

from xy_forever import bounds
from xy_forever import usb_proto as P
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host

LIBRARY = 16  # library.hpp max_entries: the most the library holds
KNOB2_BACK, KNOB2_ON = xyf_host.KEYS['knob2-'], xyf_host.KEYS['knob2+']
KNOB2 = xyf_host.KEYS['click2']  # its push
PRESS_M4 = ['realkey %d %d' % (F.M4, pressed) for pressed in (1, 0)]
SETTINGS_QUIET_MS = 1000  # settings.hpp quiet_ms


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class FullLibrary(I.PackSetup):
    def seeded(self):
        """The seed's two stock entries, then copies of the same image to 16: made once for the class (linked: no copy
        written), each test gets its own copy."""
        firmware = self.root / 'xy-forever/firmware'
        if not self.full.exists():
            self.fill(firmware)
            firmware.rename(self.full)
        else:
            shutil.rmtree(firmware)
        sim.copy_seed(self.full, firmware, copy=os.link)
        self.ids = sorted(p.name for p in firmware.iterdir())

    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory(prefix='xyf-rows-')
        cls.addClassCleanup(folder.cleanup)
        cls.full = Path(folder.name) / 'firmware'

    def fill(self, firmware):
        image, manifest = firmware / 'opxy-121/os.ldr', (firmware / 'opxy-121/manifest.json').read_bytes()
        self.assertEqual(manifest.count(b'"OP-XY 1.2.1"'), 1)
        for n in range(LIBRARY - 2):
            folder = firmware / ('row-%02d' % n)
            folder.mkdir()
            os.link(image, folder / 'os.ldr')
            (folder / 'manifest.json').write_bytes(manifest.replace(b'"OP-XY 1.2.1"', b'"Row %02d"' % n))

    press = F.FirmwareDelete.press
    logged = F.FirmwareDelete.logged
    home_row = F.FirmwareDelete.home_row

    def startup(self):
        return packs.saved(self.dev)[1]['base']

    def row_id(self):
        """The selected row's entry, as m4 on it says (marked, then the mark taken away; or why it stays)."""
        self.press(F.M4)
        said = self.logged('firmware: ')
        verb, entry = said.split(' | ')[:2]
        if verb == 'delete':
            self.press(F.M4)
            self.assertEqual(self.logged('firmware: '), 'keep | ' + entry)
        else:
            self.assertEqual(verb, 'stays', said)
        return entry

    @pytest.mark.gate  # some 100 key presses
    def test_every_entry_reached_marked_picked_and_stepped_to(self):
        self.seen = {}
        self.assertEqual(len(self.ids), LIBRARY)
        # the Firmware page: knob 1 reaches every row, m4 marks each
        self.press(*self.home_row('firmware'), *[F.KNOB1_BACK] * LIBRARY)
        rows = [self.row_id()]
        for _ in range(LIBRARY - 1):
            self.press(F.KNOB1_ON)
            rows.append(self.row_id())
        self.assertEqual(sorted(rows), self.ids)
        # knob 1 clamped on the last row, its push picks it; knob 2 (turned, then pushed) the one before it, then
        # the last again
        self.press(F.KNOB1_ON, F.KNOB1)
        self.assertEqual(self.startup(), rows[-1])
        self.press(F.KNOB1_BACK)
        self.press(KNOB2_ON)
        self.assertEqual(self.startup(), rows[-2])
        self.press(F.KNOB1_ON, KNOB2)
        self.assertEqual(self.startup(), rows[-1])
        # home: knob 2 on the firmware row steps back through every entry to the first, then forward to the last
        self.press(F.M1, *self.home_row('firmware')[:-1])
        stepped = [self.startup()]
        for _ in range(LIBRARY - 1):
            self.press(KNOB2_BACK)
            stepped.append(self.startup())
        self.assertEqual(stepped, rows[::-1])
        for _ in range(LIBRARY - 1):
            self.press(KNOB2_ON)
        self.assertEqual(self.startup(), rows[-1])

    def real(self, *commands):
        """The owner's own knobs and keys (the PSoC's frames), all before the menu's next look at them."""
        for command in commands:
            self.assertTrue(self.sim.control(command).get('ok'), command)

    def lines(self, text):
        log = self.sim.log.read_text(errors='replace').splitlines()
        return [line.split(text, 1)[1] for line in log if text in line]

    def turned_in_its_save(self, *commands):
        """Home, knob 2 on the firmware row: a click, then commands (the owner's) while its save waits on a stalled
        storage, 60 ms apart. The ids from the startup firmware on, in the way the clicks (self.turn) go."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1])
        at = self.ids.index(self.startup())
        self.turn, ahead = ('knob 2 2', self.ids[at:]) if at < 8 else ('knob 2 -2', self.ids[at::-1])
        self.sim.set('hold_clock', 1)  # the save waits as long as this test needs, not at the host's pace
        self.sim.set('a_slow_ms', 400)
        self.real(self.turn)
        self.sim.until(lambda: self.sim.status()['rw_open'], 'the save began')
        self.sim.set('a_stall_now', 2000)
        self.sim.advance(500)  # the menu waits now, past the commands
        for command in commands:
            self.real(*(self.turn if part == 'turn' else part for part in command))
            self.sim.advance(60)
        self.assertEqual(len(self.lines('menu: base picked: ')), 1)  # none taken inside the wait
        return ahead

    def go_on(self):
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)

    def nothing_starts(self, startup):
        self.sim.advance(5000)
        self.sim.settle()
        self.assertEqual(self.lines('menu: boots the default '), [])
        self.assertEqual(self.lines('frame: progress'), [])
        self.assertEqual((self.startup(), self.lines('frame: home firmware ')[-1]), (startup, startup))

    def test_quick_clicks_each_count(self):
        """On the device, knob 2 turned quickly on home moved one firmware, and a setting's knob one value: the clicks
        the menu found together each stepped from the same one."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], *[KNOB2_BACK] * LIBRARY)
        first = self.ids.index(self.startup())
        self.sim.advance(3000)  # saved
        config = self.root / I.CONFIG  # each save is a new file, renamed over the last
        inode = lambda: config.stat().st_ino if config.exists() else None
        for clicks in (2, 3, 4):  # knob_input.hpp max_moves
            with self.subTest(clicks=clicks):
                first += clicks
                saves = {None, inode()}
                had = len(saves)
                self.real('knob 2 2 %d' % clicks)
                self.sim.advance(100)
                self.assertEqual(self.startup(), self.ids[first])
                for _ in range(30):
                    self.sim.advance(100)
                    saves.add(inode())
                self.assertEqual(len(saves) - had, 1)  # one save, however many clicks
        self.press(*self.home_row('settings'), F.KNOB1_ON, F.KNOB1_ON)
        self.real('knob 3 2 3')
        self.sim.until(lambda: self.lines('settings: set row '), 'the setting')
        self.assertEqual(self.lines('settings: set row '), ['3 to 3: note='])  # the saver: 1 min to 10 min
        self.assertEqual(self.lines('frame: setting ')[-1], '3 is 3')

    @pytest.mark.gate  # a boot
    def test_turned_then_m4_in_a_wait_boots_the_last_one(self):
        """On the device, m4 right after quick clicks could start the firmware picked before them."""
        ahead = self.turned_in_its_save(['turn'], ['turn'], PRESS_M4)
        self.assertEqual(self.lines('menu: boots the default '), [])  # nothing starts inside the wait
        self.go_on()
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [ahead[3]])

    @pytest.mark.gate  # three cases on one device
    def test_m4_then_a_turn_starts_nothing(self):
        """m4 starts the firmware on screen when it is pressed, or nothing: a turn after it takes it back, found in the
        same look, inside the same wait, or while the boot waits for a save."""
        ahead = self.turned_in_its_save(PRESS_M4, ['turn'])
        self.go_on()
        self.nothing_starts(ahead[2])
        self.sim.set('hold_clock', 1)  # the menu's next look is the advance's, all three there
        self.real(*PRESS_M4, self.turn)
        self.sim.advance(60)
        self.sim.set('hold_clock', 0)
        self.nothing_starts(ahead[3])
        self.sim.set('hold_clock', 1)
        self.sim.set('a_slow_ms', 400)
        self.real(self.turn)
        self.sim.until(lambda: self.sim.status()['rw_open'], 'the save began')
        self.real(*PRESS_M4)
        self.sim.until(lambda: self.lines('menu: boot waits for a save'), 'the boot waits')
        self.real(self.turn)
        self.sim.advance(60)
        self.go_on()
        self.nothing_starts(ahead[5])

    @pytest.mark.gate
    def test_turned_in_a_wait_is_saved_once(self):
        """Two clicks while the first one's save waits: each shows at once, that save does not count for them, and they
        share one of their own. PLAY after them does nothing, and leaving home's row keeps them."""
        ahead = self.turned_in_its_save(['turn'], ['turn'], ['realkey 51 1', 'realkey 51 0', 'knob 1 2'])
        self.assertEqual(self.lines('frame: home firmware ')[-3:], ahead[1:4])
        self.go_on()
        self.sim.until(lambda: len(self.lines('menu: base picked: ')) == 2, 'the clicks taken')
        path = self.root / I.CONFIG
        base = lambda: path.exists() and I.native_json.config_read(path.read_bytes())['desired']['base']
        self.sim.until(lambda: base() == ahead[3], 'the save', 10000)
        self.nothing_starts(ahead[3])
        self.assertEqual(self.lines('frame: home firmware ')[-3:], ahead[1:4])  # no older one in between

    @pytest.mark.gate
    def test_a_setting_turned_in_its_save_keeps_the_clicks(self):
        """Two clicks on a setting while the save of the one before waits for storage: each shows, both are saved."""
        self.seen = {}
        self.press(*self.home_row('settings'), F.KNOB1_ON, F.KNOB1_ON)
        self.sim.settle()
        self.sim.set('hold_clock', 1)
        self.real('knob 3 2')
        self.sim.advance(SETTINGS_QUIET_MS - 100)
        self.assertFalse(self.sim.status()['rw_open'])
        self.sim.set('a_stall_now', 2000)
        self.sim.advance(500)  # the save asks for its write window now
        for _ in range(2):
            self.real('knob 3 2')
            self.sim.advance(60)
        self.assertEqual(self.lines('frame: setting ')[-3:], ['3 is 1', '3 is 2', '3 is 3'])
        self.go_on()
        path = self.root / 'xy-forever/settings.json'
        self.sim.until(lambda: path.exists() and '"saver":"10"' in path.read_text(), 'the save', 10000)
        self.assertEqual(self.lines('settings: set row '), ['3 to 1: note=', '3 to 3: note='])
        self.assertEqual(self.lines('frame: setting ')[-1], '3 is 3')

    def turned_in_a_request(self, *frames):
        """A click on home's firmware row while the first of a host's requests waits on storage, frames behind it in the
        same write: (the startup firmware before, the one clicked to, the replies)."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1])
        self.sim.settle()
        before = self.startup()
        at = self.ids.index(before)
        to = self.ids[at + 1 if at < 8 else at - 1]
        behind = [frame(to) if callable(frame) else frame for frame in frames]
        self.sim.set('hold_clock', 1)
        self.sim.set('a_stall_now', 2000)
        seqs = self.send((P.LIST_DIR, b'/yaffs2\0' + bytes(4)), *behind)
        self.sim.advance(500)
        self.real('knob 2 %d' % (2 if at < 8 else -2))
        self.sim.advance(60)
        self.assertEqual(self.lines('frame: home firmware ')[-1], to)
        self.assertEqual(self.lines('menu: base picked: '), [])
        self.sim.set('hold_clock', 0)
        return before, to, self.replies(seqs)

    @pytest.mark.gate  # a second start, then a boot
    def test_clicks_while_a_deleted_packs_files_go_each_count(self):
        """Clicks, then m4, while the idle menu's removal of a deleted pack's files waits on storage: each click shows at
        once and counts, the removal pauses for them, and m4 starts the last one."""
        blobs, gone = self.root / 'xy-forever/blobs', self.root / 'xy-forever/tmp/pkg-v1-delete-7'
        blobs.mkdir(exist_ok=True)
        gone.mkdir(parents=True)
        kept = {p.name for p in blobs.iterdir()}
        for i in range(50):
            (blobs / hashlib.sha256(b'gone %d' % i).hexdigest()).write_bytes(b'x')
        left = lambda: len({p.name for p in blobs.iterdir()} - kept)
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect(startup_ready=True)
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], *[KNOB2_BACK] * LIBRARY)
        first = self.ids.index(self.startup())
        self.sim.set('hold_clock', 1)
        for _ in range(2000):  # 10 s; in small steps, to stop within it
            if left() < 50:
                break
            self.sim.advance(5)
        self.sim.set('a_stall_now', 600)
        self.sim.advance(300)
        waiting = left()
        self.assertGreater(waiting, 0)
        picked = len(self.lines('menu: base picked: '))
        for _ in range(3):
            self.real('knob 2 2')
            self.sim.advance(60)
        self.assertEqual(self.lines('frame: home firmware ')[-3:], self.ids[first + 1 : first + 4])
        self.assertEqual(len(self.lines('menu: base picked: ')), picked)  # inside the wait
        self.sim.advance(300)  # past it
        self.assertEqual(len(self.lines('menu: base picked: ')), picked + 1)
        self.assertGreaterEqual(left(), waiting - 4)  # what the wait was in the middle of, no more
        self.real(*PRESS_M4)
        self.sim.set('hold_clock', 0)
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [self.ids[first + 3]])
        self.assertLessEqual(kept, {p.name for p in blobs.iterdir()})

    @pytest.mark.gate  # a boot
    def test_a_hosts_change_made_before_a_click_is_refused(self):
        """A click, then a host's change still made for the startup firmware before it (a delete mark on the one clicked
        to): refused, and m4 starts the firmware on screen."""
        _, to, replies = self.turned_in_a_request(
            self.mark(), *[(ids.KEY, struct.pack('<II', F.M4, pressed)) for pressed in (1, 0)]
        )
        self.assertEqual([struct.unpack_from('<I', body)[0] for body in replies], [ids.S_OK, ids.S_REFUSED, 0, 0])
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [to])

    @pytest.mark.gate  # nine cases, then a boot
    def test_every_order_of_a_click_m4_and_the_host(self):
        """m4 starts the firmware Home's last frame showed when it was pressed, or nothing; of a click and config.startup the
        last one counts. What shares a step is in one pass, its keys first; a boot ends the row's simulator, so only the
        last row boots."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], *[KNOB2_BACK] * LIBRARY)
        at = self.ids.index(self.startup())
        for name, steps, moved in (  # steps, a pass each; moved: rows from the startup firmware before
            ('click and m4', [['click', 'm4']], 1),
            ('m4 and click', [['m4', 'click']], 1),
            ('m4 and startup', [['m4', 'startup 2']], 2),
            ('click, m4 and startup', [['click'], ['m4', 'startup 2']], 2),
            ('click and startup', [['click', 'startup 2']], 2),
            ('startup, then a click', [['startup 2'], ['back']], 1),
            ('m4 waits for a save, startup', [['click'], ['save'], ['m4'], ['startup 3']], 3),
            ('m4 waits for a save, click', [['click'], ['save'], ['m4'], ['click']], 2),
            ('startup on another page, back and m4', [['page'], ['startup -4'], ['m1', 'm4']], -4),
        ):
            with self.subTest(name):
                self.steps(at, steps)
                at += moved
                self.nothing_starts(self.ids[at])
                self.sim.advance(3000)  # saved
        self.steps(at, [['click', 'startup -2'], ['m4']])
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [self.ids[at - 2]])

    @pytest.mark.gate  # a boot
    def test_a_click_while_menu_continue_waits_counts(self):
        """A click while a host's menu.continue closes the write window, before the boot begins, still counts."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], *[KNOB2_BACK] * LIBRARY)
        self.sim.settle()
        self.assertEqual(self.dev.change(P.MAKE_DIR, '/yaffs2/xy-forever/inbox/new')[0], ids.S_OK)
        self.sim.set('hold_clock', 1)
        self.sim.set('a_stall_now', 2000)
        self.send((ids.CONTINUE, b''))
        self.sim.advance(500)
        self.real('knob 2 2')
        self.sim.advance(60)
        self.assertEqual(self.lines('frame: home firmware ')[-1], self.ids[1])
        self.assertNotIn(self.ids[1], self.lines('menu: base picked: '))  # not taken inside the wait
        self.sim.set('hold_clock', 0)
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [self.ids[1]])

    @pytest.mark.gate  # a boot
    def test_a_click_before_menu_converge_counts(self):
        """A click in the pass of a host's menu.converge (mode 1, boot what is saved) is the firmware that starts."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], *[KNOB2_BACK] * LIBRARY)
        self.steps(self.ids.index(self.startup()), [['click', 'converge']])
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [self.ids[1]])

    def steps(self, at, steps):
        """Each step's inputs in one pass (its commands), then a frame; startup N: config.startup of the row at + N."""
        request = struct.pack('<II', 1, 1) + b'\0'
        self.sim.set('hold_clock', 1)
        for step in steps:
            seqs = []
            for part in step:
                word, _, n = part.partition(' ')
                if word == 'save':
                    self.sim.set('a_slow_ms', 400)
                    self.sim.until(lambda: self.sim.status()['rw_open'], 'the save began')
                elif word in ('m1', 'm4', 'page'):  # page: the Firmware page, from home's row
                    key = {'m1': F.M1, 'm4': F.M4, 'page': F.KNOB1}[word]
                    self.real(*['realkey %d %d' % (key, pressed) for pressed in (1, 0)])
                elif word == 'startup':
                    payload = struct.pack('<II', 1, 0) + self.ids[at + int(n)].encode() + b'\0'
                    seqs += self.send((ids.STARTUP, payload))
                elif word == 'converge':
                    seqs += self.send((ids.MENU_CONVERGE, request + hashlib.sha256(request).digest()))
                else:
                    self.real('knob 2 %d' % (2 if word == 'click' else -2))
            self.sim.advance(60)
            if seqs:
                self.sim.set('hold_clock', 0)
                self.assertEqual([struct.unpack_from('<I', body)[0] for body in self.replies(seqs)], [ids.S_OK])
                self.sim.set('hold_clock', 1)
        self.go_on()

    def mark(self):
        """A host's delete mark, on the firmware given later."""
        fields = packs.saved(self.dev)[1]
        return lambda to: (ids.CONFIG_SET, packs.save_request(fields, fields['on'] or [], [to]))

    @pytest.mark.gate  # a boot
    def test_a_click_before_menu_continue_counts(self):
        """A click shown just before a host's menu.continue is the firmware that starts."""
        _, to, _ = self.turned_in_a_request((ids.CONTINUE, b''))
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [to])

    @pytest.mark.gate
    def test_a_hosts_turn_reads_back_in_the_same_pass(self):
        """diag.key's turn, then config.get in the same write: the pick is in the reply."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], *[KNOB2_BACK] * LIBRARY)
        turn = [(ids.KEY, struct.pack('<II', KNOB2_ON, pressed)) for pressed in (1, 0)]
        body = self.replies(self.send(*turn, (ids.CONFIG_GET, struct.pack('<I', 2))))[-1]
        self.assertEqual(P.decode_reply(ids.CONFIG_GET, body, version=2)[1]['base'], self.ids[1])

    def send(self, *frames):
        """The requests in one write, so the menu takes them in one pass; their numbers."""
        data, seqs = b'', []
        for kind, payload in frames:
            self.dev.seq = self.dev.seq % 255 + 1
            seqs.append(self.dev.seq)
            data += P.encode(kind, self.dev.seq, payload)
        self.dev.t.write(data)
        return seqs

    def replies(self, seqs):
        got, deadline = {}, time.monotonic() + bounds.WAIT_S
        while len(got) < len(seqs):
            self.assertLess(time.monotonic(), deadline, got)
            for _, seq, body in self.dev.parser.feed(self.dev.t.read(0.2)):
                if seq in seqs:
                    got[seq] = body
        return [got[seq] for seq in seqs]

    def at_once(self, *frames):
        return [struct.unpack_from('<I', body)[0] for body in self.replies(self.send(*frames))]

    def test_knob2_steps_in_the_pass_the_library_is_read_again(self):
        """On the device, knob 2 on home jumped to the first entry when the host's key came in the pass a save's
        window close read the library again: until the pass's own update, home had no startup firmware to step from.
        Here config.startup's prepare reads the library again, and the key follows it in the same pass."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1], KNOB2_ON, KNOB2_ON)
        startup = self.startup()
        self.assertNotIn(startup, (self.ids[0], self.ids[-1]))
        prepare = struct.pack('<II', 1, 1) + startup.encode() + b'\0'  # the startup it is: nothing else changes
        # a control: one request at a time, the key in a pass of its own
        self.assertEqual(self.dev.call(ids.STARTUP, prepare)[0], ids.S_OK)
        self.press(KNOB2_ON)
        after = self.startup()
        self.press(KNOB2_BACK)
        self.assertEqual(self.startup(), startup)
        # the key in the same pass as the library read again
        turn = [(ids.KEY, struct.pack('<II', KNOB2_ON, pressed)) for pressed in (1, 0)]
        self.assertEqual(self.at_once((ids.STARTUP, prepare), *turn), [ids.S_OK] * 3)
        self.assertEqual(self.startup(), after)


if __name__ == '__main__':
    unittest.main()
