"""The assembly that only the device runs, in blackfin_run's interpreter: the read of the cycle counter
(target/platform/hw.hpp XYF_CYCLES), and the hot loops against zlib: native/inflate_blackfin.s and target/platform/crc32_blackfin.s. The
host and the simulator run the portable loops of inflate.cpp and crc32.cpp, so the assembly runs here, in
blackfin_run's interpreter, on the tables that the device's own crc32.cpp makes at start. For inflate this file plays the rest of inflate.cpp (block headers, look-up tables, the
careful decoder) from RFC 1951; random and damaged streams must then end as they do in the C code."""

import random
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

import pytest
import xyf_hosttest
from blackfin_run import Blackfin, symbols
from conftest import blackfin
from test_freestanding import FLAGS

from xyf_dev.paths import REPO

CODE, RUN, WINDOW, INPUT, LITERALS, DISTANCES = 0x1000, 0x9000, 0x20000, 0x30000, 0x40000, 0x41000
NONE = 0x8000  # inflate.hpp's table_none
ORDER = (16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15)
LENGTH_EXTRA = [0] * 8 + [k // 4 for k in range(4, 24)] + [0]
LENGTH_BASE = [3 + sum(1 << e for e in LENGTH_EXTRA[:k]) for k in range(28)] + [258]
DISTANCE_EXTRA = [0, 0] + [k // 2 for k in range(28)]
DISTANCE_BASE = [1 + sum(1 << e for e in DISTANCE_EXTRA[:k]) for k in range(30)]
FIXED = [8] * 144 + [9] * 112 + [7] * 24 + [8] * 8, [5] * 32


def codes(lengths):
    """{(the code as its bits arrive, its length): symbol}"""
    out, code = {}, 0
    for n in range(1, 16):
        code <<= 1
        for symbol, length in enumerate(lengths):
            if length == n:
                out[int(format(code, '0%db' % n)[::-1], 2), n] = symbol
                code += 1
    return out


def table(tree, root):
    """inflate.cpp's look-up table: a root table, and a second one for each root entry longer codes share."""
    out, second = [NONE] * (1 << root), {}
    for (code, n), symbol in tree.items():
        if n <= root:
            for at in range(code, 1 << root, 1 << n):
                out[at] = symbol << 6 | 64 - n
        else:
            first = code & (1 << root) - 1
            second[first] = max(second.get(first, 0), n - root)
    for first, bits in second.items():
        out[first] = NONE | len(out) << 3 | bits
        out += [NONE] * (1 << bits)
    for (code, n), symbol in tree.items():
        if n > root:
            entry = out[code & (1 << root) - 1]
            for at in range(code >> root, 1 << (entry & 7), 1 << (n - root)):
                out[(entry >> 3 & 0xFFF) + at] = symbol << 6 | 64 - n
    return struct.pack('<%dH' % len(out), *out)


class Inflate:
    def __init__(self, cpu, entry, data, size, skew=0):
        self.input = INPUT + skew
        self.cpu, self.entry, self.data, self.size = cpu, entry, data, size
        self.stream, self.at, self.out = int.from_bytes(data, 'little'), 0, bytearray()
        self.by_assembly = 0

    def bits(self, n):
        if self.at + n > 8 * len(self.data):
            raise ValueError('truncated')
        value = self.stream >> self.at & (1 << n) - 1
        self.at += n
        return value

    def symbol(self, tree):
        for n in range(1, 16):
            if self.at + n > 8 * len(self.data):
                raise ValueError('truncated')
            symbol = tree.get((self.stream >> self.at & (1 << n) - 1, n))
            if symbol is not None:
                self.at += n
                return symbol
        raise ValueError('deflate')

    def put(self, value):
        if len(self.out) == self.size:
            raise ValueError('bounds')
        self.cpu.mem[WINDOW + (len(self.out) & 32767)] = value
        self.out.append(value)

    def trees(self, kind):
        if kind == 1:
            return codes(FIXED[0]), codes(FIXED[1])
        literals, distances, count = self.bits(5) + 257, self.bits(5) + 1, self.bits(4) + 4
        lengths = [0] * 19
        for i in range(count):
            lengths[ORDER[i]] = self.bits(3)
        tree, lengths = codes(lengths), []
        while len(lengths) < literals + distances:
            symbol = self.symbol(tree)
            if symbol < 16:
                lengths.append(symbol)
            elif symbol == 16:
                lengths += lengths[-1:] * (3 + self.bits(2))
            else:
                lengths += [0] * (3 + self.bits(3) if symbol == 17 else 11 + self.bits(7))
        return codes(lengths[:literals]), codes(lengths[literals:])

    def fast(self):
        """One call of the assembly from here: its `next`, or None when too little input is left for one."""
        first = (self.at + 7) // 8  # the next whole byte, with the bits before it buffered
        chunk, at, count = self.data[first : first + 512], len(self.out) & 32767, first * 8 - self.at
        if len(chunk) < 12:
            return None
        mem, end = self.cpu.mem, WINDOW + min(32767, at + self.size - len(self.out))
        mem[self.input : self.input + len(chunk)] = chunk
        value = self.stream >> self.at & (1 << count) - 1
        run = (value, count, len(self.out) - at, self.input, self.input + len(chunk) - 12, WINDOW + at, end)
        mem[RUN : RUN + 44] = struct.pack('<11I', *run, WINDOW, LITERALS, DISTANCES, 9)
        self.cpu.reads = [self.cpu.constants, (RUN, RUN + 44), (self.input, self.input + len(chunk)), *self.tables]
        self.cpu.reads.append((WINDOW, WINDOW + 32768))
        self.cpu.writes = [(RUN, RUN + 44), (WINDOW + at, end)]
        self.cpu.unaligned = (self.input, self.input + len(chunk))
        self.cpu.call(self.entry, RUN)
        value, count, _, came, _, out, *_, following = struct.unpack('<11I', mem[RUN : RUN + 44])
        assert self.input <= came <= self.input + len(chunk) and out <= end
        count &= 31
        before, self.at = self.at, (first + came - self.input) * 8 - count
        assert (value ^ self.stream >> self.at) & (1 << count) - 1 == 0
        self.out += mem[WINDOW + at : out]
        self.by_assembly += out - WINDOW - at
        return following if following or self.at != before else None

    def block(self, literal, distance):
        self.tables = []
        for at, tree, root in ((LITERALS, literal, 10), (DISTANCES, distance, 8)):
            made = table(tree, root)
            self.cpu.mem[at : at + len(made)] = made
            self.tables.append((at, at + len(made)))
        while True:
            following = self.fast()
            if following == 0:
                continue
            if following == 1:
                return
            symbol = self.symbol(literal)  # the careful decoder's
            if symbol < 256:
                self.put(symbol)
            elif symbol == 256:
                return
            elif symbol > 285:
                raise ValueError('deflate')
            else:
                length = LENGTH_BASE[symbol - 257] + self.bits(LENGTH_EXTRA[symbol - 257])
                code = self.symbol(distance)
                if code > 29:
                    raise ValueError('deflate')
                back = DISTANCE_BASE[code] + self.bits(DISTANCE_EXTRA[code])
                if back > len(self.out) or length > self.size - len(self.out):
                    raise ValueError('bounds')
                for _ in range(length):
                    self.put(self.out[-back])

    def run(self):
        final = 0
        while not final:
            final, kind = self.bits(1), self.bits(2)
            self.block(*self.trees(kind))
        if (self.at + 7) // 8 != len(self.data):
            raise ValueError('deflate')
        if len(self.out) != self.size:
            raise ValueError('bounds')
        return bytes(self.out)

    def outcome(self):
        try:
            return 0, self.run(), ''
        except ValueError as error:
            return 1, None, str(error)


CYCLES_CPP = """#include "platform/hw.hpp"
extern "C" unsigned long long read_cycles() {
    unsigned int low, high;
    XYF_CYCLES(low, high);
    return (unsigned long long)high << 32 | low;
}
"""


@pytest.mark.gate
@pytest.mark.toolchain
class CyclesTests(unittest.TestCase):
    def test_the_low_half_wraps_between_the_reads(self):
        """The counter is 64 bits in two registers. Wherever its low half wraps, the time read is one that the counter
        had during the read, also if reading CYCLES latches CYCLES2."""
        with tempfile.TemporaryDirectory(prefix='xyf-cycles-') as tmp:
            (Path(tmp) / 'cycles.cpp').write_text(CYCLES_CPP)
            commands = [
                [
                    'g++',
                    '-mcpu=bf707',
                    '-Os',
                    '-ffreestanding',
                    '-I',
                    REPO / 'target',
                    '-c',
                    'cycles.cpp',
                    '-o',
                    'cycles.o',
                ],
                ['ld', '-Ttext', hex(CODE), '-e', hex(CODE), '-o', 'cycles.elf', 'cycles.o'],
                ['objdump', '-d', 'cycles.elf'],
            ]
            listing = blackfin(self, commands, Path(tmp))[-1][1]
        cpu, wrap, latch = Blackfin(listing), 5 << 32, {}
        for latched in (False, True):
            for before in range(40):
                start = wrap - before
                now = lambda start=start: start + cpu.steps

                def low(now=now):
                    latch['high'] = now() >> 32
                    return now()

                cpu.special = {
                    'CYCLES': low,
                    'CYCLES2': lambda now=now, latched=latched: latch['high'] if latched else now() >> 32,
                }
                with self.subTest(before=before, latched=latched):
                    cpu.call(symbols(listing)['_read_cycles'])
                    time = cpu.r['R1'] << 32 | cpu.r['R0']
                    self.assertTrue(start <= time <= now(), hex(time))


@pytest.mark.gate
@pytest.mark.toolchain
class BlackfinAssemblyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory(prefix='xyf-assembly-') as tmp:
            work = Path(tmp)
            commands = [
                ['as', '-mcpu=bf707', '-o', 'inflate.o', REPO / 'native/inflate_blackfin.s'],
                ['as', '-mcpu=bf707', '-o', 'crc32.o', REPO / 'target/platform/crc32_blackfin.s'],
                ['g++', *FLAGS, '-I', REPO / 'target', '-S', REPO / 'target/platform/crc32.cpp', '-o', 'tables.s'],
                ['as', '-mcpu=bf707', '-o', 'tables.o', 'tables.s'],
                [
                    *('ld', '-Ttext', hex(CODE), '--section-start=.boot_zero=' + hex(LITERALS), '-e', hex(CODE)),
                    *('-o', 'all.elf', 'inflate.o', 'crc32.o', 'tables.o'),
                ],
                ['objcopy', '-R', '.boot_zero', '-O', 'binary', 'all.elf', 'all.bin'],
                ['objdump', '-d', 'all.elf'],
            ]
            cls.listing = blackfin(cls('test_crc32'), commands, work)[-1][1]
            cls.image = (work / 'all.bin').read_bytes()
            cls.blackfin = Blackfin(cls.listing)  # one for all: decoding the instructions costs more than running them

    def cpu(self):
        cpu = self.blackfin
        cpu.mem = bytearray(len(cpu.mem))
        cpu.mem[CODE : CODE + len(self.image)] = self.image
        cpu.constants = (CODE, CODE + len(self.image))
        return cpu

    def inflate(self, data, size, skew=0):
        return Inflate(self.cpu(), symbols(self.listing)['_xyf_inflate_run'], data, size, skew)

    def test_crc32(self):
        cpu, data = self.cpu(), random.Random(32).randbytes(1024)
        tables = (LITERALS, LITERALS + 4 * 1024)
        cpu.reads = cpu.writes = [tables]
        cpu.call(symbols(self.listing)['__ZN3xyf3crc11make_tablesEv'])
        wanted = [
            zlib.crc32(bytes([byte, *bytes(zeros)]), 0xFFFFFFFF) ^ 0xFFFFFFFF
            for zeros in range(4)
            for byte in range(256)
        ]
        self.assertEqual(list(struct.unpack_from('<1024I', cpu.mem, LITERALS)), wanted)
        cpu.writes = []
        cpu.mem[INPUT : INPUT + len(data)] = data
        rng, reference = random.Random(4), xyf_hosttest.module('crc32')
        for _ in range(60):
            first, words, start = rng.randrange(64), rng.randint(1, rng.choice((4, 192))), rng.getrandbits(32)
            entry, part = symbols(self.listing)['_xyf_crc32_words'], data[4 * first : 4 * (first + words)]
            cpu.reads = [tables, (INPUT + 4 * first, INPUT + 4 * (first + words))]
            running = cpu.call(entry, start ^ 0xFFFFFFFF, INPUT + 4 * first, words, LITERALS) ^ 0xFFFFFFFF
            self.assertEqual(running, reference.update(start, part))
            self.assertEqual(running, zlib.crc32(part, start))

    def test_streams(self):
        rng = random.Random(1951)
        letters = bytes(rng.choice(b'abcdefghijklmnopqrstuvwxyz') for _ in range(1500))
        cases = {
            'long codes': bytes(min(255, int(rng.expovariate(0.06))) for _ in range(3000)),
            'the window wraps': letters + b'a' * 30000 + letters * 2,
            'overlapping matches': letters[:500] + b'xyz' * 300 + letters[500:700] + b'a' * 600 + letters[700:1000],
        }
        for name, raw in cases.items():
            for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED):
                with self.subTest(name, strategy=strategy):
                    packer = zlib.compressobj(9, zlib.DEFLATED, -15, 9, strategy)
                    work = self.inflate(packer.compress(raw) + packer.flush(), len(raw))
                    self.assertEqual(work.run(), raw)
                    self.assertGreater(work.by_assembly, len(raw) * 0.6)

    def test_random_and_damaged_streams_end_as_in_c(self):
        rng, reference, ends = random.Random(1952), xyf_hosttest.module('zip'), {}
        for case in range(150):
            size, letters = rng.randint(1, 1200), rng.choice((2, 20, 256))
            raw = bytearray()
            while len(raw) < size:
                back = rng.randint(1, len(raw) or 1)
                raw += (
                    raw[-back:][: rng.randint(3, 80)] if raw and rng.random() < 0.3 else bytes([rng.randrange(letters)])
                )
            packer = zlib.compressobj(9, zlib.DEFLATED, -15, 9, rng.choice((zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED)))
            data = bytearray(packer.compress(bytes(raw)) + packer.flush())
            if case % 3:  # behind the block's header, which this file does not check
                for _ in range(rng.randint(1, 3)):
                    data[rng.randrange(min(100, len(data) - 1), len(data))] ^= 1 << rng.randrange(8)
            if case % 6 == 5:
                del data[rng.randrange(min(100, len(data) - 1), len(data)) :]
            with self.subTest(case):
                wanted, plain, status = reference.run('raw', bytes(data), [str(len(raw))])
                code, out, error = self.inflate(bytes(data), len(raw), rng.randrange(16)).outcome()
                self.assertEqual((code, error), (wanted, status.decode().strip()))
                if not code:
                    self.assertEqual(out, plain)
                ends[error] = ends.get(error, 0) + 1
        self.assertEqual(set(ends), {'', 'deflate', 'bounds', 'truncated'}, ends)

    def crafted(self, symbols, error, room=100, before=b'', lengths=FIXED):
        """One block of these literals, symbols without more and (length symbol, distance code, its extra bits), behind
        an output that already holds `before`. What comes out before the block's end or the error must be right."""
        trees = [codes(kind) for kind in lengths]
        literal, distance = ({s: format(c, '0%db' % n)[::-1] for (c, n), s in tree.items()} for tree in trees)
        bits, wanted = '', bytearray(before)
        for item in symbols:
            if isinstance(item, str):  # bits that are no code
                bits += item
            elif isinstance(item, int):
                bits += literal[item]
                wanted += bytes([item] if item < 256 else [])
            else:
                symbol, code, extra = item
                bits += literal[symbol] + distance[code]
                if code < 30:
                    n = DISTANCE_EXTRA[code]
                    bits += format(extra, '0%db' % n)[::-1] if n else ''
                    for _ in range(LENGTH_BASE[symbol - 257]):
                        wanted += wanted[-DISTANCE_BASE[code] - extra :][:1]
        data = int((bits + '0' * 200)[::-1], 2).to_bytes(len(bits) // 8 + 26, 'little')
        work = self.inflate(data, len(before) + room)
        work.out += before
        for at in range(max(0, len(before) - 32768), len(before)):
            work.cpu.mem[WINDOW + (at & 32767)] = before[at]
        if error:
            with self.assertRaisesRegex(ValueError, error):
                work.block(*trees)
            self.assertEqual(work.out, wanted[: len(work.out)])
        else:
            work.block(*trees)
            self.assertEqual(work.out, wanted)
        return work

    def test_the_room_ends(self):
        for room in range(1, 6):
            with self.subTest('literals', room=room):
                self.assertEqual(len(self.crafted([*b'abcdefghijkl', 256], 'bounds', room).out), room)
        for symbol, length in ((257, 3), (258, 4), (264, 10)):
            with self.subTest('a match', length=length):
                stream = [*b'abc', (symbol, 2, 0), 256]
                self.crafted(stream, 'bounds', 3 + length - 1)
                self.assertGreater(self.crafted(stream, '', 3 + length).by_assembly, 3)

    def test_a_match_before_the_output_is_handed_back(self):
        self.crafted([*b'a', (257, 1, 0), 256], 'bounds')

    def test_a_match_across_the_windows_end(self):
        before = random.Random(5).randbytes(32768 + 5)  # five bytes behind the window's start
        for back in range(6, 13):
            code = max(k for k in range(30) if DISTANCE_BASE[k] <= back)
            for symbol in (257, 258, 259):
                with self.subTest(back=back, length=symbol - 254):
                    self.crafted([(symbol, code, back - DISTANCE_BASE[code]), *b'xyz', 256], '', before=before)

    def test_symbols_without_a_meaning(self):
        for symbol in (286, 287):
            with self.subTest(symbol):
                self.crafted([*b'abc', symbol, 256], 'deflate')
        for code in (30, 31):
            with self.subTest(distance=code):
                self.crafted([*b'abc', (257, code, 0), 256], 'deflate')

    def test_bits_that_are_no_code(self):
        only_end = [0] * 256 + [1], [1]
        self.crafted(['1', 256], 'deflate', lengths=only_end)
        letters = [0] * 97 + [1] + [0] * 158 + [2, 2]  # a, the end and length 3; the one distance is 0
        self.crafted([97, 97, 257, '1', 256], 'deflate', lengths=(letters, [1]))

    def test_the_longest_distances(self):
        # 15 bits of code and 13 more, at every count of bits left in the register
        letters = [0] * 97 + [1, 2] + [0] * 157 + [3, 3]
        distances = [*range(1, 15)] + [0] * 14 + [15, 15]
        before = random.Random(6).randbytes(32767)
        for first in range(32):
            with self.subTest(first):
                stream = [*b'a' * first, (257, 29, 0x1555 + first), *b'abbaabab' * 3, (257, 28, 0xAAA), *b'ab', 256]
                self.crafted(stream, '', before=before, lengths=(letters, distances))


if __name__ == '__main__':
    unittest.main()
