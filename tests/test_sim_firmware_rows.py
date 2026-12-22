"""A full firmware library (16 entries) on the menu: the Firmware page lists every entry (it scrolls), so knob 1
reaches each row, m4 marks each one (and takes the mark away again), knob 1's push and knob 2 pick the last
one, and knob 2 on home's firmware row steps through every entry to the last, also in the pass the library is read
again. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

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

    def picked_and_turned_in_its_save(self):
        """Home, knob 2 on the firmware row: a click, then two more while its save waits on a slow storage. The row the
        three clicks lead to."""
        self.seen = {}
        self.press(*self.home_row('firmware')[:-1])
        at = self.ids.index(self.startup())
        self.sim.set('hold_clock', 1)  # the save waits as long as this test needs, not at the host's pace
        self.sim.set('a_slow_ms', 400)
        turn = 'knob 2 %d' % (2 if at < 8 else -2)
        self.real(turn)
        self.sim.until(lambda: self.sim.status()['rw_open'], 'the save began')
        self.sim.set('a_stall_now', 2000)
        self.sim.advance(500)  # the menu waits now, past the clicks
        for _ in range(2):
            self.real(turn)
            self.sim.advance(60)
        self.assertEqual(len(self.lines('menu: base picked: ')), 1)  # neither taken inside the wait
        return self.ids[at + (3 if at < 8 else -3)]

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

    def test_turned_then_m4_in_a_wait_boots_the_last_one(self):
        """On the device, m4 right after quick clicks could start the firmware picked before them."""
        last = self.picked_and_turned_in_its_save()
        self.real('realkey %d 1' % F.M4, 'realkey %d 0' % F.M4)
        self.sim.advance(60)
        self.assertEqual(self.lines('menu: boots the default '), [])  # nothing starts inside the wait
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.sim.until(lambda: self.lines('menu: boots the default '), 'the boot', 60000)
        self.assertEqual(self.lines('menu: boots the default '), [last])

    def test_turned_in_a_wait_is_saved_once(self):
        """Two clicks while the first one's save waits: that save does not count for them, and they share one of their
        own. PLAY after them does nothing, and leaving home's row keeps them."""
        last = self.picked_and_turned_in_its_save()
        self.real('realkey 51 1', 'realkey 51 0', 'knob 1 2')
        self.sim.advance(60)
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.sim.until(lambda: len(self.lines('menu: base picked: ')) == 2, 'the clicks taken')
        self.assertEqual(self.lines('menu: base picked: ')[-1], last)
        path = self.root / I.CONFIG
        base = lambda: path.exists() and I.native_json.config_read(path.read_bytes())['desired']['base']
        self.sim.until(lambda: base() == last, 'the save', 10000)
        self.sim.settle()
        self.assertEqual(self.lines('menu: boots the default '), [])
        self.assertEqual(self.startup(), last)

    def at_once(self, *frames):
        """The requests in one write, so the menu takes them in one pass; their statuses."""
        data, seqs = b'', []
        for kind, payload in frames:
            self.dev.seq = self.dev.seq % 255 + 1
            seqs.append(self.dev.seq)
            data += P.encode(kind, self.dev.seq, payload)
        self.dev.t.write(data)
        got, deadline = {}, time.monotonic() + bounds.WAIT_S
        while len(got) < len(seqs):
            self.assertLess(time.monotonic(), deadline, got)
            for _, seq, body in self.dev.parser.feed(self.dev.t.read(0.2)):
                if seq in seqs:
                    got[seq] = struct.unpack_from('<I', body)[0]
        return [got[seq] for seq in seqs]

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
