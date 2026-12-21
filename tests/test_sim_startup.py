"""The startup firmware picked over USB (config.startup, #457), as the menu's Firmware page picks it: config.get
reports it at once, config.json's base has it once written, and nothing else changes now (the default, the content,
no job): the next boot does the rest. A firmware marked for deletion is refused, as knob 2 refuses it, with prepare
too (#402). The firmware that ran can be deleted once another is the startup one: the plan switches first, then deletes
it. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import contextlib
import io
import struct
import time
import unittest

import pytest
import test_sim_firmware_delete as F
import test_sim_pack_import as I

from xy_forever import bounds, menu_log, native_json
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host

SLOT = F.SLOT
STOCK = 'opxy-121'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class Startup(I.PackSetup):
    seeded = F.FirmwareDelete.seeded

    def pick(self, entry, prepare=0):
        return self.dev.call(ids.STARTUP, struct.pack('<II', 1, prepare) + entry.encode() + b'\0')[0]

    def written(self, want):
        """config.json's base, once the device wrote it (its quiet moment)."""
        path = self.root / I.CONFIG
        deadline = time.monotonic() + bounds.WAIT_S
        while True:
            view = native_json.config_text(path.read_bytes()).decode() if path.exists() else ''
            base = dict(line.split('=', 1) for line in view.splitlines() if '=' in line).get('base')
            if base == want:
                return
            self.assertLess(time.monotonic(), deadline, (base, want))
            self.sim.advance(100)

    def untouched(self):
        """What a pick must leave as it is: the default's state slots and /yaffs2/content/."""
        files = sorted(self.root.glob('xy-forever/state-*.json')) + sorted((self.root / 'content').rglob('*'))
        return {p.relative_to(self.root).as_posix(): p.read_bytes() if p.is_file() else None for p in files}

    def test_saved_only_and_a_marked_firmware_refused(self):
        before = self.untouched()
        out = io.StringIO()
        with contextlib.redirect_stdout(out):  # xyf-host startup, as a developer picks it
            self.assertEqual(xyf_host.main(['--sim', self.sim.address, 'startup', SLOT]), 0)
        self.assertIn('startup: ok (%s starts the next time the OP-XY starts)' % SLOT, out.getvalue())
        self.dev = self.connect()  # the tool's own connection took the simulator's
        self.assertEqual(packs.saved(self.dev)[1]['base'], SLOT)  # at once
        self.written(SLOT)
        self.assertEqual(self.untouched(), before)
        self.assertEqual(
            [line for line in menu_log.live(self.dev)[3] if 'content switch' in line], []
        )  # its write only
        self.assertEqual(self.pick(STOCK), ids.S_OK)  # back
        self.written(STOCK)
        # marked for deletion: refused, as knob 2 refuses it; an id no entry has: not found
        self.assertEqual(self.change('delete', SLOT), ids.S_OK)
        marked = self.untouched()
        for prepare in (0, 1):  # #402: prepared too, before anything is written
            self.assertEqual(self.pick(SLOT, prepare), ids.S_STATE)
            self.assertEqual(self.pick('conformance-missing', prepare), ids.S_NOT_FOUND)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)
        self.assertEqual(self.untouched(), marked)

    def test_a_startup_firmware_that_cannot_boot_is_named(self):
        """A plain power-on whose startup firmware fails its check opens the menu, and its line names the firmware as
        the menu does (its name and version), never by its library id."""
        image = self.root / 'xy-forever/firmware' / STOCK / 'os.ldr'
        data = bytearray(image.read_bytes())
        data[-1] ^= 0xFF  # its size stays, its CRC no longer matches its manifest
        image.write_bytes(bytes(data))
        self.dev.t.close()
        self.sim.control('power plain')
        self.sim.wait_listening(30.0)
        marker = 'menu (home): Startup '
        lines = lambda: [
            line.split(marker, 1)[1]
            for line in self.log_path.read_text(errors='replace').splitlines()
            if marker in line
        ]
        self.sim.until(lines, 'the menu line', 5000)
        # the simulator's seed names the entry "OP-XY 1.2.1" (a device's: "OP-XY"), then its version
        self.assertEqual(lines()[-1], 'OP-XY 1.2.1 1.2.1: size/CRC differ from manifest.json')


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class RanDeleted(I.PackSetup):
    """Development A is the default (it ran last); OP-XY 1.2.1 is picked and A marked for deletion."""

    pick, written = Startup.pick, Startup.written

    def seeded(self):
        F.FirmwareDelete.seeded(self)
        (self.root / 'xy-forever/state-a.json').write_bytes(sim.slot_text(SLOT, 1))

    @pytest.mark.gate  # a boot
    def test_the_firmware_that_ran_is_deleted_after_the_switch(self):
        """The plan saves 1.2.1 as the default first (its content is in place already: no install step), then deletes A
        and frees its space, and the OS starts."""
        self.assertEqual(self.pick(STOCK), ids.S_OK)
        self.written(STOCK)
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        self.assertEqual(
            self.boot(),
            [(1, 3, 'Saving settings'), (2, 3, 'Deleting Development A'), (3, 3, 'Freeing space')],
        )
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertFalse(self.blob.exists())
        self.assertEqual(self.saved()[1], None)
        self.assertEqual(packs.saved(self.dev)[1]['base'], STOCK)
