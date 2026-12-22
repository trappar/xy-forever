"""Firmware queue decisions before a transfer. The serial transfer runs in test_sim_package_store."""

from unittest.mock import Mock

import pytest

from xy_forever import firmware_tfw, xyf
from xy_forever.common import Refused
from xyf_dev.host import xyf_host


def test_header_and_package_kind():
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


def test_cli_rejects_pack_before_connecting_and_host_dry_runs(tmp_path, capsys):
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
    assert xyf_host.cmd_library_import(args, connect) == 0
    connect.connect.assert_not_called()
    assert 'DRY RUN: queue OP-XY 1.2.6' in capsys.readouterr().out
