"""xy_forever.device_client's call layer, against a port in memory that answers every request at once."""

import struct
import unittest

from xy_forever import device_client
from xy_forever import usb_proto as P


class AnsweringPort:
    def __init__(self):
        self.out, self.parser = b'', P.Parser()

    def write(self, data):
        for kind, seq, _ in self.parser.feed(data):
            self.out += P.encode(kind | P.REPLY, seq, struct.pack('<I', 0))

    def read(self, _timeout):
        out, self.out = self.out, b''
        return out


class AnswerTest(unittest.TestCase):
    def test_an_answer_is_never_taken_for_an_event(self):
        """These two replies' types are in the events' range (0xD2, 0xD3); 600 requests go through every number twice."""
        for kind in (P.ids.MENU_TUTORIAL, P.ids.BATTERY_GET):
            dev = device_client.Device(AnsweringPort(), on_log=None)
            for _ in range(600):
                self.assertEqual(dev.once(kind, b'', 0.2), (0, b''))
