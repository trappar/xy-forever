"""What the unlisted dev command diag.mtp (0x61) answers to a request none of its ops takes
(target/usb/unlisted_op.hpp): no op is an unlisted type, unsupported (hello/unlisted-types).
The status itself: tests/native/unlisted_op_test.cpp."""

import re
import unittest
from pathlib import Path

from xyf_dev.build.build_modules import target_file

ROOT = Path(__file__).resolve().parents[1]


def handler(name):
    text = target_file(ROOT, name[0]).read_text()
    return re.search(
        r'\nvoid %s\(uint8_t seq, const uint8_t\* payload, U32 length\) \{(.*?)\n\}' % name[1], text, re.S
    ).group(1)


class UnlistedOpTest(unittest.TestCase):
    def test_the_handler_answers_through_it(self):
        # The handler's last op is the highest op it takes; the fallback passes exactly that.
        body = handler(('usb_menu_mtp_session.cpp', 'mtp_tunnel'))
        last = max(int(n) for n in re.findall(r'\bop == (\d+) && length', body))
        self.assertIn('code = xyf::unlisted_op::status(payload, length, %d);' % last, body)
        code = '\n'.join(line.split('//')[0] for line in body.splitlines())
        self.assertNotIn('s_unsupported', code)
        service = (ROOT / 'target/menu/usb_menu_internal.hpp').read_text()
        self.assertIn('\n#include "usb/unlisted_op.hpp"', service)


if __name__ == '__main__':
    unittest.main()
