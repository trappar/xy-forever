"""The start of an installed version without a restart: its failure test build is never the product, and the device script
knows the firmware's numbers, needs the way back, and puts the found build back after a failure."""

import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import start_without_restart as S

from xyf_dev.build import xyf_build as B
from xyf_dev.host import xyf_host as host

SOURCE = (Path(__file__).resolve().parents[1] / 'target/boot/hand_over.hpp').read_text()


def numbers(enum):
    """{name: value} of one of hand_over.hpp's enums."""
    body = re.sub(r'//[^\n]*', '', SOURCE.split('enum %s : U32 {' % enum)[1].split('};')[0])
    return {name.split('=')[0].strip(): i for i, name in enumerate(body.split(','))}


class StartWithoutRestart(unittest.TestCase):
    def test_a_test_mode_never_the_product(self):
        self.assertIn(B.HAND_OVER_FAULTS_MODE, B.MODES)
        self.assertIn(B.HAND_OVER_FAULTS_MODE, host.USB_MODES)
        self.assertNotEqual(B.HAND_OVER_FAULTS_MODE, 'xyf-product')

    def test_every_fault_is_forced_and_expects_its_reason(self):
        faults, reasons = numbers('Fault'), numbers('Reason')
        self.assertEqual(sorted(f for f, _, _ in S.FAULTS), list(range(1, faults['faults'])))
        for name, reason in (('f_a_crc', 'r_crc'), ('f_b_copy', 'r_link'), ('f_a_storage', 'r_storage')):
            self.assertIn((faults[name], reasons[reason]), [s[:2] for s in S.FAULTS])

    def test_how_a_start_came(self):
        self.assertEqual(S.how('12 boot: started without a restart\n'), S.STARTED)
        self.assertEqual(S.how('boot: restarted after the install, reason 05\n'), S.RESTARTED % 5)
        self.assertEqual(S.how('boot: the menu: a restart into the menu\n'), '')

    def test_the_first_failure_ends_the_part_and_the_found_build_goes_back(self):
        calls = []

        def install(test, build, expected, what):
            calls.append((str(build), expected))
            if len(calls) == 3:
                raise S.Failed('the third')

        with (
            tempfile.TemporaryDirectory() as folder,
            mock.patch.object(S, 'checked'),
            mock.patch.object(S.dp.Keepalive, 'stop_running'),
            mock.patch.object(S.Test, 'found', lambda test: 'before'),
            mock.patch.object(S.Test, 'install', install),
            mock.patch.object(S.Test, 'whole', lambda test: ''),
            mock.patch.object(S.Test, 'connect', lambda *_: (mock.Mock(), None)),
            mock.patch('builtins.print'),
        ):
            options = ['updates', '--build', 'one', '--other', 'two', '--builds', 'b', '--out', folder + '/results.txt']
            self.assertEqual(S.main(options), S.dp.EXIT_FAIL)
            self.assertEqual(calls, [('one', None), ('two', S.STARTED), ('one', S.STARTED), ('before', None)])
            self.assertEqual(S.main(['updates', '--restore', *options[1:]]), S.dp.EXIT_PASS)
        self.assertEqual(calls[4:], [('before', None)])


if __name__ == '__main__':
    unittest.main()
