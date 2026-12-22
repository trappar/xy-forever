"""The key poll holds the packet engine (target/platform/packet_engine.hpp): the stock function can start a companion
update, which hashes and decrypts on it. Read from the built module, as key_ui.cpp has no host build. The boot partition
writer's Hold: the simulator stops without one (host/sim/stock.cpp)."""

import re
import unittest

from conftest import verified_build


class PacketEngineHoldTest(unittest.TestCase):
    def test_the_stock_key_poll_is_only_called_while_held(self):
        text = (verified_build(self) / 'module.asm').read_text()
        call = re.compile(r'\.L = 0x4922;.*(P\d)=0x88a24922 \*/\n(?:(?!CALL|JUMP|RTS).*\n)*?.*(?:CALL|JUMP) \(\1\);')
        found = list(call.finditer(text))
        self.assertEqual(len(found), 1)
        at = found[0]
        before = text[text.rindex('\n\n', 0, at.start()) : at.start()]
        after = text[at.end() : text.index('\n\n', at.end())]
        held = re.search(r'(P\d)=0x[0-9a-f]+ <__ZN3xyf13packet_engine5holdsE>', before)
        self.assertIsNotNone(held)
        change = r'R0 = \[%s\];(?:.*\n)+?.*R0 \+= %s0x1;(?:.*\n)+?.*\[%s\] = R0;'
        self.assertRegex(before, change % (held[1], '', held[1]))
        self.assertRegex(after, change % (held[1], '-', held[1]))
