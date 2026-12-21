"""Boots next picked over USB (config.boots_next, #457), as the menu's Firmware page picks it with knob 2: config.get
reports it at once, config.json's base has it once written, and nothing else changes now (the default, the content,
no job): the next boot does the rest. A firmware marked for deletion is refused, as knob 2 refuses it, with prepare
too (#402). Needs clang++
and the private stock 1.2.1 images (skipped without them). No device access."""

import contextlib
import io
import struct
import time
import unittest

import pytest
import test_sim_firmware_delete as F
import test_sim_pack_import as I

from xy_forever import bounds, menu_log, native_json, xyf_host
from xy_forever import pack_change as packs
from xy_forever.usb_proto import ids

SLOT = F.SLOT
STOCK = 'opxy-121'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class BootsNext(I.PackSetup):
    seeded = F.FirmwareDelete.seeded

    def pick(self, entry, prepare=0):
        return self.dev.call(ids.BOOTS_NEXT, struct.pack('<II', 1, prepare) + entry.encode() + b'\0')[0]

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
        with contextlib.redirect_stdout(out):  # xyf-host boots-next, as a developer picks it
            self.assertEqual(xyf_host.main(['--sim', self.sim.address, 'boots-next', SLOT]), 0)
        self.assertIn('boots next: ok (%s starts the next time the OP-XY starts)' % SLOT, out.getvalue())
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
