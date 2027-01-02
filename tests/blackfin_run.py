"""A small Blackfin interpreter for test_blackfin_assembly.py: runs one function of an objdump listing
(`bfin-elf-objdump -d`) over a flat memory, so its results are checked on the host. It knows only the instructions
those files use and stops on any other, and on a load or store that is not aligned or outside the given ranges. No timing: cycles are measured on the device."""

import re
from itertools import pairwise

M = 0xFFFFFFFF
LINE = re.compile(r'^\s*([0-9a-f]+):\t(?:[0-9a-f]{2} )+\s*\t(.*)$')
REG = r'(?:[RPIMBL][0-7]|SP|FP|LC[01])'
STACK, RETURN = 0x7F0000, 0xFFFFFFF0


def signed(v):
    return v - (1 << 32) if v & 0x80000000 else v


def address(text):
    """(base register, offset, after) of the inside of [...]: after is the post-modify step (a number or an M/P register)."""
    text = text.strip()
    if m := re.fullmatch(r'(%s)' % REG, text):
        return m[1], 0, 0
    if m := re.fullmatch(r'(%s)\s*(\+\+|--)' % REG, text):
        return m[1], 0, m[2]
    if m := re.fullmatch(r'(%s)\s*\+\+\s*(%s)' % (REG, REG), text):
        return m[1], 0, m[2]
    if m := re.fullmatch(r'(%s)\s*\+?\s*(-?0x[0-9a-f]+)' % REG, text):
        return m[1], int(m[2], 16), 0
    raise ValueError('address [%s]' % text)


class Blackfin:
    def __init__(self, listing, memory=1 << 23):
        self.code = {}
        for line in listing.splitlines():
            if m := LINE.match(line):
                text = re.sub(r'\s*(;|/\*.*)\s*.*$', '', m[2].split('/*')[0]).strip()
                self.code[int(m[1], 16)] = text
        order = sorted(self.code)
        self.next = dict(pairwise(order))
        self.compiled = {}
        self.steps = 0
        self.mem = bytearray(memory)
        self.reads, self.writes = [], []  # the caller's (first, end) ranges; the stack comes on top
        self.special = {}  # a register of the processor (CYCLES) -> what reads it
        self.unaligned = (0, 0)  # the one range words are loaded from at any address

    def check(self, at, size, ranges):
        if at % size and not self.unaligned[0] <= at < self.unaligned[1]:
            raise AssertionError('%d bytes at %#x: not aligned' % (size, at))
        for first, end in (*ranges, (STACK - 256, STACK + 32)):
            if first <= at and at + size <= end:
                return
        raise AssertionError('%d bytes at %#x: out of bounds' % (size, at))

    def load(self, at, size):
        self.check(at, size, self.reads)
        return int.from_bytes(self.mem[at : at + size], 'little')

    def store(self, at, size, value):
        self.check(at, size, self.writes)
        self.mem[at : at + size] = (value & ((1 << 8 * size) - 1)).to_bytes(size, 'little')

    def call(self, entry, *args):
        """Runs the function at entry (up to three arguments in R0..R2, more on the stack); R0. The registers a
        function must keep and the stack pointer are checked."""
        r = self.r = {'%s%d' % (k, i): 0xDEAD0000 + 16 * ord(k) + i for k in 'RPIMB' for i in range(8)}
        r.update({'L%d' % i: 0 for i in range(4)}, SP=STACK, FP=0xDEADF000, RETS=RETURN, CC=0, LC0=0, LC1=0)
        for i, a in enumerate(args):
            if i < 3:
                r['R%d' % i] = a & M
            else:
                self.store(STACK + 4 * i, 4, a)
        kept = {k: r[k] for k in ('R4', 'R5', 'R6', 'R7', 'P3', 'P4', 'P5', 'FP', 'SP', 'L0', 'L1', 'L2', 'L3')}
        loops, pc, self.steps = {}, entry, 0
        self.loops = loops
        while pc != RETURN:
            step = self.compiled.get(pc) or self.compiled.setdefault(pc, self.compile(self.code[pc]))
            self.steps += 1
            self.jump = None
            for write in [w for part in step for w in part(r)]:  # every read before any write
                write()
            if self.jump is None:
                following = self.next[pc]
                for name in ('LC1', 'LC0'):
                    begin, end = loops.get(name, (0, -1))
                    if pc == end and r[name]:
                        r[name] -= 1
                        if r[name]:
                            following = begin
                            break
                pc = following
            else:
                pc = self.jump
        lost = {k: hex(r[k]) for k, v in kept.items() if r[k] != v}
        if lost:
            raise AssertionError('registers not kept: %s' % lost)
        return r['R0']

    def compile(self, text):
        return [self.part(p.strip()) for p in text.split('||') if p.strip() not in ('NOP', 'MNOP')]

    def part(self, t):
        def put(name, f):
            def run(r):
                value = f(r) & M
                return [lambda: r.__setitem__(name, value)]

            return run

        def go(target):
            self.jump = target

        def leave(r):
            sp, fp, rets = r['FP'] + 8, self.load(r['FP'], 4), self.load(r['FP'] + 4, 4)
            return [lambda: r.update(SP=sp, FP=fp, RETS=rets)]

        def link(size):
            def run(r):
                sp = r['SP']
                self.store(sp - 4, 4, r['RETS'])
                self.store(sp - 8, 4, r['FP'])
                return [lambda: r.update(FP=sp - 8, SP=sp - 8 - size)]

            return run

        if t == 'RTS':
            return lambda r: [lambda: go(r['RETS'])]
        if t == 'UNLINK':
            return leave
        if m := re.fullmatch(r'LINK (0x[0-9a-f]+)', t):
            return link(int(m[1], 16))
        if m := re.fullmatch(r'(\[--SP\] = )?\(R7:(\d), P5:(\d)\)( = \[SP\+\+\])?', t):
            names = ['P%d' % i for i in range(int(m[3]), 6)] + ['R%d' % i for i in range(int(m[2]), 8)]

            def push(r):
                sp = r['SP'] - 4 * len(names)
                for i, n in enumerate(names):
                    self.store(sp + 4 * i, 4, r[n])
                return [lambda: r.update(SP=sp)]

            def pop(r):
                sp = r['SP']
                new = {n: self.load(sp + 4 * i, 4) for i, n in enumerate(names)}
                return [lambda: r.update(new, SP=sp + 4 * len(names))]

            return push if m[1] else pop
        if m := re.fullmatch(
            r'LSETUP\s*\((0x[0-9a-f]+) <.*?>, (0x[0-9a-f]+) <.*?>\) (LC[01])(?: = (P\d)(\s*>> 0x1)?)?', t
        ):
            begin, end, name, count, half = int(m[1], 16), int(m[2], 16), m[3], m[4], bool(m[5])

            def setup(r):
                value = r[count] >> half if count else r[name]
                return [lambda: (r.__setitem__(name, value), self.loops.__setitem__(name, (begin, end)))]

            return setup
        if m := re.fullmatch(r'(IF !?CC )?JUMP(?:\.\w)? (0x[0-9a-f]+) <.*?>(?: \(BP\))?', t):
            want, target = {None: None, 'IF CC ': 1, 'IF !CC ': 0}[m[1]], int(m[2], 16)
            return lambda r: [lambda: go(target)] if want is None or r['CC'] == want else []
        if m := re.fullmatch(r'CC = (\w+) (==|<=|<) (\w+)(?: \((?:X|IU)\))?', t):
            read, unsigned = self.value, '(IU)' in t
            a, b = read(m[1]), read(m[3])
            compare = {'==': int.__eq__, '<': int.__lt__, '<=': int.__le__}[m[2]]
            order = (lambda v: v) if unsigned else signed
            return put('CC', lambda r: int(compare(order(a(r) & M), order(b(r) & M))))
        # memory
        size = {'': 4, 'W': 2, 'B': 1}
        if m := re.fullmatch(r'\[--SP\] = (%s)' % REG, t):
            return lambda r: [lambda at=r['SP'] - 4, value=r[m[1]]: (self.store(at, 4, value), r.__setitem__('SP', at))]
        if m := re.fullmatch(r'(%s) = (W|B|)\s*\[(.*)\](?: \((Z|X)\))?' % REG, t):
            name, n, (base, offset, after), extend = m[1], size[m[2]], address(m[3]), m[4]

            def read(r):
                at = r[base]
                value = self.load((at + offset) & M, n)
                if extend == 'X' and value >> (8 * n - 1):
                    value |= M ^ ((1 << 8 * n) - 1)
                new = at + self.step(r, after, n)
                return [lambda: r.__setitem__(name, value)] + ([lambda: r.__setitem__(base, new & M)] if after else [])

            return read
        if m := re.fullmatch(r'(W|B|)\s*\[(.*)\] = (%s)' % REG, t):
            n, (base, offset, after), name = size[m[1]], address(m[2]), m[3]

            def write(r):
                at, value = r[base], r[name]
                new = at + self.step(r, after, n)
                done = [lambda: self.store((at + offset) & M, n, value)]
                return done + ([lambda: r.__setitem__(base, new & M)] if after else [])

            return write
        # register arithmetic
        if m := re.fullmatch(r'(%s) (\+|-|<<|>>)= (\w+|-?0x[0-9a-f]+)(?: \(\w+\))?' % REG, t):
            t = '%s = %s %s %s' % (m[1], m[1], m[2], m[3])
        if m := re.fullmatch(r'(%s) = EXTRACT\s*\((R\d), (R\d)\.([LH])\) \(Z\)' % REG, t):
            source, control, high = m[2], m[3], 16 * (m[4] == 'H')

            def extract(r):
                c = r[control] >> high
                return r[source] >> (c >> 8 & 31) & ((1 << (c & 31)) - 1)

            return put(m[1], extract)
        if m := re.fullmatch(r'(R\d) = (R\d)\.([BL]) \(Z\)', t):
            return put(m[1], lambda r: r[m[2]] & (0xFF if m[3] == 'B' else 0xFFFF))
        if m := re.fullmatch(r'(R\d) = LSHIFT (R\d) BY (R\d)\.L', t):  # the low six bits, signed: right if negative
            return put(m[1], lambda r: r[m[2]] << n if (n := r[m[3]] & 63) < 32 else r[m[2]] >> 64 - n)
        if m := re.fullmatch(r'(R\d) = MIN\s*\((R\d), (R\d)\)', t):
            return put(m[1], lambda r: min(signed(r[m[2]]), signed(r[m[3]])))
        if m := re.fullmatch(r'BITSET\s*\((R\d), (0x[0-9a-f]+)\)', t):
            return put(m[1], lambda r: r[m[1]] | 1 << int(m[2], 16))
        if m := re.fullmatch(r'CC = BITTST\s*\((R\d), (0x[0-9a-f]+)\)', t):
            return put('CC', lambda r: r[m[1]] >> int(m[2], 16) & 1)
        if m := re.fullmatch(r'(R\d) = ?([-~]) ?(R\d)', t):
            return put(m[1], lambda r: -r[m[3]] if m[2] == '-' else ~r[m[3]])
        if m := re.fullmatch(r'(%s) = (P\d|FP) \+ \((P\d|FP) << (0x[12])\)' % REG, t):
            n = int(m[4], 16)
            return put(m[1], lambda r: r[m[2]] + (r[m[3]] << n))
        if m := re.fullmatch(r'(%s)\.([LH]) = (0x[0-9a-f]+)' % REG, t):
            value, high = int(m[3], 16), m[2] == 'H'
            return put(m[1], lambda r: value << 16 | r[m[1]] & 0xFFFF if high else r[m[1]] & 0xFFFF0000 | value)
        if m := re.fullmatch(r'(%s) = (\S+) (\+|-|\^|&|\||<<|>>) (\S+)(?: \(NS\))?' % REG, t):
            a, b = self.value(m[2]), self.value(m[4])
            f = {
                '+': lambda x, y: x + y,
                '-': lambda x, y: x - y,
                '^': lambda x, y: x ^ y,
                '&': lambda x, y: x & y,
                '|': lambda x, y: x | y,
                '<<': lambda x, y: x << y if y < 32 else 0,
                '>>': lambda x, y: (x & M) >> y if y < 32 else 0,
            }[m[3]]
            return put(m[1], lambda r: f(a(r), b(r)))
        if m := re.fullmatch(r'(R\d) = (CYCLES2?)', t):
            return put(m[1], lambda r: self.special[m[2]]())
        if m := re.fullmatch(r'(%s) = (\S+)(?: \([XZ]\))?' % REG, t):
            return put(m[1], self.value(m[2]))
        raise NotImplementedError(t)

    @staticmethod
    def step(r, after, size):
        return {'++': size, '--': -size}.get(after) or (signed(r[after]) if after else 0)

    @staticmethod
    def value(text):
        if re.fullmatch(REG, text):
            return lambda r: r[text]
        number = int(text, 16)
        return lambda r: number


def symbols(listing):
    """name -> address of each function in the listing."""
    return {m[2]: int(m[1], 16) for m in re.finditer(r'^([0-9a-f]+) <(\w+)>:$', listing, re.M)}
