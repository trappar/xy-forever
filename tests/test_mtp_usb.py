"""Our MTP function driver (target/mtp_usb.*) against a host model of the stock USB stack."""

import subprocess
import unittest
from pathlib import Path

import pytest
import xyf_hosttest
from source_text import usb_menu_text

ROOT = Path(__file__).resolve().parents[1]


@pytest.mark.gate
class MtpUsbTest(unittest.TestCase):
    def test_driver_against_stack_model(self):
        # Composite: descriptors (EF/02/01, IAD, CDC extras, one FIFO per endpoint number), 1 MiB to a
        # handler with bounded passes, the responder over the driver, EP0 class requests by interface (CDC
        # line coding, control lines, break; MTP), the serial ring with held urbs (flow control), serial writes
        # (one in flight, ZLP), deconfigure / bus reset / suspend mid-transfer, opens on a stack that keeps urbs past
        # a reset (the strangers go), leave with a held urb; twice.
        binary = xyf_hosttest.program('mtp_usb')
        result = subprocess.run([str(binary)], check=True, capture_output=True, text=True)
        self.assertRegex(result.stdout, r'[1-9][0-9]* checks passed')
        # The model fires the USB interrupt (which mallocs) inside any unmasked heap call: it must fail.
        bad = subprocess.run([str(binary), 'unmasked-free'], capture_output=True, text=True)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn('failed', bad.stderr)

    def test_stock_binding_matches_allowlist(self):
        import re

        from xyf_dev.build import xyf_build as B

        text = (ROOT / 'target/usb/mtp_usb_stock.cpp').read_text()
        called = set(re.findall(r'stock<0x([0-9a-f]{8})u', text))
        self.assertEqual(called, B.MTP_USB_CALLS | B.MTP_USB_KICK_CALLS | {'88a35044', '88a34fec'})
        # The kick calls are the two the kick wrappers make.
        kick = text[text.index('void kick(Endpoint* e)') : text.index('bool rx_parked(U32 n)')]
        self.assertEqual(set(re.findall(r'stock<0x([0-9a-f]{8})u', kick)), B.MTP_USB_KICK_CALLS)
        self.assertTrue(B.FORBIDDEN_TARGETS.isdisjoint(B.MTP_USB_CALLS))
        self.assertFalse(any(a.startswith('889f') for a in B.MTP_USB_CALLS))  # no storage client

    def test_rx_service_guard_before_stock_call(self):
        # 88a0ba08 takes the EP0 path for 0: the wrapper refuses anything but bulk OUT before calling it.
        import re

        text = (ROOT / 'target/usb/mtp_usb_stock.cpp').read_text()
        body = re.search(r'void kick_rx\(U32 n\) \{(.*?)\n\}', text, re.S).group(1)
        self.assertLess(body.index('if (!rx_service_allowed(n)) return;'), body.index('stock<0x88a0ba08u'))
        self.assertIn(
            'return ep_number == (kBulkOut & 0x0fu) || ep_number == (kSerialOut & 0x0fu);',
            (ROOT / 'target/usb/mtp_usb.hpp').read_text(),
        )


class MtpUsbBuildGateTest(unittest.TestCase):
    def setUp(self):
        from xyf_dev.build import xyf_build as B

        self.B = B

    def test_no_calls_no_gate(self):
        self.assertEqual(self.B.check_mtp_usb(None, 'xyf-product', {'88a35044'}), set())

    def test_refused_outside_the_mtp_usb_modes(self):  # 188: the product is one of them
        for mode in ('xyf-mtp', None):
            with self.assertRaises(SystemExit if self._exits() else Exception):
                self.B.check_mtp_usb(None, mode, {'88a092ee'})

    def test_kick_calls_refused_outside_the_mtp_usb_modes(self):
        # The kicks: MTP only, in the device builds.
        for mode in [m for m in self.B.MODES if m not in self.B.MTP_USB_MODES] + ['xyf-mtp']:
            for call in sorted(self.B.MTP_USB_KICK_CALLS):
                with self.assertRaises(SystemExit if self._exits() else Exception, msg=(mode, call)):
                    self.B.check_mtp_usb(None, mode, {call})

    def test_product_admits_kicks_with_its_spans(self):
        from xyf_dev.paths import STOCK_121

        boot = STOCK_121 / 'bootloader.ldr'
        if not boot.exists():
            self.skipTest('private bootloader absent')
        allowed = self.B.check_mtp_usb(boot.read_bytes(), 'xyf-product', {'88a092ee', '88a0ba08', '88a094aa'})
        self.assertEqual(allowed, self.B.MTP_USB_CALLS | self.B.MTP_USB_KICK_CALLS)
        self.assertTrue(self.B.FORBIDDEN_TARGETS.isdisjoint(allowed))

    def test_ids_are_the_stock_pair(self):  # the composite reuses the stock pair
        self.assertEqual(self.B.mtp_usb_ids(), self.B.MTP_USB_IDS)
        self.assertEqual(self.B.MTP_USB_IDS, (0x2367, 0x0021))
        self.assertNotEqual(self.B.mtp_usb_pid(), 0)

    def test_composite_started_once(self):
        # Composite: register, start(0x200), never a stop or a start inside the boot but the leave
        # (stop(0): GP timer 7 kept) before a restart or a boot.
        import re

        stock = (ROOT / 'target/usb/mtp_usb_stock.cpp').read_text()
        self.assertIn('void stop(U32) { stock<0x88a34fecu, void>(U32(kStopKeepTimer)); }', stock)
        self.assertIn('void start(U32 flags) { stock<0x88a35044u, void>(flags); }', stock)
        header = (ROOT / 'target/usb/mtp_usb.hpp').read_text()
        self.assertIn('kCompositeFlags = 0x200,', header)
        driver = (ROOT / 'target/usb/mtp_usb.cpp').read_text()
        begin = re.search(r'bool begin\(const Port& port, const Handler& handler\) \{(.*?)\n\}', driver, re.S).group(1)
        self.assertNotIn('stop(', begin)
        self.assertEqual(re.findall(r'port\.start\((\w+)\)', driver), ['kCompositeFlags'])
        self.assertEqual(len(re.findall(r'port\.stop\(kStopKeepTimer\)', driver)), 1)
        self.assertLess(begin.index('register_driver'), begin.index('port.start(kCompositeFlags)'))
        service = usb_menu_text()
        self.assertNotIn('start_serial', service)
        boot = re.search(r'void usb_begin\(\) \{(.*?)\n\}', service, re.S).group(1)
        order = [
            'probe_spans()',
            'mu::begin(mu::stock_port(), mtp_handler)',
            'composite_on = 1',
            'usb_start()',
        ]
        self.assertEqual([boot.index(x) for x in order], sorted(boot.index(x) for x in order))
        # The product's serial path is the stock one: every composite branch sits under XYF_MTP_USB.
        start = service.index('void menu_start_usb() {')
        self.assertIn('#if defined(XYF_MTP_USB)\n    usb_deferred = 1;', service[start : start + 800])

    def test_config_record_is_the_stock_size(self):
        # the stock config record is 0x18 (n_iads at +0x10, IAD array at +0x14); ours ends in two zeros.
        header = (ROOT / 'target/usb/mtp_usb.hpp').read_text()
        self.assertIn('uint32_t n_iads;\n    const struct Iad* iads;\n};', header)
        self.assertIn('sizeof(ConfigDesc) == 0x18', header)
        self.assertIn(
            'const ConfigDesc kConfig = {kName, 0xc0, 50, 0, 3, kIfaces, 1, kIads};',
            (ROOT / 'target/usb/mtp_usb.cpp').read_text(),
        )
        self.assertIn(
            'static_assert(sizeof(Iad) == 0xc && __builtin_offsetof(Iad, first) == 7 && sizeof(CdcExtra) == 0x3c',
            header,
        )

    def test_start_does_not_repeat_identity(self):
        import re

        service = usb_menu_text()
        start = re.search(r'void usb_begin\(\) \{(.*?)\n\}', service, re.S).group(1)
        spans = re.search(r'bool probe_spans\(\) \{(.*?)\n\}', service, re.S).group(1)
        code = '\n'.join(line.split('//')[0] for line in (start + spans).splitlines())
        self.assertNotIn('identity(', code)  # no check is re-run by name: the gate scans
        self.assertIn('gate::passes<crc_at>(menu_usb == 2u && !usb_off, engine, driver)', spans)
        self.assertIn('{xyf::mtp_spans::table, xyf::mtp_spans::count}', spans)
        self.assertIn('{xyf::mtp_usb_spans::table, xyf::mtp_usb_spans::count}', spans)
        self.assertLess(start.index('if (probe_spans())'), start.index('mu::begin('))
        # menu_start_usb still runs identity() at menu start.
        self.assertIn('usb_off = identity() ? 1u : file_client::identity() ? 2u : 0u;', service)
        include = service.index('#include "usb/mtp_usb_gate.hpp"')
        self.assertLess(service.rindex('#if defined(XYF_MTP_USB)', 0, include), include)
        self.assertGreater(service.index('#endif', include), include)

    def test_tx_start_span_in_its_own_set(self):
        # The product's run-time engine check reads mtp_spans.hpp: the TX start span lives only in the
        # driver's set, which only the composite's sources include.
        self.assertIn(self.B.MTP_USB_TX_START_SPAN, [(a, n) for a, n, _ in self.B.mtp_usb_spans()])
        self.assertNotIn(self.B.MTP_USB_TX_START_SPAN, [(a, n) for a, n, _ in self.B.mtp_spans()])
        spans = self.B.mtp_spans() + self.B.mtp_usb_spans()
        self.assertTrue(all(any(a <= int(c, 16) < a + n for a, n, _ in spans) for c in self.B.MTP_USB_CALLS))
        for path in (ROOT / 'target').glob('*/*.?pp'):  # host tests (*_test.cpp) are no build source
            if '#include "spans/mtp_usb_spans.hpp"' in path.read_text() and not path.name.endswith('_test.cpp'):
                self.assertIn('defined(XYF_MTP_USB)', path.read_text(), path.name)

    def test_mtp_spans_match_bootloader(self):
        from xyf_dev.paths import STOCK_121

        boot = STOCK_121 / 'bootloader.ldr'
        if not boot.exists():
            self.skipTest('private bootloader absent')
        spans = self.B.mtp_spans() + self.B.mtp_usb_spans()
        self.B.check_spans(boot.read_bytes(), spans, 'MTP USB', self.B.MTP_USB_CALLS, spans)

    def _exits(self):
        try:
            self.B.require(False, 'probe')
        except SystemExit:
            return True
        except Exception:
            return False
        return False


if __name__ == '__main__':
    unittest.main()
