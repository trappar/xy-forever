"""Replay both processors with semantic stock storage requests, without I/O."""

import struct
import unittest
import zlib
from pathlib import Path

import pytest
import xyf_hosttest
from source_text import unit_text

OK, WAITING, ARGUMENT, CAPACITY, PROTOCOL, IDENTITY, STOPPED = range(7)
_, WAITING_PHASE, SELECT, METADATA, DATA, ADMIT, RESTORE, _, READY = range(9)


@pytest.mark.gate
class PeerBootTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = xyf_hosttest.module('peer_boot')

    def new(self, kind):
        return getattr(self.lib, kind.capitalize())()

    def setup_pair(self, image, capacity=None):
        self.source = bytearray(image)
        self.destination = bytearray(capacity if capacity is not None else ((len(image) >> 9) + 1) * 512)
        server = self.new('server')
        client = self.new('client')
        server.begin()
        self.assertEqual(server.freeze(self.source, len(image), zlib.crc32(image)), OK)
        self.assertEqual(client.init(self.destination, len(self.destination)), OK)
        return server, client

    def request(self, client):
        status, *request = client.request()
        self.assertEqual(status, OK)
        return tuple(request)

    def serve(self, server, request, capacity=65536):
        status, size, guard = server.process(*request, capacity)
        self.assertEqual(guard[:16], b'\xa5' * 16)
        self.assertEqual(guard[16 + capacity :], b'\xa5' * 16)
        if status:
            self.assertEqual(size, 0)
            self.assertEqual(guard[16 : 16 + capacity], b'\xa5' * capacity)
        return status, guard[16 : 16 + size]

    def step(self, server, client):
        if client.phase() == ADMIT:
            self.assertEqual(client.admit(client.digest()), OK)
        request = self.request(client)
        status, data = self.serve(server, request)
        self.assertEqual(status, OK)
        self.assertEqual(client.accept(0, bytes(data)), OK)
        return request, data

    def advance(self, server, client, phase):
        while client.phase() != phase:
            if phase == RESTORE and client.phase() == ADMIT:
                self.assertEqual(client.admit(client.digest()), OK)
                continue
            self.step(server, client)

    def test_default_and_preselection_do_not_boot(self):
        server = self.new('server')
        client = self.new('client')
        self.assertEqual(self.serve(server, (7, 0, 0))[0], STOPPED)
        self.assertEqual(client.accept(0, None), STOPPED)
        self.assertFalse(client.ready())
        server.begin()
        for req in ((0x18, 1, 0), (0x11, 0, 0), (7, 0, 0)):
            self.assertEqual(self.serve(server, req)[0], WAITING)
            self.assertFalse(server.ready())

    def test_boundary_transfers_preserve_same_image_and_stock_padding(self):
        for size in (1, 511, 512, 513, 65535, 65536, 65537):
            with self.subTest(size=size):
                image = bytes((i * 17 + 31) & 255 for i in range(size))
                server, client = self.setup_pair(image)
                operations = []
                while not client.ready():
                    req, data = self.step(server, client)
                    operations.append(req)
                    if req[0] == 0x11:
                        self.assertEqual(struct.unpack_from('<III', data), (3, size, zlib.crc32(image)))
                        self.assertEqual(data[12:16], b'\x01\x00\x00\x00')
                        self.assertEqual(data[16:28], b'CLPEER01\x01\x00\x00\x00')
                        self.assertEqual(data[28:60], bytes(32))
                self.assertTrue(server.ready())
                self.assertEqual(operations[:2], [(0x18, 1, 0), (0x11, 0, 0)])
                self.assertEqual(operations[-2:], [(0x18, 0, 0), (7, 0, 0)])
                self.assertEqual(bytes(self.destination[:size]), image)
                self.assertEqual(bytes(self.destination[size:]), bytes(len(self.destination) - size))
                self.assertEqual(client.image_size(), size)
                self.assertEqual(client.digest(), bytes(32))

    def test_full_eight_mib_limit_still_reserves_extra_sector(self):
        server, client = self.setup_pair(bytes(8 * 1024 * 1024))
        self.advance(server, client, ADMIT)
        self.assertEqual(client.image_size(), 8 * 1024 * 1024)
        self.assertEqual(len(self.destination), 8 * 1024 * 1024 + 512)
        self.advance(server, client, READY)
        self.assertTrue(server.ready())

    def test_no_release_before_complete_read_and_restore(self):
        for phase in (SELECT, METADATA, DATA, ADMIT, RESTORE):
            server, client = self.setup_pair(bytes(70000))
            self.advance(server, client, phase)
            self.assertEqual(self.serve(server, (7, 0, 0))[0], PROTOCOL)
            self.assertFalse(server.ready())

    def test_peer_requires_separate_ldr_admission_before_release(self):
        server, client = self.setup_pair(bytes(513))
        self.advance(server, client, ADMIT)
        self.assertEqual(client.request()[0], WAITING)
        self.assertEqual(client.admit(b'\1' * 32), IDENTITY)  # not the metadata's digest
        self.assertFalse(server.ready())

    def test_each_copy_is_crc_checked_once(self):
        """The owner serves the CRC it was given and checks nothing again at restore; the client's admit neither
        (both check their boot copy at hand-off)."""
        image = bytes((i * 7 + 3) & 0xFF for i in range(70000))
        server, client = self.setup_pair(image)
        self.advance(server, client, ADMIT)
        self.assertEqual(client.crc(), zlib.crc32(image))
        self.destination[300] ^= 0x80
        self.source[300] ^= 0x80
        self.advance(server, client, READY)
        self.assertTrue(server.ready())

    def test_corrupt_image_never_releases_owner(self):
        server, client = self.setup_pair(bytes(65537))
        self.advance(server, client, DATA)
        request = self.request(client)
        status, data = self.serve(server, request)
        corrupt = bytearray(data)
        corrupt[42] ^= 1
        self.assertEqual(client.accept(0, bytes(corrupt)), OK)
        _, data = self.serve(server, self.request(client))
        self.assertEqual(client.accept(0, bytes(data)), IDENTITY)
        self.assertFalse(client.ready())
        self.assertFalse(server.ready())

    def test_wrong_extension_and_oversized_metadata_stop_client(self):
        for offset, value in ((0, 2), (12, 0), (13, 1), (16, 0), (24, 2), (60, 1)):
            server, client = self.setup_pair(bytes(1000))
            self.step(server, client)
            _, data = self.serve(server, self.request(client))
            bad = bytearray(data)
            bad[offset] = value
            self.assertNotEqual(client.accept(0, bytes(bad)), OK)
            self.assertFalse(client.ready())
        server, client = self.setup_pair(bytes(512), capacity=512)
        self.step(server, client)
        _, data = self.serve(server, self.request(client))
        self.assertEqual(client.accept(0, bytes(data)), CAPACITY)

    def test_capacity_failure_does_not_advance_server(self):
        server, client = self.setup_pair(bytes(1000))
        self.step(server, client)
        self.assertEqual(self.serve(server, self.request(client), 511)[0], CAPACITY)
        self.assertEqual(server.phase(), METADATA)
        self.step(server, client)
        self.assertEqual(self.serve(server, self.request(client), 1023)[0], CAPACITY)
        self.step(server, client)
        self.advance(server, client, READY)

    def test_repeated_sector_requests_and_select_are_idempotent(self):
        server, client = self.setup_pair(bytes(70000))
        req, data = self.step(server, client)
        self.assertEqual(self.serve(server, req), (OK, data))
        req, data = self.step(server, client)
        self.assertEqual(self.serve(server, req), (OK, data))
        req, data = self.step(server, client)
        self.assertEqual(self.serve(server, req), (OK, data))
        self.advance(server, client, READY)

    def test_unknown_write_out_of_order_and_oversized_requests_stop(self):
        for request in ((0x13, 1, 1), (0x12, 2, 1), (0x12, 1, 129), (0x12, 0, 1), (0x18, 2, 0)):
            server, client = self.setup_pair(bytes(70000))
            self.advance(server, client, DATA)
            self.assertEqual(self.serve(server, request)[0], PROTOCOL)
            self.assertFalse(server.ready())

    def test_device_error_length_error_and_padding_stop_client(self):
        server, client = self.setup_pair(bytes(513))
        self.assertEqual(client.accept(1, None), PROTOCOL)
        server, client = self.setup_pair(bytes(513))
        self.assertEqual(client.accept(0, b'x'), PROTOCOL)
        server, client = self.setup_pair(bytes(513))
        self.advance(server, client, DATA)
        _, data = self.serve(server, self.request(client))
        bad = bytearray(data)
        bad[-1] = 1
        self.assertEqual(client.accept(0, bytes(bad)), PROTOCOL)

    def test_small_blob_needs_a_sector(self):
        """A CheckStatus blob (52 bytes) needs a whole-sector destination (a smaller one failed on the device)."""
        image = bytes(range(52))
        for capacity in (0x100, 511):
            self.source = bytearray(image)
            self.destination = bytearray(capacity)
            client = self.new('client')
            self.assertNotEqual(client.init(self.destination, capacity), OK)
        root = Path(__file__).resolve().parents[1]
        hdr = (root / 'target/boot/boot.hpp').read_text()
        import re

        cap = int(re.search(r'b_status_capacity = (0x[0-9a-f]+)u', hdr).group(1), 16)
        base = int(re.search(r'b_status_buffer = (0x[0-9a-f]+)u', hdr).group(1), 16)
        self.assertGreaterEqual(cap, 512)
        self.assertLessEqual(base + cap, 0x8B820000)  # below b's staging
        server, client = self.setup_pair(image, capacity=cap)
        steps = 0
        while not client.ready() and steps < 20:
            self.step(server, client)
            steps += 1
        self.assertTrue(client.ready())
        self.assertEqual(bytes(self.destination[:52]), image)
        fb = unit_text(root / 'target/boot/file_boot.cpp')
        self.assertIn('session.transfer(status, xyf_boot::b_status_capacity, true)', fb)


if __name__ == '__main__':
    unittest.main()
