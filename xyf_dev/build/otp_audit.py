"""Instruction and data rules for the product's narrowly scoped OTP reader."""

import re
import struct
import zlib

from .build_formats import require

BOOT_ROM = (0x04000000, 0x04100000)
OTP_CALLS = {'04000048', '04000054'}
OTP_READ, OTP_INIT, OTP_INIT_FLAG = 0x04000048, 0x04000054, 0x11B01650
TFW_CHECK_RUN = '__ZN12_GLOBAL__N_113tfw_check_runEPKcPh'
INSTALL_KEY = '__ZN11usb_service11install_keyERN8xyf_core6crypto6Aes256EPh'  # usb_menu_install.cpp: the image's check
PACKED = ('font_data_deflated', 'shapes_deflated')  # target/ui/assets.ipp
OLD_READERS = ('read_update_key', 'stock121_otp_provider', 'stock_key_provider', 'stock_otp_prepare', 'stock_otp_read')


def check_otp_data(sections, symbols):
    """Stored pointers cannot bypass the instruction/caller audit. No ROM table entry or OTP-provider
    address may occur in an aligned data word. Functions include interior addresses, not just entry points.
    The keys' legitimate callbacks are built by tfw_check_run's instructions, never stored in static data."""
    for name in ('.rodata', '.data'):
        if section := sections.get(name):
            check_otp_words(section['data'], 4, symbols, name, section['address'])


def check_packed_otp_data(sections, symbols):
    """The same for what the image holds deflated, as it is unpacked and at any place. Every array named so is one of
    PACKED, so a new one is added here."""
    found = {name: s for name, s in symbols.items() if '_deflated' in name}
    require(
        len(found) == len(PACKED) and all(any(array in name for name in found) for array in PACKED),
        'Deflated arrays differ: ' + ', '.join(sorted(found)),
    )
    section = sections['.rodata']
    for name, symbol in found.items():
        at = symbol['value'] - section['address']
        inflate = zlib.decompressobj(-15)
        data = inflate.decompress(section['data'][at : at + symbol['size']])
        require(data and inflate.eof and not inflate.unused_data, 'Not one whole deflate stream: ' + name)
        check_otp_words(data, 1, symbols, name, 0)


def check_otp_words(data, step, symbols, name, address):
    protected = [
        (s['value'], s['value'] + max(1, s.get('size', 0))) for name, s in symbols.items() if '8otp_keys' in name
    ]
    for at in range(0, len(data) - 3, step):
        value = struct.unpack_from('<I', data, at)[0]
        require(
            not (0x04000000 <= value < 0x04000200),
            'Stored boot-ROM entry in %s at %#x' % (name, address + at),
        )
        require(
            not any(lo <= value < hi for lo, hi in protected),
            'Stored otp_keys address in %s at %#x' % (name, address + at),
        )


def function_bodies(listing):
    """{function label: [its lines]} of an objdump listing."""
    bodies, current = {}, None
    for line in listing.splitlines():
        m = re.match(r'^[0-9a-f]{8} <(.+)>:$', line)
        if m:
            current = m.group(1)
            bodies[current] = []
        elif current is not None:
            bodies[current].append(line)
    return bodies


def overwritten_half(lines, index, reference):
    """A first-half annotation is stale if the other half is overwritten before any use. Never for FP, which LINK and
    UNLINK use and set unnamed: its annotations all count. A call between the halves is no use of a register that
    calls preserve, unless it goes through that register."""
    code = lines[index].split('/*', 1)[0]
    half = HALF.search(code.lower())
    if reference.search(code) or not half:
        return False
    reg, which, _ = half.groups()
    mentions = re.compile(r'\b%s\b' % reg)
    for line in lines[index + 1 :]:
        code = line.split('/*', 1)[0].lower()
        if re.search(r'\bcall\b', code) and reg in PRESERVED and not mentions.search(code):
            continue
        if re.search(r'\b(?:jump|call|rts|rti)\b', code):
            return False
        next_half = HALF.search(code)
        if mentions.search(code):
            return bool(next_half and next_half[1] == reg and next_half[2] != which)
    return False


PRESERVED = {'r4', 'r5', 'r6', 'r7', 'p3', 'p4', 'p5'}  # over a call (the Blackfin ABI)
HALF = re.compile(r'\b([pr][0-7])\.([hl]) = (?:0x)?([0-9a-f]+);')
LOADED = re.compile(r'\b([pr][0-7]|fp)\.([hl]) = (?:0x)?([0-9a-f]+);')
ASSIGN = re.compile(r'\b([pr][0-7]|fp)(?:\.[hl])? =')


def loaded_values(lines):
    """32-bit constants a function body builds in a register from its two 16-bit halves (in either
    order, in straight-line code, nothing else written to the register between). objdump's own =0x comment
    cannot be used: on the first half it shows the register's stale other half, and it drops
    leading zeros (P2=0x4000048)."""
    values, halves = set(), {}
    for line in lines:
        code = (line.split('\t')[2] if line.count('\t') >= 2 else '').split('/*')[0].lower()
        if re.search(r'\b(?:jump|call|rts|rti)\b', code):
            halves = {}  # halves pair up only in straight-line code
            continue
        half = LOADED.search(code)
        if half:
            reg, which, value = half.group(1), half.group(2), int(half.group(3), 16)
            known = halves.setdefault(reg, {})
            known[which] = value & 0xFFFF
            if len(known) == 2:
                values.add(known['h'] << 16 | known['l'])
            continue
        for reg in ASSIGN.findall(code):
            halves.pop(reg, None)
    return values


class ModuleListing:
    """Index one original-case objdump listing for all the checks in one verification."""

    def __init__(self, text):
        self.text = text
        self.loaders = {}
        self.references = []
        for name, lines in function_bodies(text).items():
            for address in loaded_values(lines):
                self.loaders.setdefault(address, set()).add(name)
            # Only lines with a label can refer to a symbol. Keep the whole body for overwritten_half.
            for i, line in enumerate(lines):
                if '<' in line:
                    self.references.append((name, lines, i))

    def referencing_symbols(self, part):
        """Functions referring to labels containing part, excluding branches within those functions."""
        reference = re.compile(r'<[^>]*%s[^>]*>' % re.escape(part))
        return {
            name
            for name, lines, i in self.references
            if part not in name and reference.search(lines[i]) and not overwritten_half(lines, i, reference)
        }

    def rom_references(self):
        """Boot-ROM addresses the module builds in a register, as 8-digit hex."""
        return {'%08x' % a for a in self.loaders if BOOT_ROM[0] <= a < BOOT_ROM[1]}


def check_otp_rules(raw, symbols):
    """tfw.check's OTP provider: the ROM read and init are each loaded by one stock<> wrapper of
    target/platform/otp_keys.cpp, those wrappers and the init flag are used only inside otp_keys, and the
    provider's functions are reached only from the tfw.check handler and the install's check."""
    old = [name for name in symbols if any(reader in name for reader in OLD_READERS)]
    require(not old, 'Old update-key reader linked: ' + ', '.join(sorted(old)))
    for address in (OTP_READ, OTP_INIT):
        users = raw.loaders.get(address, set())
        require(len(users) == 1, 'ROM OTP entry %08x loaded by %d functions' % (address, len(users)))
        wrapper = next(iter(users))
        require(
            '8otp_keys' in wrapper and 'stockILj%dE' % address in wrapper,
            'ROM OTP entry %08x loaded outside otp_keys stock<>: %s' % (address, wrapper),
        )
        outside = {u for u in raw.referencing_symbols(wrapper) if '8otp_keys' not in u}
        require(not outside, 'ROM OTP wrapper reached outside otp_keys: ' + ', '.join(sorted(outside)))
    flag = raw.loaders.get(OTP_INIT_FLAG, set())
    require(
        flag and all('8otp_keys' in n for n in flag), 'OTP init flag used outside otp_keys: ' + ', '.join(sorted(flag))
    )
    callers = raw.referencing_symbols('8otp_keys')
    require(
        callers == {TFW_CHECK_RUN, INSTALL_KEY},
        'OTP provider reached outside the tfw.check handler and the install: ' + ', '.join(sorted(callers)),
    )
