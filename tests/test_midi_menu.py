"""`xyf menu`'s USB MIDI messages (#345, #349, xy_forever/midi_menu.py): the stock OS's greet and reboot commands and
nothing else.

The bytes are derived here from Open-XY's builder/ferret.mjs (etcetc000/open-xy e18bb03e): its SysEx head and its
7-bit packing, checked on ferret's own golden packets (tests/test_ferret.mjs there). Then they are read back the way
the stock OS 1.2.1 reads TE's command framing (8c046ba0): command 3, payload [5], its reboot (8d57ad34)."""

import unittest

from xy_forever import midi_menu as M
from xy_forever import no_device

# ferret.mjs encode(9) and encode(0xac, enablePayload(00..0f)), from its tests/test_ferret.mjs: SYSEX_HEAD
# (00 20 76 21 66), pack7 of a te-serial frame, F7.
FERRET = (
    bytes([240, 0, 32, 118, 33, 102, 32, 2, 33, 2, 9, 2, 24, 0, 247]),
    bytes(
        [240, 0, 32, 118, 33, 102, 40, 2, 33, 26, 44, 22, 25, 74, 119, 115, 109, 25, 75, 113, 110, 29, 110, 79, 117]
        + [106, 17, 67, 121, 102, 61, 21, 71, 125, 98, 58, 39, 53, 0, 0, 247]
    ),
)
# What encode(9) packs: the COBS te-serial frame 21 00 09 00, CRC-8 0x98, then its 00 end.
FRAME_9 = bytes([2, 0x21, 2, 9, 2, 0x98, 0])


def pack7(data):
    """ferret.mjs pack7: per 7 bytes, one byte of their high bits (bit k for byte k), then the 7 low halves."""
    out = bytearray()
    for i in range(0, len(data), 7):
        group = data[i : i + 7]
        out.append(sum((b >> 7) << k for k, b in enumerate(group)))
        out += bytes(b & 0x7F for b in group)
    return bytes(out)


def unpack7(data):
    """The inverse, as the stock OS's 8c046650 unpacks."""
    out = bytearray()
    for i in range(0, len(data), 8):
        high = data[i]
        out += bytes(b | ((high >> k) & 1) << 7 for k, b in enumerate(data[i + 1 : i + 8]))
    return bytes(out)


def stock_command(message):
    """(command, payload) as the stock OS 1.2.1 parses TE's command framing (8c046ba0), else None: F0 00 20 76, any
    product, 0x40, F7 last; flags byte 6 (bit 6 clear: a status byte follows the command), byte 7, the command at 8,
    the payload packed 7-bit after it."""
    if len(message) < 10 or message[:4] != b'\xf0\x00\x20\x76' or message[5] != 0x40 or message[-1] != 0xF7:
        return None
    start = 9 if message[6] & 0x40 else 10
    return message[8], unpack7(message[start:-1])


class MessageTest(unittest.TestCase):
    def test_pack7_is_ferrets(self):
        self.assertEqual(unpack7(FERRET[0][6:-1]), FRAME_9)
        for packet in FERRET:
            self.assertEqual(pack7(unpack7(packet[6:-1])), packet[6:-1])

    def test_the_reboot_request(self):
        head = FERRET[0][:5]  # F0 and ferret's SYSEX_HEAD without its 0x66 (the te-serial stream)
        self.assertEqual(M.REBOOT, head + bytes([0x40, 0x40, 0x00, 0x03]) + pack7(b'\x05') + b'\xf7')
        self.assertEqual(stock_command(M.REBOOT), (3, b'\x05'))
        self.assertTrue(all(b < 0x80 for b in M.REBOOT[1:-1]))  # SysEx data bytes
        self.assertIsNone(stock_command(FERRET[0]))  # ferret's frames are not this framing

    def test_the_greet_comes_first(self):
        """#349: command 1 with no payload (the greet: its flag tells XY Forever to open the menu), then the reboot;
        nothing else is ever sent."""
        head = FERRET[0][:5]
        self.assertEqual(M.GREET, head + bytes([0x40, 0x40, 0x00, 0x01]) + b'\xf7')
        self.assertEqual(stock_command(M.GREET), (1, b''))
        self.assertEqual(M.MESSAGES, (M.GREET, M.REBOOT))
        self.assertEqual([stock_command(m)[0] for m in M.MESSAGES], [1, 3])

    def test_the_port_name(self):
        for name in ('OP-XY', 'OP-XY Midi', 'op xy', 'OPXY', 'OP' + chr(0x2013) + 'XY port'):
            self.assertTrue(M.NAME.search(name), name)
        for name in ('OP-XYZ', 'LOOP-XY', 'XY Forever', 'IAC Driver Bus 1'):
            self.assertFalse(M.NAME.search(name), name)


class Fake:
    def __init__(self, names):
        self.names, self.sent = names, []

    def destinations(self):
        return [(name, i) for i, name in enumerate(self.names)]

    def send(self, endpoint):
        self.sent.append(endpoint)


class RequestTest(unittest.TestCase):
    def test_one_op_xy_port_only(self):
        for names, sent in ((['IAC', 'OP-XY'], [1]), ([], []), (['OP-XY', 'OP-XY 2'], []), (['IAC'], [])):
            lines, midi = [], Fake(names)
            self.assertEqual(M.request(lines.append, midi), bool(sent), names)
            self.assertEqual(midi.sent, sent)
            self.assertEqual(len(lines), 1)

    def test_no_real_midi_in_a_test(self):
        with self.assertRaises(no_device.DeviceRefused):
            M.request()


if __name__ == '__main__':
    unittest.main()
