"""`xyf menu` (#345, #349): ask the OP-XY's stock OS, over its USB MIDI port, to restart into the XY Forever menu,
whatever "Menu at power-on" says. After a one-time dev boot (`xyf dev`) XY Forever opens its menu on the reboot
marker; after any other boot of a stock OS it knows (1.2.1 and the Open-XY builds made on it), on the greet flag
(docs/hardware/boot.md). Elsewhere the OS starts again.

The messages are the stock OS 1.2.1's own greet and reboot commands and nothing else, in that order: TE's SysEx
command framing (byte 5 = 0x40, parsed at 8c046ba0), command 1 with no payload (the greet: 8d57abb8 sets the flag
XY Forever reads after the restart, B[0x840068ac] = 1, and answers with the device's identity), then command 3,
payload [5]. The OS answers that at 8d57ad34 with its "reboot" control (0x14, after 500 ms); the 1.2.1 bootloader's
te-boot answers the same message with a reboot too (88a22b32). Command 3 with payload [1, ...] selects other restart
modes, one of them the bootloader's upgrade mode: no other payload is ever sent, so the bytes are constants
(MESSAGES), never built from arguments. The framing shares Open-XY's builder/ferret.mjs SysEx
head (F0 00 20 76 21) and its 7-bit packing, not its te-serial stream (byte 5 = 0x66: COBS + CRC-8), which the OS
reads elsewhere (tests/test_midi_menu.py derives the bytes).

Only macOS for now, through CoreMIDI (ctypes: the system's own MIDI API; no MIDI package on PyPI has wheels for every
Python this repository and the developer package run). Elsewhere, or with no OP-XY MIDI port, request() says so and
the caller falls back to the power-cycle line."""

import ctypes
import ctypes.util
import re
import sys

from . import no_device

# F0, TE's id 00 20 76, the OP-XY 0x21, command framing 0x40, flags 0x40 (a request: no status byte, no id), id 0,
# command 1 (the greet), no payload, F7.
GREET = bytes.fromhex('f0 00 20 76 21 40 40 00 01 f7')
# The same head, command 3, the payload [5] packed 7-bit (a high-bit byte 00, then 05), F7.
REBOOT = bytes.fromhex('f0 00 20 76 21 40 40 00 03 00 05 f7')
MESSAGES = (GREET, REBOOT)  # the only bytes this module ever sends, in this order
# Open-XY's ferret.mjs port test (a whole-word "OP-XY", any case; "OP XY", "opxy" too).
NAME = re.compile('(?:^|[^a-z0-9])op[-\\u2013 ]?xy(?:$|[^a-z0-9])', re.IGNORECASE)
SENT = (
    'Restarting the OP-XY into the XY Forever menu over USB MIDI (if its OS starts again: power it off, then on '
    'holding PLAY)'
)
UTF8 = 0x08000100  # kCFStringEncodingUTF8


class CoreMidi:
    """The few CoreMIDI calls this needs. Raises OSError where CoreMIDI is not there (DeviceRefused in a test)."""

    def __init__(self):
        no_device.refuse('USB MIDI (CoreMIDI)')
        if sys.platform != 'darwin':
            raise OSError('USB MIDI is used on macOS only')
        self.midi = ctypes.CDLL(ctypes.util.find_library('CoreMIDI'))
        self.cf = ctypes.CDLL(ctypes.util.find_library('CoreFoundation'))
        m, cf, u32, vp = self.midi, self.cf, ctypes.c_uint32, ctypes.c_void_p
        cf.CFStringCreateWithCString.restype = vp
        cf.CFStringCreateWithCString.argtypes = [vp, ctypes.c_char_p, u32]
        cf.CFStringGetCString.argtypes = [vp, ctypes.c_char_p, ctypes.c_long, u32]
        cf.CFRelease.argtypes = [vp]
        m.MIDIGetNumberOfDestinations.restype = ctypes.c_ulong
        m.MIDIGetDestination.restype = u32
        m.MIDIGetDestination.argtypes = [ctypes.c_ulong]
        m.MIDIObjectGetStringProperty.argtypes = [u32, vp, ctypes.POINTER(vp)]
        m.MIDIClientCreate.argtypes = [vp, vp, vp, ctypes.POINTER(u32)]
        m.MIDIOutputPortCreate.argtypes = [u32, vp, ctypes.POINTER(u32)]
        m.MIDIPacketListInit.restype = vp
        m.MIDIPacketListInit.argtypes = [vp]
        m.MIDIPacketListAdd.restype = vp
        m.MIDIPacketListAdd.argtypes = [vp, ctypes.c_ulong, vp, ctypes.c_uint64, ctypes.c_ulong, ctypes.c_char_p]
        m.MIDISend.argtypes = [u32, u32, vp]
        self.display_name = vp.in_dll(m, 'kMIDIPropertyDisplayName')

    def destinations(self):
        """[(name, endpoint)] of every MIDI destination."""
        found = []
        for i in range(self.midi.MIDIGetNumberOfDestinations()):
            endpoint, name = self.midi.MIDIGetDestination(i), ctypes.c_void_p()
            if self.midi.MIDIObjectGetStringProperty(endpoint, self.display_name, ctypes.byref(name)) or not name:
                continue
            buffer = ctypes.create_string_buffer(256)
            ok = self.cf.CFStringGetCString(name, buffer, len(buffer), UTF8)
            self.cf.CFRelease(name)
            if ok:
                found.append((buffer.value.decode('utf-8', 'replace'), endpoint))
        return found

    def send(self, endpoint):
        """MESSAGES to endpoint, one packet list (one packet each, in order): the only bytes this class ever sends. The
        client stays (the process's own: disposing it at once could drop what it just sent)."""
        client, port = ctypes.c_uint32(), ctypes.c_uint32()
        name = self.cf.CFStringCreateWithCString(None, b'xyf', UTF8)
        if self.midi.MIDIClientCreate(name, None, None, ctypes.byref(client)):
            raise OSError('CoreMIDI: no client')
        if self.midi.MIDIOutputPortCreate(client, name, ctypes.byref(port)):
            raise OSError('CoreMIDI: no output port')
        packets = ctypes.create_string_buffer(256)
        packet = self.midi.MIDIPacketListInit(packets)
        for message in MESSAGES:
            packet = self.midi.MIDIPacketListAdd(packets, len(packets), packet, 0, len(message), message)
            if not packet:
                raise OSError('CoreMIDI: the packet did not fit')
        if self.midi.MIDISend(port, endpoint, packets):
            raise OSError('CoreMIDI: the send failed')


def request(log=lambda line: None, midi=None):
    """Sends MESSAGES to the one OP-XY MIDI port: True once sent; False (log says why) when there is none, more than
    one, or no CoreMIDI."""
    try:
        midi = midi or CoreMidi()
        ports = [(name, endpoint) for name, endpoint in midi.destinations() if NAME.search(name)]
        if len(ports) != 1:
            log('USB MIDI: %s' % ('no OP-XY port' if not ports else 'more than one OP-XY port: none used'))
            return False
        midi.send(ports[0][1])
    except (OSError, ValueError) as error:  # ValueError: a CoreMIDI without the symbol
        log('USB MIDI: %s' % error)
        return False
    log('USB MIDI: the greet and the reboot request sent to %s' % ports[0][0])
    return True
