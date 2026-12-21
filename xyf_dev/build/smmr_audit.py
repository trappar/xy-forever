"""System MMR read audit for xyf_build.py (#314): ADSP-BF70x anomaly 19000058, "System MMR Reads Can Cause Core
Hang". Every system MMR read in our own code is the padded load of target/platform/smmr.hpp: NOPs on both sides, the
load on an 8-byte boundary. The compiler does not know the rule, so the linked image is checked."""

import re

from .build_formats import require

SMMR = (0x20000000, 0x30000000)  # system MMR space; core MMRs (0x1fc0_0000 up) are not affected
LOOK_BACK = 12  # instructions, straight-line (as xyf_build.call_targets)

_LINE = re.compile(r'^([0-9a-f]{8}):\t(?:[0-9a-f]{2} )+\s*\t([^\t]*)(?:\t+/\*(.*)\*/)?')
_LOAD = re.compile(r'^r[0-7] = (?:w ?|b ?)?\[(p[0-5])( ?\+ ?[^\]]+)?\]')
_STOP = re.compile(r'^(?:rts|rti|rtx|jump)\b')


def smmr_read_faults(listing):
    """What breaks the rule in an objdump listing, as text lines (none: the listing passes):
    - a padded load (a NOP before it, three after) that is not on an 8-byte boundary;
    - a load through a pointer register that the lines just before set to a system MMR address, without the
      padding (straight-line look-back only: an address that comes from memory or a call is the source test's,
      tests/test_smmr_reads.py)."""
    faults = []
    code = []  # (address, instruction, annotation), per function
    for line in listing.lower().splitlines() + ['00000000 <end>:']:
        if line.endswith('>:'):
            faults += _function_faults(code)
            code = []
            continue
        m = _LINE.match(line)
        if m:
            code.append((int(m.group(1), 16), m.group(2).strip(), m.group(3) or ''))
        elif line.strip() == '...':  # objdump folds 8 or more zero bytes: a run of four or more NOPs
            code += [(0, 'nop;', '')] * 4
    return faults


def _function_faults(code):
    faults = []
    for i, (address, instruction, _) in enumerate(code):
        load = _LOAD.match(instruction)
        if not load:
            continue
        reg = load.group(1)
        nops = [c[1].startswith('nop') for c in code[max(0, i - 1) : i] + code[i + 1 : i + 4]]
        padded = len(nops) == 4 and all(nops) and not load.group(2)
        if padded:
            if address % 8:
                faults.append('%08x: the padded load is not on an 8-byte boundary' % address)
            continue
        for _, previous, note in reversed(code[max(0, i - LOOK_BACK) : i]):
            if _STOP.match(previous):
                break
            if previous.startswith(reg + '.l = '):
                value = re.search(reg + r'=0x([0-9a-f]+)', note)
                if value and SMMR[0] <= int(value.group(1), 16) < SMMR[1]:
                    faults.append('%08x: a system MMR read without the padding (%s)' % (address, instruction))
                break
            if re.match(reg + r'(?:\.h)? = ', previous) and not previous.startswith(reg + '.h = '):
                break
    return faults


def check_smmr_reads(out, names):
    """Each named listing (out/NAME.asm, when built) passes smmr_read_faults."""
    for name in names:
        path = out / (name + '.asm')
        if path.is_file():
            faults = smmr_read_faults(path.read_text())
            require(
                not faults, '%s: %s (target/platform/smmr.hpp, anomaly 19000058)' % (path.name, '; '.join(faults[:8]))
            )
