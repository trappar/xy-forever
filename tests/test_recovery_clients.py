"""Independent client checks and stock package pins. No device or network."""

import hashlib
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import pytest

from xy_forever import package_store, recovery, xyf
from xy_forever.common import Refused
from xy_forever.usb_proto import ids
from xyf_dev import paths
from xyf_dev.host import library_add, xyf_host


class RecoveryClients(unittest.TestCase):
    def test_whole_file_pin_matches_original_and_web_client(self):
        client = paths.REPO / 'clients/ts/src/firmware.ts'
        assert recovery.ARCHIVE_SHA256 in client.read_text()
        package = paths.FIRMWARE / 'official/opxy_firmware_1_2_1.tfw'
        if not package.is_file():
            pytest.skip('no private 1.2.1 package')
        assert recovery.source(package.read_bytes()) == recovery.ARCHIVE

    def test_wrong_or_declined_file_sends_nothing(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        tmp_path = Path(tmp.name)
        path = tmp_path / 'firmware.tfw'
        path.write_bytes(b'wrong OS')
        request = Mock(file=path, yes_write=True)
        session = Mock()
        assert xyf.stock_recovery(request, connect=session.connect) == 2
        assert xyf_host.cmd_recovery(request, session) == 2
        assert xyf_host.cmd_library_import(Mock(archive=tmp_path / 'missing.tfw'), session) == 2
        request.yes_write = False
        request.file = None
        assert xyf_host.cmd_recovery(request, session) == 0
        session.connect.assert_not_called()

    def test_verified_subsets_and_retry(self):
        for os, content in [(0, 0), (0, 1), (1, 0), (1, 1)]:
            dev = Mock()
            dev.hello_info.pre_v1 = False
            dev.call.side_effect = [
                (0, struct.pack('<5I', 7, 0, 0, 0, 839)),
                (0, struct.pack('<5I', 0, 1, os, content, 839)),
            ]
            wait = Mock(return_value={'phase': recovery.device_jobs.DONE})
            with patch.object(recovery.device_jobs, 'wait', wait):
                assert recovery.check(dev) == (bool(os), bool(content))
            assert wait.call_args.args == (dev, 7)
            assert [call.args for call in dev.call.call_args_list] == [
                (ids.RECOVERY, struct.pack('<I', mode)) for mode in (1, 0)
            ]

    def test_protection_and_old_device(self):
        dev = Mock()
        dev.hello_info.pre_v1 = False
        dev.hello_info.answers.return_value = True
        args = Mock(command='library-remove', id='opxy-121')
        assert library_add.write(dev, args, []) == 2
        dev.hello_info.answers.return_value = False
        with pytest.raises(Refused, match='update XY Forever'):
            recovery.check(dev)
        dev.call.assert_not_called()

    def test_collector_preserves_independent_recovery_sources(self):
        session = package_store.Session(None)
        session.entries = lambda _: []
        data = package_store.list_text({'op1_factory.json': b'original'})
        session.read = lambda path, optional: data if path.endswith('/recovery/content.sha256') else None
        assert session.references() == {hashlib.sha256(b'original').hexdigest()}
