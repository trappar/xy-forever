"""scripts/device/uninstall_rehearsal.py: it never starts an uninstall on a build other than the rehearsal's."""

import argparse
import unittest
from unittest.mock import patch

import uninstall_rehearsal as ur


class RefusalTest(unittest.TestCase):
    def test_the_product_is_refused_before_any_request(self):
        sent = []

        class Dev:
            def call(self, *args, **kwargs):
                sent.append(args)
                return 0, b''

        hello = 'XYF1;service=usb;role=b;proto=1;version=0.2.0;mode=product'
        with patch.object(ur.device_client, 'connect', lambda timeout: (Dev(), 'port', hello)):
            with self.assertRaisesRegex(ur.Failed, 'mode=product, not the rehearsal build'):
                ur.Rehearsal(argparse.Namespace(timeout=1)).preflight()
        self.assertEqual(sent, [])

    def test_a_running_job_is_refused(self):
        job = dict(phase=5, detail='presets/a')
        hello = 'XYF1;service=usb;role=b;proto=1;version=0.2.0;mode=%s' % ur.MODE
        with (
            patch.object(ur.device_client, 'connect', lambda timeout: (None, 'port', hello)),
            patch.object(ur.device_jobs, 'job_status', lambda dev: (0, job)),
        ):
            with self.assertRaisesRegex(ur.Failed, r'a job is running \(presets/a\)'):
                ur.Rehearsal(argparse.Namespace(timeout=1)).preflight()
