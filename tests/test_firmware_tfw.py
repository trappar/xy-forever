"""Firmware queue decisions before a transfer. The serial transfer runs in test_sim_package_store."""

import re
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import pytest

from xy_forever import dev_entry, firmware_tfw, recovery, xyf
from xy_forever.common import Refused
from xy_forever.xyf_entry import firmware_document
from xyf_dev.host import xyf_host


class FirmwareTfw(unittest.TestCase):
    def test_header_and_package_kind(self):
        data = bytearray(400)
        data[:4] = bytes.fromhex('babecafe')
        data[8:16] = bytes.fromhex('0100010021000100')
        data[64:69] = bytes.fromhex('beefcafe01')
        assert firmware_tfw.identify(data) == firmware_tfw.Firmware('opxy-1-1-33-1', 'OP-XY 1.1.33+1')
        assert firmware_tfw.identify(data[:200]) is None
        dev = Mock()
        dev.hello_info.proto = '1.48'
        with pytest.raises(Refused, match=r'1\.49'):
            firmware_tfw.add_firmware(dev, data)
        dev.call.assert_not_called()
        data[68] = 2
        with pytest.raises(Refused, match='sound packs'):
            firmware_tfw.firmware(data)

    def test_cli_rejects_pack_before_connecting_and_host_dry_runs(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        tmp_path = Path(tmp.name)
        path = tmp_path / 'a.TFW'
        path.write_bytes(b'bad')
        args = Mock(archive=path, replace=None, yes_write=False, startup=False)
        args.name = None
        connect = Mock()
        assert xyf.add_firmware_zip(args, connect=connect) == 2
        connect.assert_not_called()
        data = bytearray(400)
        data[:4] = bytes.fromhex('babecafe')
        data[8:16] = bytes.fromhex('0100020006000000')
        data[64:69] = bytes.fromhex('beefcafe01')
        path.write_bytes(data)
        with patch('builtins.print') as output:
            assert xyf_host.cmd_library_import(args, connect) == 0
        connect.connect.assert_not_called()
        assert 'DRY RUN: queue OP-XY 1.2.6' in output.call_args.args[0]

    def test_the_original_121_replaces_only_a_damaged_or_changed_entry(self):
        data = bytearray(400)
        data[:4] = bytes.fromhex('babecafe')
        data[8:16] = bytes.fromhex('0100020001000000')
        data[64:69] = bytes.fromhex('beefcafe01')
        entry = firmware_tfw.firmware(data)
        good = {'os.ldr': dev_entry.STOCK_SHA256, 'content.sha256': recovery.LIST_SHA256}
        record = firmware_document('OP-XY', '1.2.1', 'official', b'image')

        def queue(manifest=record, archive=recovery.ARCHIVE_SHA256, **changed):
            hashes = good | changed.get('files', {})
            store = Mock()
            store.dev.hello_info.pre_v1 = False
            listed = {firmware_tfw.package_store.LIBRARY: [(1, 0, b'opxy-121')], firmware_tfw.INBOX: []}
            store.entries = lambda path: listed.get(path, [(0, 1, b'os.ldr')])
            store.read = lambda path, optional: manifest
            store.sha256 = lambda path, size, optional: bytes.fromhex(hashes[path.rsplit('/', 1)[1]])
            with (
                patch.object(firmware_tfw, 'sha256_hex', return_value=archive),
                patch.object(firmware_tfw.host_write, 'put_checked', return_value=(0, True)) as put,
            ):
                outcome = firmware_tfw._queue(store, entry, bytes(data), None, None)
            self.assertEqual(put.called, outcome == 'queued')
            return outcome

        self.assertEqual(queue(), 'already installed')
        for name in good:
            self.assertEqual(queue(files={name: '00' * 32}), 'queued')
        self.assertEqual(queue(manifest=b'{'), 'queued')
        self.assertEqual(queue(archive='00' * 32, files={'os.ldr': '00' * 32}), 'already installed')
        header = (Path(__file__).parents[1] / 'target/menu/usb_menu.hpp').read_text()
        digest = header.split('official_list_sha256[32] = {')[1].split('}')[0]
        self.assertEqual(''.join(re.findall(r'0x(\w\w)', digest)), recovery.LIST_SHA256)
