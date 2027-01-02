"""The sender's build audit: one way to UART1's send, the gate right before it, and a refusal that is really there."""

import itertools

import pytest

from xyf_dev.build import ble_audit as audit
from xyf_dev.build.otp_audit import ModuleListing
from xyf_dev.build.xyf_build import call_targets

SEND = audit.PORT_SEND + 'ERKNS0_4WireE'
STOCK = audit.BLE + '12_GLOBAL__N_16sender5stockILj%dEvJjEEET0_DpT1_' % int(audit.BLE_SEND, 16)
TEST = ['R0 = R0.B (Z);', 'CC = R0 == 0x0;']
PARTS = {
    SEND: [
        'CC = R7 == R2;',
        'IF !CC JUMP 0x{programs:x} <' + SEND + '+0x10>;',
        f'CALL 0x0 <{audit.ASK}E>;',
        'JUMP.S 0x{tested:x} <' + SEND + '+0x12>;',
        f'CALL 0x0 <{audit.PROGRAMMING}E>;',
        *TEST,
        'IF CC JUMP 0x{out:x} <' + SEND + '+0x20>;',
        f'CALL 0x0 <{STOCK}>;',
        'RTS;',
    ],
    STOCK: ['P2.H = 0x11a0;', 'P2.L = 0x4b42; /* P2=0x11a04b42 */', 'JUMP (P2);'],
    audit.PROGRAMMING + 'E': ['P2 = R0;', 'R0 = 0x2 (X);', 'B[P2 + 0x8a] = R0;', 'R0 = 0x0 (X);', 'RTS;'],
    audit.EXACT + 'E': ['RTS;'],
    audit.ASK + 'E': [f'CALL 0x0 <{audit.EXACT}E>;', 'RTS;'],
    audit.ONE + 'E': [f'CALL 0x0 <{audit.EXACT}E>;', 'RTS;'],
    audit.HOST_STARTS: ['R0 = 0x1 (X);', 'RTS;'],
    **{caller: [f'CALL 0x0 <{called}>;', 'RTS;'] for caller, called in itertools.pairwise(audit.WAY_IN)},
    audit.WAY_IN[-1]: ['RTS;'],
}


def check(change=None, on=False, boot_zero=None):
    parts = {name: list(code) for name, code in PARTS.items()}
    if change:
        change(parts)
    lines, at = [], 0x8AB00100
    for name, code in parts.items():
        lines.append(f'{at:08x} <{name}>:')
        for i, text in enumerate(code):
            if name == SEND:
                text = text.format(programs=at + 4 * (4 - i), tested=at + 4 * (5 - i), out=at + 4 * (len(code) - 1 - i))
            lines.append(f'{at:08x}:\t00 00       \t{text}')
            at += 4
    symbols = {audit.CLOCK: {'value': 0x8AB06790}}
    audit.check_sender(
        ModuleListing('\n'.join(lines) + '\n'), symbols, 0x8AB00000, 0x8AB88000, call_targets, on, boot_zero
    )


def test_the_reviewed_shape_passes():
    check()
    check(sending, on=True)
    check(put(audit.ASK + 'E', 0, 'P1.H = 0x8ad8;', 'P1.L = 0x0000;'), boot_zero=(0x8AD80000, 0x8AD90000))
    with pytest.raises(ValueError, match=r'Bluetooth sender.*address'):
        check(put(audit.ASK + 'E', 0, 'P1.H = 0x8ad9;', 'P1.L = 0x0000;'), boot_zero=(0x8AD80000, 0x8AD90000))


def sending(parts):
    check = [f'CALL 0x0 <{audit.APPROVED}>;', *TEST, f'IF CC JUMP 0x8ab00100 <{audit.PROGRAMMING}E+0x10>;']
    parts[audit.PROGRAMMING + 'E'][:0] = [*check, f'CALL 0x0 <{audit.EXACT}E>;']
    parts[audit.APPROVED] = ['RTS;']
    del parts[audit.HOST_STARTS]


def test_a_host_key_starts_nothing_with_sending_on():
    with pytest.raises(ValueError, match="host's key"):
        check(lambda p: p[audit.PROGRAMMING + 'E'].insert(0, f'CALL 0x0 <{audit.EXACT}E>;'), on=True)


def put(name, at, *code):
    return lambda parts: parts[name].__setitem__(slice(at, at), code)


def drop(name, first, last):
    return lambda parts: parts[name].__delitem__(slice(first, last))


@pytest.mark.parametrize(
    'change, why',
    [
        (lambda p: p.update(other=[f'CALL 0x0 <{STOCK}>;']), 'outside the gate'),
        *(
            (lambda p, name=name: p.update(usb=[f'CALL 0x0 <{name}>;']), 'another way to a run')
            for name in audit.WAY_IN[1:]
        ),
        (lambda p: p.update(other=[f'CALL 0x0 <{audit.PROGRAMMING}E>;']), 'called elsewhere'),
        (lambda p: p.update(other=['P1.H = 0x11a0;', 'P1.L = 0x4b42;', 'CALL (P1);']), 'another serial send'),
        (lambda p: p[SEND].__setitem__(0, f'CALL 0x0 <{STOCK}>;'), 'avoids the gate'),
        (drop(SEND, 7, 8), 'not tested'),  # sent whatever the gate says
        (drop(SEND, 5, 7), 'not tested'),
        (put(SEND, 0, 'JUMP (P1);'), 'register jump'),
        (lambda p: p[SEND].__setitem__(7, 'IF !CC JUMP 0x{out:x} <x>;'), 'avoids the gate'),
        (put(audit.PROGRAMMING + 'E', 0, f'CALL 0x0 <{audit.EXACT}E>;'), 'allowed from elsewhere'),
        (lambda p: p[audit.PROGRAMMING + 'E'].__setitem__(3, 'R0 = 0x1 (X);'), 'not a plain refusal'),
        (put(audit.PROGRAMMING + 'E', 0, 'IF CC JUMP 0x8ab00000 <x>;', 'RTS;'), 'not a plain refusal'),
        (put(audit.ASK + 'E', 0, 'CALL 0x0 <spi_write>;'), 'external call'),
        (put(audit.ASK + 'E', 0, 'P1 = [P0];', 'CALL (P1);'), 'register call'),
        (put(audit.ASK + 'E', 0, 'P1.H = 0x2004;', 'P1.L = 0x0000;'), 'address'),
    ],
)
def test_a_way_around_the_gate_is_refused(change, why):
    with pytest.raises(ValueError, match='Bluetooth sender.*' + why):
        check(change)


# What the compiler made of two texts on either side of 0x8ab80000, with the image's end at 0x8ab88000: in between R0 holds
# 0x8ab8fea0, which nothing reads.
BUILT = ['R0.H = 0x8ab7;', 'R0.L = 0xfea0;', 'R1.L = 0xfe8c;', 'IF CC R1 = R0;']
NEXT = [*BUILT, 'R0.H = 0x8ab8;', 'R2 = R5;', 'R0.L = 0x44;', '[SP + 0xc] = R5;']
ASKS = audit.ASK + 'E'
PASSING = 0x8AB00100 + 4 * (
    sum(len(code) for code in itertools.takewhile(lambda c: c is not PARTS[ASKS], PARTS.values())) + 4
)
TO_IT = f'IF !CC JUMP 0x{PASSING:x} <{ASKS}+0x10> (BP);'
LOOP = 'LSETUP(0x{:x} <x>, 0x{:x} <x>) LC1 = P1;'
# The other place in that build: five jumps lead to the half that builds 0x8ab8fdb4.
SECOND = [
    'CC = R4 == 0x1;',
    'R0.H = 0x8ab7;',
    'R0.L = 0xfdb4;',
    'IF !CC R7 = R0;',
    'R0.H = 0x8ab8;',
    'R1 = R7;',
    'R0.L = 0x54;',
]

# A loop set by hand that ends on the building half: its end and start are in no instruction as one number.
BY_HAND = [
    f'R1.H = 0x{PASSING + 16 >> 16:x};',
    f'R1.L = 0x{PASSING + 16 & 0xFFFF:x};',
    'LB0 = R1;',
    f'R2.H = 0x{PASSING + 8 >> 16:x};',
    f'R2.L = 0x{PASSING + 8 & 0xFFFF:x};',
    'LT0 = R2;',
]


def between(*code):
    return put(ASKS, 0, *NEXT[:5], *code, *NEXT[5:])


def test_an_address_replaced_before_any_use_is_none():
    check(put(ASKS, 0, *NEXT))
    check(put(ASKS, 0, *NEXT, *NEXT))
    check(put(ASKS, 0, *SECOND, TO_IT, TO_IT.replace('IF !CC JUMP', 'JUMP.S').replace(' (BP)', '')))
    check(between('[P1++] = R3;', 'R3 = B[P4 + 0xc4] (Z);', 'P2.H = 0x8ab0;', 'CC = R3 == 0x0;'))
    check(put(ASKS, 0, 'FP.L = 0xfea0;', 'FP.H = 0x8ab8;', 'FP.L = 0x44;'))
    check(put(ASKS, 0, *NEXT, f'IF CC JUMP 0x{PASSING + 12:x} <{ASKS}+0x4>;'))  # to right after it


@pytest.mark.parametrize(
    'change',
    [
        *(
            between(code)
            for code in (
                'R3 = R0;',
                'R3 = R0.L (Z);',
                'R3 = R0.B (Z);',
                '[SP + 0x10] = R0;',
                'CC = R0 == 0x0;',
                'IF CC R0 = R1;',
                'R0 += 0x4;',
                '(R7:0) = [SP++];',
                '[--SP] = (R7:0, P5:3);',
                'R3:2 = BYTEPACK (R1:0);',
                'A0 = R3;',
                'R3 = P7;',
                'LINK 0x10;',
                'R3 = R4 + R5 || [P1] = R0;',
                'R3 = R4 + R5 || R2 = [P1];',
                f'IF CC JUMP 0x8ab00100 <{ASKS}+0x4>;',
                f'JUMP.S 0x8ab00100 <{ASKS}+0x4>;',
                f'CALL 0x0 <{audit.EXACT}E>;',
                'RTS;',
                'RTN;',
                'SOMETHING NEW;',
            )
        ),
        *(put(ASKS, 0, *code) for code in (NEXT[:5], NEXT[:6], [*NEXT[:5], 'R0.H = 0x8ab0;', 'R0.L = 0x44;'])),
        put(ASKS, 0, *BUILT, 'R0.H = 0x8ab8;', 'R1.L = 0x44;'),  # the other half of another register
        put(ASKS, 0, *BUILT, 'R0.H = 0x8ab9;', 'R0.L = 0x44;'),  # on the way to a forbidden one
        put(ASKS, 0, 'P1.L = 0xfea0;', 'P1.H = 0x8ab8;', 'R3 = [P1];', 'P1.L = 0x44;'),
        put(ASKS, 0, 'FP.L = 0xfea0;', 'FP.H = 0x8ab8;', 'UNLINK;', 'FP.L = 0x44;'),
        put(ASKS, 0, *NEXT, 'P1.H = 0x8ab8;', 'P1.L = 0xfea0;', 'R3 = [P1];'),  # passing here, used there
        put(ASKS, 0, 'P1.H = 0x8ab8;', 'P1.L = 0xfea0;', 'R3 = [P1];', *NEXT),
        lambda p: (between()(p), put(audit.ONE + 'E', 0, 'P1.H = 0x8ab8;', 'P1.L = 0xfea0;', 'R3 = [P1];')(p)),
        put(
            ASKS, 0, *NEXT, 'P2.H = 0x11a0;', 'P2.L = 0x4b88; /* P2=0x11a04b88 */', 'JUMP (P2);'
        ),  # may come back to anywhere
        *(  # a way in: between the two halves, to the half that replaces it
            put(ASKS, 0, *NEXT, f'{way} 0x{PASSING + 4 * n:x} <{ASKS}+0x4>;')
            for way in ('IF CC JUMP', 'JUMP.S')
            for n in (1, 2)
        ),
        *(lambda p, n=n: (between()(p), p.update(other=[f'JUMP.L 0x{PASSING + 4 * n:x} <x>;'])) for n in (1, 2)),
        put(ASKS, 0, *NEXT[:5], 'R3 = R0;', *NEXT[5:], TO_IT),
        put(ASKS, 0, *NEXT[:5], TO_IT, *NEXT[5:]),
        # A loop's start or end on any of them, also beside a jump.
        *(put(ASKS, 0, *NEXT, LOOP.format(PASSING + 4 * n, PASSING + 12)) for n in range(3)),
        *(put(ASKS, 0, *NEXT, LOOP.format(PASSING - 8, PASSING + 4 * n)) for n in range(3)),
        put(ASKS, 0, *NEXT, TO_IT, LOOP.format(PASSING - 8, PASSING)),
        put(ASKS, 0, *NEXT, f'SOMETHING NEW 0x{PASSING:x};'),
        # Loops set by hand, here or in another function.
        put(ASKS, 0, *BY_HAND, 'R3 = [P1];', 'P1.H = 0x8ab8;', 'P1.L = 0xfea0;', 'P1.H = 0x8ab7;', 'P1.L = 0x44;'),
        *(
            lambda p, code=code: (between()(p), p.update(other=[code]))
            for code in ('LB0 = R1;', 'LT0 = R2;', 'LB1 = [SP++];', 'LT1 = [SP++];')
        ),
    ],
)
def test_an_address_that_may_be_used_still_counts(change):
    with pytest.raises(ValueError, match=r'Bluetooth sender address: 0x8ab[89]'):
        check(change)


@pytest.mark.parametrize(
    'first, last, why', [(0, 4, "doesn't check the image"), (1, 2, 'not tested'), (3, 4, 'not tested')]
)
def test_programming_without_the_images_check_is_refused(first, last, why):
    def change(parts):
        sending(parts)
        del parts[audit.PROGRAMMING + 'E'][first:last]

    with pytest.raises(ValueError, match='Bluetooth sender.*' + why):
        check(change, on=True)


def linked(change=lambda rows: None):
    base, texts, rows = 0x8AB00000, b'', [[0] * 6 + [bytes(32)]]
    for i, (size, pin) in enumerate(audit.PINS, 1):
        at = []
        for text in f'1.0.{i}', 'OP-XY', f'/yaffs2/xy-forever/bluetooth-10{i}.bin':
            at.append(base + len(texts))
            texts += text.encode() + b'\0'
        rows.append([i, i, *at, size, bytes.fromhex(pin)])
    change(rows)
    table = b''.join(audit.ROW.pack(*row) for row in rows)
    audit.check_releases(texts + table, {audit.RELEASES: {'value': base + len(texts), 'size': len(table)}}, base)


def test_only_the_two_pinned_versions_are_linked():
    linked()

    def other_bit(rows, i):
        rows[i][6] = bytes([rows[i][6][0] ^ 1]) + rows[i][6][1:]

    for i in 1, 2:
        for change in (
            lambda rows: rows[i].__setitem__(5, rows[i][5] + 4),
            lambda rows: other_bit(rows, i),
            lambda rows: rows[i].__setitem__(4, rows[3 - i][4]),
        ):
            with pytest.raises(ValueError, match=f'1.0.{i} is not the pinned one'):
                linked(change)
    with pytest.raises(ValueError, match='number of versions'):
        linked(lambda rows: rows.append(rows[1]))
    with pytest.raises(ValueError, match='empty version'):
        linked(lambda rows: other_bit(rows, 0))
