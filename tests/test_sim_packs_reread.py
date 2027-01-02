"""In the simulator: a sound pack that arrives while the menu reads the packs is listed, whatever the reading had
passed. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import struct
import unittest

import pytest
import test_sim_packs_unread as U
from sim_base import UNAVAILABLE, Driver

from xy_forever import host_write
from xy_forever.usb_proto import ids
from xyf_dev.host import pack_change as packs


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PacksReread(Driver, unittest.TestCase):
    connect = U.PacksUnread.connect
    start, content, known = U.PacksUnread.start, U.PacksUnread.content, U.PacksUnread.known

    def call(self, kind, body=b''):
        self.assertEqual(self.held(lambda: self.dev.call(kind, body))[0], ids.S_OK)

    def change(self, text):
        body = struct.pack('<I', 3) + text.encode() + b'\0'
        self.call(ids.CONFIG_SET, body + hashlib.sha256(body).digest())

    def test_a_pack_sent_while_the_packs_are_read_is_listed(self):
        """An upload ends while the menu reads the inbox, too late for that reading to find the file. The change saved
        for the file asks for a new reading, which must not be lost when the running one ends."""
        self.start()
        self.known()
        self.dev = self.connect(startup_ready=True)
        self.assertEqual(self.taken(lambda: packs.edit(self.dev, 'enable', 'one', timeout=0)[0]), ids.S_OK)
        self.sim.settle()
        data = bytes.fromhex('babecafe') + bytes(60) + bytes.fromhex('beefcafe06') + bytes(443)  # a pack's header
        inbox = self.root / 'xy-forever/inbox'
        inbox.mkdir(exist_ok=True)
        for i in range(20):  # a long reading: each one's header
            (inbox / ('%02d.tfw' % i)).write_bytes(data)
        self.sim.set('hold_clock', 1)
        self.sim.set('a_slow_ms', 5)
        self.call(ids.WRITE_BEGIN, packs.INBOX.encode() + b'/late.tfw\0' + host_write.Upload(data).header)
        self.call(ids.WRITE_DATA, struct.pack('<I', 0) + data)
        self.change('off=+two\n')  # starts the reading
        requests = self.sim.status()['to_a'] + 60  # the folders' about 20, then about 5 for each file in the inbox
        self.until(lambda: self.sim.status()['to_a'] >= requests, 'the middle of the inbox', 5)
        self.call(ids.WRITE_END)
        self.change('packs=+late.tfw\n')
        self.assertEqual(self.content()[-1], '2 on')
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.known('3 on')
