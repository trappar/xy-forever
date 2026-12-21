"""`xyf menu`'s USB MIDI messages (#345, #349, clients/python/src/xy_forever/midi_menu.py): the stock OS's greet and reboot commands and
nothing else.

The bytes are derived here from Open-XY's builder/ferret.mjs (etcetc000/open-xy e18bb03e): its SysEx head and its
7-bit packing, checked on ferret's own golden packets (tests/test_ferret.mjs there). Then they are read back the way
the stock OS 1.2.1 reads TE's command framing (8c046ba0): command 3, payload [5], its reboot (8d57ad34)."""

import unittest
from unittest import mock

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


# The OS 1.2.1's answer to the greet (the device, 2026-12-04; identity text cut) and to the reboot.
GREET_ANSWER = bytes.fromhex('f0 00 20 76 21 40 00 00 01 00 00') + b'product:OP-XY;mode:normal' + b'\xf7'
REBOOT_ANSWER = bytes.fromhex('f0 00 20 76 21 40 00 00 03 00 f7')


class Fake:
    """CoreMidi's endpoints and open(); the OP-XY answers each message when answer is True."""

    def __init__(self, names, answer=True, sources=None):
        self.names, self.answer, self.sent = names, answer, []
        self.sources = names if sources is None else sources

    def endpoints(self, sources=False):
        return [(name, i) for i, name in enumerate(self.sources if sources else self.names)]

    def open(self, destination, source, received):
        def send(message):
            self.sent.append((destination, message))
            if self.answer and source is not None:  # in packets, with a clock byte inside
                reply = GREET_ANSWER if message == M.GREET else REBOOT_ANSWER
                received(b'\xf8' + reply[:7] + b'\xf8')
                received(reply[7:])

        return send

    def refresh(self):
        pass

    def quiet(self):
        self.sent.append((None, 'quiet'))
        self.answer = False


class RequestTest(unittest.TestCase):
    def setUp(self):
        self.patch = mock.patch.object(M, 'GREET_ANSWER_S', 0.01)  # the bound only: a fake never answers late
        self.patch.start()
        self.addCleanup(self.patch.stop)

    def test_one_op_xy_port_only(self):
        for names, sent in ((['IAC', 'OP-XY'], [1]), ([], []), (['OP-XY', 'OP-XY 2'], []), (['IAC'], [])):
            lines, midi = [], Fake(names)
            self.assertEqual(M.request(lines.append, midi), bool(sent), names)
            self.assertEqual(midi.sent, [(1, M.GREET), (None, 'quiet'), (1, M.REBOOT)] if sent else [])
            self.assertEqual(len(lines), 1)

    def test_the_reboot_waits_for_the_greets_answer(self):
        """#349 (device): a reboot sent with the greet, before its answer, was lost; with no answer (no source, or
        none in time) the reboot still goes, alone in effect."""
        lines = []
        self.assertTrue(M.request(lines.append, Fake(['OP-XY'])))
        self.assertIn('the greet answered', lines[0])
        for midi in (Fake(['OP-XY'], answer=False), Fake(['OP-XY'], sources=[])):
            lines = []
            self.assertTrue(M.request(lines.append, midi))
            self.assertEqual([m for _, m in midi.sent], [M.GREET, 'quiet', M.REBOOT])
            self.assertIn('no answer to the greet', lines[0])

    def test_no_answer_yet_sends_only_the_greet_unless_last(self):
        """#357: the OS still starting: a greet without an answer is tried again; only the last try reboots alone."""
        midi = Fake(['OP-XY'], answer=False)
        self.assertFalse(M.request(lambda line: None, midi, last=False))
        self.assertEqual([m for _, m in midi.sent], [M.GREET, 'quiet'])

    def test_the_port_seen_only_after_the_run_loop_ran(self):
        """#357 (device): CoreMIDI shows a port that came late only once the process's run loop ran."""

        class Late(Fake):
            def __init__(self):
                super().__init__([])
                self.pending = ['OP-XY']

            def refresh(self):
                self.names = self.sources = self.pending

        midi = Late()
        self.assertTrue(M.request(lambda line: None, midi))

    def test_answers_are_whole_messages(self):
        answers = M.Answers()
        answers.feed(b'\x90\x40\x7f' + REBOOT_ANSWER[:5])  # a note before; then half an answer
        self.assertFalse(answers.wait(3, 0))
        answers.feed(REBOOT_ANSWER[5:])
        self.assertTrue(answers.wait(3, 0))
        self.assertFalse(answers.wait(1, 0))

    def test_no_real_midi_in_a_test(self):
        with self.assertRaises(no_device.DeviceRefused):
            M.request()


class WindowsMenuTest(unittest.TestCase):
    def setUp(self):
        self.rt = mock.Mock(API_WINDOWS_MM=4, RtMidiError=RuntimeError)
        self.inp, self.out = self.rt.MidiIn.return_value, self.rt.MidiOut.return_value
        self.inp.get_ports.return_value = ['unrelated', 'OP-XY 1']
        self.out.get_ports.return_value = ['OP XY 0', 'other']
        self.inp.get_message.return_value = list(GREET_ANSWER), 0
        self.enterContext(mock.patch.object(M.sys, 'platform', 'win32'))
        self.backend = self.enterContext(mock.patch.object(M, '_windows_backend', return_value=self.rt))
        self.clock = self.enterContext(mock.patch.object(M, 'time'))
        self.clock.monotonic.side_effect = [0, 1, 2, 3]  # end after two messages, even on a busy input
        self.lines = []

    def check_sent(self, *messages):
        self.assertEqual(self.out.send_message.call_args_list, [mock.call(list(m)) for m in messages])
        for port in (self.inp, self.out):
            port.close_port.assert_called_once_with()

    def test_greeting_then_reboot(self):
        # A channel message before a packed identity. MIDI clock can arrive inside a SysEx.
        identity = pack7(b'mode:normal;product:OP-XY;sw_version:1.2.1+0')
        reply = GREET_ANSWER[:10] + b'\xf8' + identity + b'\xf7'
        self.inp.get_message.side_effect = [([0x90, 60, 100], 0), (list(reply), 0)]
        self.assertTrue(M.request(self.lines.append, last=False))
        self.inp.open_port.assert_called_once_with(1)
        self.out.open_port.assert_called_once_with(0)
        self.inp.ignore_types.assert_called_once_with(sysex=False, timing=True, active_sense=True)
        self.check_sent(M.GREET, M.REBOOT)

    def test_no_restart_for_wrong_or_incomplete_reply(self):
        for message in (
            M.GREET,
            REBOOT_ANSWER,
            GREET_ANSWER[:-1],
            GREET_ANSWER.replace(b'normal', b'bootloader'),
            GREET_ANSWER.replace(b'normal', b'normal;mode:bootloader'),
            GREET_ANSWER.replace(b'OP-XY', b'OP-XYZ'),
            GREET_ANSWER[:9] + b'\x01' + GREET_ANSWER[10:],
            GREET_ANSWER.replace(b'\x21', b'\x20'),
            GREET_ANSWER[:-1] + b'A' * 4096 + b'\xf7',
        ):
            self.assertFalse(M._os_greeting(message))
        self.inp.get_message.return_value = list(M.GREET), 0
        self.assertFalse(M.request(self.lines.append, last=True))
        self.assertEqual(self.inp.get_message.call_count, 2)
        self.check_sent(M.GREET)

    def test_no_answer_even_on_last_try(self):
        self.inp.get_message.return_value = None
        self.assertFalse(M.request(self.lines.append))
        self.assertEqual(self.clock.sleep.call_count, 2)
        self.check_sent(M.GREET)

    def test_missing_backend(self):
        self.backend.side_effect = ImportError
        self.assertFalse(M.request(self.lines.append))
        self.assertIn('python-rtmidi', self.lines[0])

    def test_ambiguous_input(self):
        self.inp.get_ports.return_value = ['OP-XY', 'OP-XY 2']
        self.assertFalse(M.request(self.lines.append))
        self.inp.open_port.assert_not_called()
        self.check_sent()

    def test_output_disappears(self):
        self.out.get_ports.side_effect = [['OP-XY'], []]
        self.assertFalse(M.request(self.lines.append))
        self.check_sent()

    def test_busy_output_releases_input(self):
        self.out.open_port.side_effect = RuntimeError('busy')
        self.assertFalse(M.request(self.lines.append))
        self.inp.open_port.assert_called_once_with(1)
        self.check_sent()

    def test_cancel_releases_both_ports(self):
        self.inp.get_message.side_effect = KeyboardInterrupt
        with self.assertRaises(KeyboardInterrupt):
            M.request(self.lines.append)
        self.check_sent(M.GREET)

    def test_disconnect_after_request_must_not_retry(self):
        self.out.close_port.side_effect = RuntimeError('gone')
        self.assertTrue(M.request(self.lines.append))
        self.check_sent(M.GREET, M.REBOOT)


if __name__ == '__main__':
    unittest.main()
