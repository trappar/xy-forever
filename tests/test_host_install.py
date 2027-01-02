"""xyf-host install and write-stock-os: when they say to run them again before any restart."""

import contextlib
import io
import types
import unittest
from unittest import mock

from xy_forever import usb_proto_ids as ids
from xyf_dev.host import xyf_host


class HostInstall(unittest.TestCase):
    def test_again_only_after_the_whole_image_was_written_and_its_check_failed(self):
        data = b'image' * 100
        cases = (
            (ids.S_INSTALL, len(data), True),
            (ids.S_INSTALL, 0, False),  # refused before the old version was gone
            (ids.S_INSTALL, 1, False),  # an older menu's raw select error: nothing written
            (ids.S_IMAGE, 0, False),
            (ids.S_REFUSED, 0, False),
            (0, len(data), False),
        )
        for code, written, late in cases:
            with self.subTest(code=code, written=written):
                answer = lambda _, reply=(code, written, 0, 0): reply
                dev = types.SimpleNamespace(stage=lambda *_: 0, install=answer, uninstall=answer, progress=[])
                session = types.SimpleNamespace(connect=lambda dev=dev: (dev, None))
                out = io.StringIO()
                with (
                    mock.patch.object(xyf_host, 'load_build', return_value=(data, [])),
                    mock.patch.object(xyf_host, 'load_stock', return_value=(data, [])),
                    contextlib.redirect_stdout(out),
                ):
                    args = types.SimpleNamespace(writes_bluetooth=False, build='build', yes_install=True)
                    self.assertEqual(xyf_host.cmd_install(args, session), code)
                    args = types.SimpleNamespace(stock_os_ldr='os.ldr', yes_write=True)
                    self.assertEqual(xyf_host.cmd_write_stock_os(args, session), code)
                self.assertEqual("Don't restart the OP-XY. Run the install again." in out.getvalue(), late)
                self.assertEqual("Don't restart the OP-XY. Run write-stock-os again." in out.getvalue(), late)
                self.assertEqual('needs Bluetooth 1.0.1' in out.getvalue(), code == ids.S_REFUSED)
