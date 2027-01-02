"""What the linked Bluetooth sender may call and name (docs/architecture/bluetooth-sender.md)."""

import itertools
import re
import struct

from .build_formats import require
from .otp_audit import ASSIGN, LOADED, function_bodies

BLE = '__ZN8xyf_core3ble'
CLOCK = '__ZN3xyf5clock2msEv'


BLE_SEND = '11a04b42'  # the stock serial send on UART1
SENDER = (BLE, '__ZNK8xyf_core3ble', '__ZN3xyf8ble_uart', '__ZN3xyf10ble_sender', '__ZN10xy_forever11ble_journal')
PORT_SEND = BLE + '12_GLOBAL__N_16sender4Port4send'
GATE = BLE + '12_GLOBAL__N_14Gate'
# The gate's four answers: an identity question, a request of one byte, everything that programs, and the three zeros
# right after an opening.
ASK, ONE, PROGRAMMING, EXACT, CLEARS = (GATE + name for name in ('3ask', '3one', '11programming', '5exact', '6clears'))
HOST_STARTS = '__ZN3xyf10ble_sender11host_startsEv'  # lets a host's key start a run
# The one way to a run: the page's pass, its work after a whole hold, the menu's part, the sender. No USB request, file or
# start is on it. A host's keys end at the page, unless HOST_STARTS is there.
WAY_IN = (
    '_xy_forever_key_ui',
    '__ZN12_GLOBAL__N_114bluetooth_workEb',
    '__ZN10xy_forever8usb_menu16bluetooth_senderEN8xyf_core3ble3AppEbRb',
    '__ZN3xyf10ble_sender7installEPhN8xyf_core3ble3AppERNS3_5owner10OneAttemptE',
)
FILES = '__ZN10xy_forever11file_client'
HELPERS = {
    '_memcpy',
    '_memset',
    '__ZN10xy_forever8usb_menu10usb_resetsEv',
    '__ZN10xy_forever8xyf_boot4tickEv',
    '__ZN10xy_forever8xyf_boot7link_upEv',
    '__ZN8xyf_core4hash5equalERKNS0_6DigestES3_',
    '__ZN8xyf_core4hash6Sha256C1Ev',
    '__ZN8xyf_core4hash6Sha2566updateEPKhj',
    '__ZN8xyf_core4hash6Sha2566finishERNS0_6DigestE',
    '__ZN10xy_forever6key_ui14bluetooth_passEPKc',
    # The page's next picture, where nothing is there to read: it only draws (key_ui_menu.ipp), 3 ms at most.
    '__ZN10xy_forever6key_ui15bluetooth_frameEmm',
    '__ZN10xy_forever8usb_menu14menu_log_eventEPKcS2_S2_S2_',
    '__ZN10xy_forever9menu_link11usb_commandEm',
    '__ZN10xy_forever11file_engine11upload_nameEPcmm',
    '__ZN3xyf12decimal_textEPcm',
    '__ZN3xyf3crc15update_volatileEmPVKhm',
    '__ZN3xyf5spans8mismatchEPA3_Kmm',
    '__ZN3xyf7battery4passEmb',
}
# What the sender's code may name outside the module: UART1's four stock calls, its table and the update marker, the
# stock updater's state around the port (ble_uart.cpp), the marker's value and sizes. No SPI, no keyboard or power
# controller, no OTP.
UART_STATE = (0x88A45F75, 0x88A46134)
SENDER_NAMES = {
    0x11A049AA,
    0x11A04B42,
    0x11A04B88,
    0x11A04C80,
    0x11B0128C,
    0x8807CAC4,
} | {0xAB0D, 0x3BC4F, 0x3BC50, 0x3BCB0, 0x778A0, 0x454C4258, 0xBEEFCAFE}
# The linked table of the versions (native/ble_image.cpp), a row each: the version, its last digit, three texts, the
# size and the SHA-256. Row 0 has nothing to install.
RELEASES = BLE + '12_GLOBAL__N_1L8releasesE'
APPROVED = BLE + '8approvedEPKhRKNS0_7ReleaseE'
ROW = struct.Struct('<BBxx4I32s')
PINS = (  # OP-XY 1.2.1's and 1.2.5's ble.bin: size, SHA-256
    (244280, '74549ae976b6c4c334755addb93d1f73616916eabc5c0ab1e37ad9bf71d39626'),  # SHA-256
    (244816, '5a713c93a5e5ccd1af4ceb5e21d8cfd2a1f37cf6d9b197da96f70f62234052fe'),  # SHA-256
)
STEP = re.compile(r'^([0-9a-f]{8}):\t[^\t]*\t(.*?)\s*(?:/\*.*)?$')
TARGET = re.compile(r'\b(CALL|JUMP)(?:\.[SL])?\s+0x([\da-f]+)(?: <([^>+]+))?')
TESTED = ('R0 = R0.B (Z);', 'CC = R0 == 0x0;')


def unapproved(lines):
    """Every path through Port::send until the gate says yes. Returns the calls met on the way: the stock send must not
    be one of them. Each answer must be tested at once, and only its yes ends a path."""
    steps = [(int(m[1], 16), m[2]) for m in map(STEP.match, lines) if m]
    at = {address: i for i, (address, _) in enumerate(steps)}
    met, seen, todo = set(), set(), [(0, None)]
    while todo:
        i, tested = state = todo.pop()  # tested: how far the test of an answer is, None outside one
        if state in seen:
            continue
        seen.add(state)
        require(i < len(steps), 'Bluetooth sender: a path leaves the send')
        address, code = steps[i]
        jump = TARGET.search(code)
        if tested is not None and not (jump and jump[1] == 'JUMP' and not code.startswith('IF')):
            if tested < len(TESTED):
                require(code == TESTED[tested], "Bluetooth sender: the gate's answer is not tested: " + code)
                todo.append((i + 1, tested + 1))
                continue
            no_jumps = code.startswith('IF CC JUMP')
            require(no_jumps or code.startswith('IF !CC JUMP'), "Bluetooth sender: the gate's answer is not tested")
            todo.append((at[int(jump[2], 16)] if no_jumps else i + 1, None))  # no: on without an approval
            continue
        if jump and jump[1] == 'CALL':
            name = jump[3] or ''
            met.add(name)
            todo.append((i + 1, 0 if name.startswith((ASK, ONE, PROGRAMMING, CLEARS)) else None))
        elif jump:
            require(int(jump[2], 16) in at, 'Bluetooth sender: a path leaves the send: ' + code)
            todo.append((at[int(jump[2], 16)], tested))
            if code.startswith('IF'):
                todo.append((i + 1, None))
        else:
            require(not re.search(r'\b(?:JUMP|CALL)\b', code), 'Bluetooth sender: register jump in the send: ' + code)
            if not code.startswith('RTS'):
                todo.append((i + 1, None))
    return met


# An instruction that reads and writes only the registers it names, each by itself: numbers, brackets and these words.
# No jump, call, return, pair, push of several, LINK or parallel instruction.
PLAIN = re.compile(r'(?:\b(?:r[0-7]|p[0-5]|fp|sp)(?:\.[hlb])?\b|\b(?:cc|[bwxz]|0x[0-9a-f]+|[0-9]+)\b|[\s\[\]()=+,;-])+')
LEAVES = re.compile(r'\b(?:jump|call|rts|rti)\b')
DIRECT = re.compile(r'(?:if !?cc )?jump(?:\.[sl])? 0x[0-9a-f]+(?: <[^>]*>)?(?: \(bp\))?;')
LOOP_SET = re.compile(r'\bl[bt][01]\b[^=;\n]*=')  # a loop's end or start written by hand, also from the stack


def only_passing(lines, address, listing):
    """Whether address is nothing but a value on the way to another, each time these lines build it: the compiler changes
    an address in a register to the next one half by half, and between the halves the register holds neither. Only
    where the other half is overwritten before anything can use the register. In doubt the address counts.
    A direct jump may lead to the half that builds it: what follows is the same. A loop's end may not be there: the loop's
    start follows."""
    steps = [(int(m[1], 16), m[2].lower()) if m else (None, '') for m in map(STEP.match, lines)]
    # Every number in an instruction is a possible target of a jump or a loop, and a jump through a register goes anywhere.
    targets, loops = set(), set()  # loops: named by anything but a direct jump
    for m in filter(None, map(STEP.match, listing.splitlines())):
        named = {int(n, 16) for n in re.findall(r'0x([0-9a-f]+)', m[2].lower())}
        targets |= named
        if not DIRECT.fullmatch(m[2].lower()):
            loops |= named
    if any(re.search(r'\bjump(?:\.\w+)?\s*\(', code) for _, code in steps):
        return False
    # Such a loop's end is no number in the listing, and the registers stay set across functions.
    if LOOP_SET.search(listing.lower()):
        return False

    def passes(i, reg, half):
        if steps[i][0] in loops or not LOADED.fullmatch(steps[i][1]):
            return False
        for at, code in steps[i + 1 :]:
            if at in targets:
                return False
            load = LOADED.fullmatch(code)
            if load and load[1] == reg and load[2] != half:
                return True
            if re.search(rf'\b{reg}\b', code) or not PLAIN.fullmatch(code):
                return False
        return False

    found, halves = False, {}
    for i, (_, code) in enumerate(steps):  # as loaded_values, which reported the address, but place by place
        load = LOADED.search(code)
        if LEAVES.search(code):
            halves = {}
        elif load:
            known = halves.setdefault(load[1], {})
            known[load[2]] = int(load[3], 16) & 0xFFFF
            if known == {'h': address >> 16, 'l': address & 0xFFFF}:
                found = True
                if not passes(i, load[1], load[2]):
                    return False
        else:
            for reg in ASSIGN.findall(code):
                halves.pop(reg, None)
    return found


def only(names, start, what):
    found = [n for n in names if n.startswith(start)]
    require(len(found) == 1, 'Bluetooth sender: expected one ' + what)
    return found[0]


def check_releases(module, symbols, base):
    """The image can name only the two pinned applications, each with its own size, SHA-256, name and file."""
    at = symbols[RELEASES]['value'] - base
    require(symbols[RELEASES]['size'] == 3 * ROW.size, 'Bluetooth sender: another number of versions')
    require(module[at : at + ROW.size] == bytes(ROW.size), 'Bluetooth sender: the empty version has something')

    def text(address):
        return module[address - base : module.index(b'\0', address - base)].decode()

    for i, (size, pin) in enumerate(PINS, 1):
        app, patch, name, _, file, bytes_, digest = ROW.unpack_from(module, at + i * ROW.size)
        require(
            (app, patch, text(name), text(file), bytes_, digest.hex())
            == (i, i, f'1.0.{i}', f'/yaffs2/xy-forever/bluetooth-10{i}.bin', size, pin),
            f'Bluetooth sender: version 1.0.{i} is not the pinned one',
        )


def check_sender(raw, symbols, base, end, call_targets, on, boot_zero=None):
    """UART1's send has one caller, with the gate right before it. With sending off the linked refusal is all that
    programming() is. Nothing in the sender's code names another bus, chip or stock call. base..end is the image,
    boot_zero the cleared globals' bounds outside it: the sender's own state lies in either."""
    everything = function_bodies(raw.text)
    bodies = {name: lines for name, lines in everything.items() if name.startswith(SENDER)}
    require((HOST_STARTS in everything) != on, "Bluetooth sender: a host's key can start a run only with sending off")
    for caller, called in itertools.pairwise(WAY_IN):
        require(raw.referencing_symbols(called) == {caller}, 'Bluetooth sender: another way to a run: ' + called)
    send = only(bodies, PORT_SEND, 'send')
    stock = {name for name in everything if 'stockILj%dE' % int(BLE_SEND, 16) in name}
    require(len(stock) == 1 and raw.loaders.get(int(BLE_SEND, 16)) == stock, 'Bluetooth sender: another serial send')
    require(raw.referencing_symbols(*stock) == {send}, 'Bluetooth sender: serial send outside the gate')
    require(not stock & unapproved(bodies[send]), 'Bluetooth sender: a path to the serial send avoids the gate')

    programming, exact = only(bodies, PROGRAMMING, 'programming gate'), only(bodies, EXACT, 'frame comparison')
    require(raw.referencing_symbols(programming) == {send}, 'Bluetooth sender: programming gate called elsewhere')
    compares = {only(bodies, ASK, 'question'), only(bodies, ONE, 'one-byte request')} | ({programming} if on else set())
    require(raw.referencing_symbols(exact) == compares, 'Bluetooth sender: frames allowed from elsewhere')
    if on:
        code = [m[2] for m in map(STEP.match, bodies[programming]) if m]
        calls = [i for i, c in enumerate(code) if c.startswith('CALL') and APPROVED in c]
        require(calls, "Bluetooth sender: the programming gate doesn't check the image")
        for i in calls:
            tested = tuple(code[i + 1 : i + 3]) == TESTED and re.match(r'IF !?CC JUMP', code[i + 3])
            require(tested, "Bluetooth sender: the image's check is not tested")
    else:
        code = [m[2] for m in map(STEP.match, bodies[programming]) if m]
        require(
            code[-2:] == ['R0 = 0x0 (X);', 'RTS;']
            and len(code) <= 8
            and not any('CALL' in c or ('JUMP' in c and not c.startswith('IF')) for c in code)
            and not any(c.startswith('RTS') for c in code[:-1]),
            'Bluetooth sender: sending off is not a plain refusal',
        )

    uart = {'%08x' % a for a in SENDER_NAMES if 0x11A00000 <= a < 0x11B00000}
    clock = '%08x' % symbols[CLOCK]['value']
    for name, lines in bodies.items():
        require(call_targets('\n'.join(lines).lower()) <= {clock} | uart, 'Bluetooth sender register call: ' + name)
        for line in lines:
            direct = TARGET.search(line.partition('/*')[0])
            dest = (direct[3] or '') if direct else None
            require(
                dest is None or dest in bodies or dest in HELPERS or dest.startswith(FILES),
                'Bluetooth sender external call: ' + line,
            )
    for address, users in raw.loaders.items():
        if users.intersection(bodies):
            require(
                base <= address < end
                or (boot_zero is not None and boot_zero[0] <= address < boot_zero[1])
                or address in SENDER_NAMES
                or UART_STATE[0] <= address < UART_STATE[1]
                or all(only_passing(bodies[name], address, raw.text) for name in users.intersection(bodies)),
                f'Bluetooth sender address: {address:#x}',
            )
