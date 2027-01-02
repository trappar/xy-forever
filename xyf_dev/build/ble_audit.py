"""Review boundary for the device's memory-only Bluetooth application rehearsal."""

import re

from .build_formats import require
from .otp_audit import function_bodies

BLE = '__ZN8xyf_core3ble'
ENTRY = BLE + '8rehearse'
CHECK = '__ZN10xy_forever8usb_menu15bluetooth_checkEb'
PEER = '9rehearsal4Peer'
CLOCK = '__ZN3xyf5clock2msEv'
# The memory peer may check the clock, keep the processor link alive and sample USB state.
# It never performs a file RPC, calls a stock entry or accepts a transport callback.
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
}
# Non-address immediates materialised in halves by the reviewed compiler: sizes/offsets,
# XBLE, and the header magic in both word orders. A changed build needs a fresh review.
CONSTANTS = {0x3BC50, 0x3BD20, 0x778A0, 0x454C4258, 0xBEEFCAFE, 0xCAEFBE03}


def check_rehearsal(raw, symbols, base, end, call_targets):
    """Keep all frame traffic in the BLE objects, with only the menu as entry."""
    bodies = {name: lines for name, lines in function_bodies(raw.text).items() if name.startswith(BLE)}
    require(raw.referencing_symbols(ENTRY) == {CHECK}, 'Bluetooth rehearsal entry outside menu')
    for symbol in (BLE + '6encode', BLE + '6decode', BLE + '5crc16', PEER + '4send'):
        callers = raw.referencing_symbols(symbol)
        require(callers and callers <= bodies.keys(), 'Bluetooth rehearsal call outside memory peer: ' + symbol)
    clock = '%08x' % symbols[CLOCK]['value']
    for name, lines in bodies.items():
        require(call_targets('\n'.join(lines).lower()) <= {clock}, 'Bluetooth rehearsal register call: ' + name)
        for line in lines:
            code = line.partition('/*')[0]
            direct = re.search(r'\b(?:CALL|JUMP)(?:\.[SL])?\s+0x[\da-f]+(?: <([^>]+)>)?', code)
            if direct:
                dest = (direct[1] or '').partition('+')[0]
                require(dest in bodies or dest in HELPERS, 'Bluetooth rehearsal external call: ' + line)
    for address, users in raw.loaders.items():
        if users.intersection(bodies):
            require(base <= address < end or address in CONSTANTS, f'Bluetooth rehearsal address: {address:#x}')


BLE_SEND = '11a04b42'  # the stock serial send on UART1
SENDER = (BLE, '__ZNK8xyf_core3ble', '__ZN3xyf8ble_uart', '__ZN3xyf10ble_sender', '__ZN10xy_forever11ble_journal')
PORT_SEND = BLE + '12_GLOBAL__N_16sender4Port4send'
GATE = BLE + '12_GLOBAL__N_14Gate'
# The gate's four answers: an identity question, a request of one byte, everything that programs, and the three zeros
# right after an opening.
ASK, ONE, PROGRAMMING, EXACT, CLEARS = (GATE + name for name in ('3ask', '3one', '11programming', '5exact', '6clears'))
HOST_STARTS = '__ZN3xyf10ble_sender11host_startsEv'  # lets a host's key start a run
FILES = '__ZN10xy_forever11file_client'
SENDER_HELPERS = HELPERS | {
    '__ZN10xy_forever6key_ui14bluetooth_passEPKc',
    '__ZN10xy_forever8usb_menu14menu_log_eventEPKcS2_S2_S2_',
    '__ZN10xy_forever9menu_link11usb_commandEm',
    '__ZN10xy_forever11file_engine11upload_nameEPcmm',
    '__ZN3xyf12decimal_textEPcm',
    '__ZN3xyf3crc15update_volatileEmPVKhm',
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
    0x11B0122C,
    0x11B0128C,
    0x8807CAC4,
    0x88A24220,
    0x88A3E014,
} | {0xAB0D, 0x3BC4F, 0x3BC50, 0x3BCB0, 0x3BD20, 0x778A0, 0x454C4258, 0xBEEFCAFE}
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


def only(names, start, what):
    found = [n for n in names if n.startswith(start)]
    require(len(found) == 1, 'Bluetooth sender: expected one ' + what)
    return found[0]


def check_sender(raw, symbols, base, end, call_targets, on):
    """UART1's send has one caller, with the gate right before it. With sending off the linked refusal is all that
    programming() is. Nothing in the sender's code names another bus, chip or stock call."""
    everything = function_bodies(raw.text)
    bodies = {name: lines for name, lines in everything.items() if name.startswith(SENDER)}
    require((HOST_STARTS in everything) != on, "Bluetooth sender: a host's key can start a run only with sending off")
    send = only(bodies, PORT_SEND, 'send')
    stock = {name for name in everything if 'stockILj%dE' % int(BLE_SEND, 16) in name}
    require(len(stock) == 1 and raw.loaders.get(int(BLE_SEND, 16)) == stock, 'Bluetooth sender: another serial send')
    require(raw.referencing_symbols(*stock) == {send}, 'Bluetooth sender: serial send outside the gate')
    require(not stock & unapproved(bodies[send]), 'Bluetooth sender: a path to the serial send avoids the gate')

    programming, exact = only(bodies, PROGRAMMING, 'programming gate'), only(bodies, EXACT, 'frame comparison')
    require(raw.referencing_symbols(programming) == {send}, 'Bluetooth sender: programming gate called elsewhere')
    compares = {only(bodies, ASK, 'question'), only(bodies, ONE, 'one-byte request')} | ({programming} if on else set())
    require(raw.referencing_symbols(exact) == compares, 'Bluetooth sender: frames allowed from elsewhere')
    if not on:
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
                dest is None or dest in bodies or dest in SENDER_HELPERS or dest.startswith(FILES),
                'Bluetooth sender external call: ' + line,
            )
    for address, users in raw.loaders.items():
        if users.intersection(bodies):
            require(
                base <= address < end or address in SENDER_NAMES or UART_STATE[0] <= address < UART_STATE[1],
                f'Bluetooth sender address: {address:#x}',
            )
