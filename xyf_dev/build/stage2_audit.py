"""Stage-2 image audits for xyf_build.py: the freestanding image at its window, and what its code and data
may address."""

import re
import struct

from . import xyf_stage2 as S2
from .build_formats import elf32, require

# Stage 2's load window (target/boot/stage2.hpp): above the wide stack with a 48 KiB gap.
STAGE2_WINDOW = (0x8AB90000, 0x8AC00000)
STAGE2_ENTER = 'xyf_stage2_enter'  # the one register jump stage 1 may make (target/boot/stage2_enter.s)


def stage2_enter_sites(listing):
    """Register calls/jumps inside the stage-2 trampoline (must be exactly one)."""
    count, function = 0, None
    for line in listing.splitlines():
        named = re.match(r'^[0-9a-f]{8} <(.+)>:$', line)
        if named:
            function = named.group(1)
        elif function == STAGE2_ENTER and re.search(r'(?:call|jump) \((p[0-5])\)', line):
            count += 1
    return count


def foreign_ranges(image_bytes):
    """Where stage 2 may not point: stock code/data, L1, MMIO, core MMRs, SDRAM outside the image
    (above it, rounded up to 64 KiB, as a high-half load can only express)."""
    return (
        (0x08000000, 0x08100000),
        (0x11800000, 0x11C00000),
        (0x20000000, 0x30000000),
        (0x80000000, STAGE2_WINDOW[0]),
        ((STAGE2_WINDOW[0] + image_bytes + 0xFFFF) & ~0xFFFF, 0x90000000),
        (0xFFC00000, 0xFFFF0000),
    )


def scan_words(sections, foreign):
    """No foreign address in any aligned word of .rodata and .data."""
    for name in ('.rodata', '.data'):
        section = sections.get(name)
        if not section or not section['data']:
            continue
        data = section['data']
        for at in range(0, len(data) - 3, 4):
            value = struct.unpack_from('<I', data, at)[0]
            require(
                not any(lo <= value < hi for lo, hi in foreign),
                'Stage 2 data holds a foreign address %#x at %#x' % (value, section['address'] + at),
            )


def check_stage2_image(out):
    """Stage 2: freestanding image at the window, packed file consistent."""
    sections, symbols = elf32((out / 'stage2.elf').read_bytes())
    image = (out / 'stage2.bin').read_bytes()
    require(not sections.get('.bss', {}).get('size', 0), 'Stage 2 has BSS')
    require(symbols['xyf_stage2_main']['value'] == STAGE2_WINDOW[0], 'Stage 2 entry is not at the window start')
    require(STAGE2_WINDOW[0] + len(image) <= STAGE2_WINDOW[1], 'Stage 2 exceeds its window')
    packed = (out / 'main.xys2').read_bytes()
    info = S2.inspect(packed)
    require(
        packed[S2.HEADER_BYTES :] == image
        and int(info['load_address'], 16) == STAGE2_WINDOW[0]
        and int(info['entry'], 16) == STAGE2_WINDOW[0],
        'Packed stage 2 differs from its image',
    )
    listing = (out / 'stage2.asm').read_text().lower()
    # Only its own code and data: no stock entry or other absolute address loads,
    # no direct calls outside the image; register calls are the ABI services.
    for m in re.finditer(r'(?:call|jump(?:\.[sl])?) 0x([0-9a-f]+)', listing):
        target = int(m.group(1), 16)
        require(
            STAGE2_WINDOW[0] <= target < STAGE2_WINDOW[0] + len(image), 'Stage 2 calls outside itself: ' + hex(target)
        )
    # Addresses are built with a high-half load (objdump's combined comment is
    # a heuristic, so judge the high half): none may point at stock code/data,
    # L1, MMIO, core MMRs or SDRAM outside the image. Small values (0x1 << 16)
    # are plain constants.
    foreign = foreign_ranges(len(image))
    for m in re.finditer(r'\b[a-z][a-z0-9]*\.h = 0x([0-9a-f]{1,4});', listing):
        high = int(m.group(1), 16) << 16
        require(not any(lo <= high < hi for lo, hi in foreign), 'Stage 2 builds a foreign address ' + hex(high))
    # No such address in its data either (every aligned word of .rodata and .data).
    scan_words(sections, foreign)
    return info
