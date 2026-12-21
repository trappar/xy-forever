"""#314: our own system MMR reads carry the ADSP-BF70x anomaly 19000058 workaround (docs/architecture/code-rules.md):
the helper pads the load with NOPs on both sides and aligns it to 8 bytes, no source reads a system MMR address
any other way, and the build's listing audit catches a read that does. Source and text only; no device access."""

import re
import unittest

from xy_forever.paths import REPO
from xy_forever.smmr_audit import smmr_read_faults

HELPER = REPO / 'target/platform/smmr.hpp'
ADDRESS = r'0x2[0-9a-f]{7}u?\b'  # a system MMR address literal
# The link's SPI and DMA register bases (peer_services.cpp): addresses held in variables.
NAMED = r'(?:s\.)?(?:spi|tx_dma|rx_dma)\b'


def line(address, code, note=''):
    return '%08x:\t00 00 \t%s%s' % (address, code, '\t\t/* %s */' % note if note else '')


class SmmrReadsTest(unittest.TestCase):
    def test_helper_pads_and_aligns_the_load(self):
        text = HELPER.read_text()
        for load in ('%0 = [%1];', '%0 = W [%1] (Z);'):
            self.assertIn('"NOP; NOP; NOP;\\n\\t.p2align 3\\n\\t' + load + '\\n\\tNOP; NOP; NOP;"', text)
        self.assertEqual(text.count('__attribute__((always_inline)) inline uint32_t read'), 2)

    def test_no_source_reads_a_system_mmr_plainly(self):
        plain = re.compile(
            r'(?:word|byte|half)\((?:%s|%s)[^()]*\)(?!\s*=(?!=))' % (ADDRESS, NAMED)  # read, or |= and &=
            + r'|\*\s*(?:reinterpret_cast<[^>]*>\(|XYF_PTR\([^,]*,)\s*'
            + ADDRESS
        )
        found = []
        for path in sorted(REPO.glob('target/*/*.?pp')):
            for number, text in enumerate(path.read_text().splitlines(), 1):
                code = text.split('//')[0]
                if plain.search(code):
                    found.append('%s:%d: %s' % (path.name, number, text.strip()))
        self.assertEqual(found, [])

    def test_listing_audit(self):
        nops = [line(0x1000 + 2 * i, 'NOP;') for i in range(3)]
        padded = nops + [line(0x1008, 'R0 = [P2];')] + [line(0x100A + 2 * i, 'NOP;') for i in range(3)]
        self.assertEqual(smmr_read_faults('\n'.join(['00001000 <f>:'] + padded)), [])
        folded = ['\t...', line(0x1008, 'R0 = W[P2] (Z);'), '\t...']  # objdump folds long NOP runs
        self.assertEqual(smmr_read_faults('\n'.join(['00001000 <f>:'] + folded)), [])
        off = nops + [line(0x1006, 'R0 = [P2];')] + [line(0x1008 + 2 * i, 'NOP;') for i in range(3)]
        self.assertEqual(len(smmr_read_faults('\n'.join(['00001000 <f>:'] + off))), 1)
        address = [line(0x1000, 'P1.H = 0x2007;', 'P1=0x20070000'), line(0x1004, 'P1.L = 0x6080;', 'P1=0x20076080')]
        bare = address + [line(0x1008, 'R1 = 0x0 (X);'), line(0x100A, 'R0 = [P1];')]
        self.assertEqual(len(smmr_read_faults('\n'.join(['00001000 <f>:'] + bare))), 1)
        ram = [line(0x1000, 'P1.H = 0x8807;', 'P1=0x88070000'), line(0x1004, 'P1.L = 0x6080;', 'P1=0x88076080')]
        self.assertEqual(smmr_read_faults('\n'.join(['00001000 <f>:'] + ram + [line(0x1008, 'R0 = [P1];')])), [])
        core = [line(0x1000, 'P1.H = 0x1fc0;', 'P1=0x1fc00000'), line(0x1004, 'P1.L = 0x2104;', 'P1=0x1fc02104')]
        self.assertEqual(smmr_read_faults('\n'.join(['00001000 <f>:'] + core + [line(0x1008, 'R0 = [P1];')])), [])


if __name__ == '__main__':
    unittest.main()
