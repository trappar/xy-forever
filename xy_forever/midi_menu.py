"""`xyf menu` (#345, #349): ask the OP-XY's stock OS, over its USB MIDI port, to restart into the XY Forever menu,
whatever "Menu at power-on" says. After a one-time dev boot (`xyf dev`) XY Forever opens its menu on the reboot
marker; after any other boot of a stock OS it knows (1.2.1 and the Open-XY builds made on it), on the greet flag
(docs/hardware/boot.md). Elsewhere the OS starts again.

The messages are the stock OS 1.2.1's own greet and reboot commands and nothing else, in that order: TE's SysEx
command framing (byte 5 = 0x40, parsed at 8c046ba0), command 1 with no payload (the greet: 8d57abb8 sets the flag
XY Forever reads after the restart, B[0x840068ac] = 1, and answers with the device's identity in about 0.45 s), then,
once that answer came (the OS takes one message at a time: a reboot sent with the greet was lost), command 3, payload
[5]. The OS answers that at 8d57ad34 with its "reboot" control (0x14, after 500 ms); the 1.2.1 bootloader's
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
import threading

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
GREET_ANSWER_S = 3.0  # a bound, not a pace: the OS answered the greet in 0.45 s on the device
READ = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)  # MIDIReadProc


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
        m.MIDIGetNumberOfSources.restype = ctypes.c_ulong
        m.MIDIGetSource.restype = u32
        m.MIDIGetSource.argtypes = [ctypes.c_ulong]
        m.MIDIInputPortCreate.argtypes = [u32, vp, READ, vp, ctypes.POINTER(u32)]
        m.MIDIPortConnectSource.argtypes = [u32, u32, vp]
        m.MIDIPortDispose.argtypes = [u32]
        m.MIDIObjectGetStringProperty.argtypes = [u32, vp, ctypes.POINTER(vp)]
        m.MIDIClientCreate.argtypes = [vp, vp, vp, ctypes.POINTER(u32)]
        m.MIDIOutputPortCreate.argtypes = [u32, vp, ctypes.POINTER(u32)]
        m.MIDIPacketListInit.restype = vp
        m.MIDIPacketListInit.argtypes = [vp]
        m.MIDIPacketListAdd.restype = vp
        m.MIDIPacketListAdd.argtypes = [vp, ctypes.c_ulong, vp, ctypes.c_uint64, ctypes.c_ulong, ctypes.c_char_p]
        m.MIDISend.argtypes = [u32, u32, vp]
        self.display_name = vp.in_dll(m, 'kMIDIPropertyDisplayName')
        cf.CFRunLoopRunInMode.restype = ctypes.c_int32
        cf.CFRunLoopRunInMode.argtypes = [vp, ctypes.c_double, ctypes.c_ubyte]
        self.mode = vp.in_dll(cf, 'kCFRunLoopDefaultMode')
        self.client = u32()
        name = cf.CFStringCreateWithCString(None, b'xyf', UTF8)
        if m.MIDIClientCreate(name, None, None, ctypes.byref(self.client)):
            raise OSError('CoreMIDI: no client')

    def refresh(self):
        """CoreMIDI tells a process of ports that came or went through its run loop only: without it a process that
        started looking before the OS's port was up never sees it (#357, device). Returns at once."""
        self.cf.CFRunLoopRunInMode(self.mode, 0.0, 0)

    def endpoints(self, sources=False):
        """[(name, endpoint)] of every MIDI destination (sources: every source)."""
        m, found = self.midi, []
        count, get = (
            (m.MIDIGetNumberOfSources, m.MIDIGetSource)
            if sources
            else (
                m.MIDIGetNumberOfDestinations,
                m.MIDIGetDestination,
            )
        )
        for i in range(count()):
            endpoint, name = get(i), ctypes.c_void_p()
            if m.MIDIObjectGetStringProperty(endpoint, self.display_name, ctypes.byref(name)) or not name:
                continue
            buffer = ctypes.create_string_buffer(256)
            ok = self.cf.CFStringGetCString(name, buffer, len(buffer), UTF8)
            self.cf.CFRelease(name)
            if ok:
                found.append((buffer.value.decode('utf-8', 'replace'), endpoint))
        return found

    def open(self, destination, source, received):
        """An output port to destination and, with a source, an input port from it: received(data) gets each packet's
        bytes (CoreMIDI's thread). The client stays (the process's own: disposing it at once could drop what it just
        sent). Returns send(message)."""
        m, u32 = self.midi, ctypes.c_uint32
        client, port, inport = self.client, u32(), u32()
        name = self.cf.CFStringCreateWithCString(None, b'xyf', UTF8)
        if m.MIDIOutputPortCreate(client, name, ctypes.byref(port)):
            raise OSError('CoreMIDI: no output port')

        def read(packets, _port, _source):  # MIDIPacketList: u32 count; packets {u64 time, u16 length, data}, 4-aligned
            at = packets + 4
            for _ in range(ctypes.c_uint32.from_address(packets).value):
                length = ctypes.c_uint16.from_address(at + 8).value
                received(ctypes.string_at(at + 10, length))
                at = (at + 10 + length + 3) & ~3

        self.reader = READ(read)  # kept: CoreMIDI calls it for as long as the port lives
        if source is not None and not m.MIDIInputPortCreate(client, name, self.reader, None, ctypes.byref(inport)):
            self.inport = inport
            m.MIDIPortConnectSource(inport, source, None)

        def send(message):
            if message not in MESSAGES:
                raise ValueError('only MESSAGES are ever sent')
            packets = ctypes.create_string_buffer(256)
            packet = m.MIDIPacketListAdd(packets, len(packets), m.MIDIPacketListInit(packets), 0, len(message), message)
            if not packet or m.MIDISend(port, destination, packets):
                raise OSError('CoreMIDI: the send failed')

        return send

    def quiet(self):
        """No more input: the input port goes (an answer that came while Python shut down, on CoreMIDI's thread,
        crashed the process on the device: exit 139)."""
        if getattr(self, 'inport', None) is not None:
            self.midi.MIDIPortDispose(self.inport)
            self.inport = None


class Answers:
    """The OS's answers to TE's command framing, whole SysEx messages put together from packets (feed, any thread):
    wait(command, seconds) is True once an answer to command came."""

    def __init__(self):
        self.message, self.commands, self.changed = b'', set(), threading.Condition()

    def feed(self, data):
        with self.changed:
            for byte in data:
                if byte >= 0xF8 or (byte != 0xF0 and not self.message):
                    continue  # real-time bytes (clock) may come inside a SysEx; nothing outside one is read
                if byte == 0xF0:
                    self.message = b''
                self.message += bytes([byte])
                if byte == 0xF7:
                    if len(self.message) >= 10 and self.message[1:4] == b'\x00\x20\x76' and self.message[5] == 0x40:
                        self.commands.add(self.message[8])
                        self.changed.notify_all()
                    self.message = b''

    def wait(self, command, seconds):
        with self.changed:
            return self.changed.wait_for(lambda: command in self.commands, seconds)


_shared = []


def shared_midi():
    """The process's one CoreMidi: its client stays, so each look sees the ports that came since the last."""
    if not _shared:
        _shared.append(CoreMidi())
    return _shared[0]


def request(log=lambda line: None, midi=None, last=True):
    """Sends GREET, waits for the OS's answer (at most GREET_ANSWER_S: the OS takes one message at a time, and a
    reboot that came while it answered the greet was lost on the device), then REBOOT, to the one OP-XY MIDI port: True
    once sent; False (log says why) when there is none, more than one, or no CoreMIDI. With no answer the reboot goes
    alone (the menu then opens only after a dev boot, or with Menu at power-on set to Always), unless last is False: the
    OS may still be starting, so nothing is sent but the greet and False comes back for the caller to try again (#357)."""
    try:
        midi = midi or shared_midi()
        midi.refresh()
        ports = [(name, endpoint) for name, endpoint in midi.endpoints() if NAME.search(name)]
        if len(ports) != 1:
            log('USB MIDI: %s' % ('no OP-XY port' if not ports else 'more than one OP-XY port: none used'))
            return False
        sources = [endpoint for name, endpoint in midi.endpoints(sources=True) if NAME.search(name)]
        answers = Answers()
        send = midi.open(ports[0][1], sources[0] if len(sources) == 1 else None, answers.feed)
        send(GREET)
        greeted = answers.wait(GREET[8], GREET_ANSWER_S)
        midi.quiet()
        if not greeted and not last:
            log('USB MIDI: no answer to the greet yet')
            return False
        send(REBOOT)
    except (OSError, ValueError) as error:  # ValueError: a CoreMIDI without the symbol
        log('USB MIDI: %s' % error)
        return False
    log(
        'USB MIDI: %s, then the reboot request sent to %s'
        % ('the greet answered' if greeted else 'no answer to the greet', ports[0][0])
    )
    return True
