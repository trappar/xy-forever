"""Check the passive and CMD13-only MSI diagnostics against their separate reviewed instruction sets."""

from xy_forever.common import sha256_hex
from xyf_dev.build.build_formats import require

BASE = 0x20076000
# Existing cold storage reads: capture_state, and ready's DMA busy check. No general access.
CAPTURE = '__ZN10xy_forever12cold_storage13capture_stateERNS0_8SnapshotE'
READY = '__ZNK10xy_forever12cold_storage23Stock121ReadOnlySession5readyEv'
A_BOOT = '__ZN12_GLOBAL__N_115role0_menu_bootERjS0_'
OBSERVE = '__ZN3xyf10emmc_probe7observeEb'
SAMPLE = '__ZN3xyf10emmc_probe12_GLOBAL__N_16sampleINS1_6ReaderEEEvRT_RNS0_6ReportE.isra.7'
READER = '__ZNK3xyf10emmc_probe12_GLOBAL__N_16Reader3mmrEm.isra.6'
# Reviewed linked instructions, not a hash of the C++ source. These two functions call no external
# code. The sample's six fixed calls go only to this padded load, outside the hardware loops.
# Recheck the listing before changing either pin, including after a toolchain change.
READ_ONLY = {
    SAMPLE: 'd7e058eeea7744e25c02eb8681659141a73cd6ef96a44a703265386bbec0322b',  # sampler SHA-256
    READER: '27c205cab617cb49f01911c3cda15f6adef268e1238b4757efd8d2da360de6db',  # reader SHA-256
}


def check_emmc(raw, symbols, module, base, enabled, status=False):
    """Fail on a changed observer, additional caller or new register address in any build mode."""
    expected = {BASE + n: {CAPTURE} for n in (0, 0x24, 0x44, 0x4C, 0x64, 0x80, 0x88)}
    expected[BASE + 0x80].add(READY)
    require(not (status and enabled), 'Mixed eMMC diagnostics')
    if status:
        check_status(raw, symbols, module, base, expected)
    else:
        require(not any('3xyf11emmc_status' in n for n in symbols), 'Status diagnostic in unrelated mode')
    if enabled:
        for n in (0, 0x24, 0x2C, 0x30, 0x44, 0x80):
            expected.setdefault(BASE + n, set()).add(SAMPLE)
    actual = {address: users for address, users in raw.loaders.items() if BASE <= address < BASE + 0x1000}
    require(actual == expected, 'Changed MSI register or caller')
    linked = {name for name in symbols if '3xyf10emmc_probe' in name and 'emmc_snapshot' not in name}
    require(linked == ({OBSERVE, SAMPLE, READER} if enabled else set()), 'Wrong eMMC read path')
    if not enabled:
        return
    for symbol, caller in (
        (OBSERVE, A_BOOT),
        (SAMPLE, OBSERVE),
        (READER, SAMPLE),
        ('emmc_snapshot', '_xy_forever_no_image'),
    ):
        require(raw.referencing_symbols(symbol) == {caller}, 'Wrong eMMC caller for ' + symbol)
    for name, digest in READ_ONLY.items():
        symbol = symbols[name]
        start = symbol['value'] - base
        body = module[start : start + symbol['size']]
        require(sha256_hex(body) == digest, 'Changed read-only eMMC instructions: ' + name)


# The isolated status build is a different closure. These functions include no stock calls.
STATUS_PREFIX = '__ZN3xyf11emmc_status12_GLOBAL__N_1'
BUS = '__ZNK3xyf11emmc_status12_GLOBAL__N_16Reader'
MASK = BUS + '8mask_irqEv.isra.3'
ARG = BUS + '7set_rcaEv.isra.4'
SEND = BUS + '11send_statusEv.isra.5'
CLOCK = BUS + '6now_msEv.isra.11'
LOAD = BUS + '3mmrEm.isra.12'
READ = STATUS_PREFIX + '6sampleINS1_6ReaderEEEbRT_RNS0_6ReportEm.isra.13'
QUIET = STATUS_PREFIX + '5quietINS1_6ReaderEEEbRT_RNS0_6ReportEmmm.isra.15'
CONTEXT = STATUS_PREFIX + '7contextINS1_6ReaderEEEbRT_.isra.9'
USED = STATUS_PREFIX + '4usedE'
QUERY = '__ZN3xyf11emmc_status5queryEb'
A_ONCE = '__ZN12_GLOBAL__N_113a_status_onceERN10xy_forever13peer_services19Stock121PeerSessionERNS0_12cold_storage23Stock121ReadOnlySessionEb'
B_ONCE = '__ZN12_GLOBAL__N_113b_status_onceERN10xy_forever13peer_services19Stock121PeerSessionE'
# Full linked machine code of the reviewed transport, including every store and poll. One
# relocation pair loads the address of the one-use latch. No absolute addresses are masked out.
STATUS_SHA256 = '7a4307aaeaebb4248cd919ae076c77a8ebdba87f0963235354794c0d6b0cc102'


def check_status_image(symbols, module, base):
    start = symbols[MASK]['value'] - base
    end = symbols[QUERY]['value'] - base + symbols[QUERY]['size']
    code = bytearray(module[start:end])
    require(0 <= start < end <= len(module) and len(code) == 1186, 'Changed CMD13 code extent')
    latch = symbols[USED]
    at = latch['value'] - base
    require(latch['size'] == 4 and at >= end and module[at : at + 4] == bytes(4), 'Invalid CMD13 one-use latch')
    for offset, shift in ((754, 16), (758, 0)):
        half = code[offset : offset + 2]
        require(int.from_bytes(half, 'little') == (latch['value'] >> shift & 65535), 'Wrong CMD13 latch relocation')
        code[offset : offset + 2] = bytes(2)
    require(sha256_hex(code) == STATUS_SHA256, 'Changed CMD13 instructions')


def check_status(raw, symbols, module, base, expected):
    for n in (0, 0x24, 0x2C, 0x44, 0x80):
        expected.setdefault(BASE + n, set()).add(READ)
    for n, caller in ((0x24, MASK), (0x28, ARG), (0x2C, SEND), (0x30, QUERY)):
        expected.setdefault(BASE + n, set()).add(caller)
    callers = {name: {QUERY} for name in (MASK, ARG, SEND, QUIET, CONTEXT, USED)}
    callers.update({CLOCK: {QUERY, QUIET}, LOAD: {QUERY, READ}, READ: {QUERY, QUIET}, QUERY: {A_ONCE}})
    linked = {
        name
        for name in symbols
        if name.startswith(('__ZN3xyf11emmc_status', '__ZNK3xyf11emmc_status')) and symbols[name]['size']
    }
    require(linked == set(callers), 'Wrong CMD13 transport linkage')
    callers.update({A_ONCE: {A_BOOT}, B_ONCE: {'_xy_forever_file_boot'}, 'emmc_confirm': {B_ONCE}})
    for name, wanted in callers.items():
        require(raw.referencing_symbols(name) == wanted, 'Wrong CMD13 caller for ' + name)
    require(not {0x03200100, 0xA0002146, 0xA0002046}.intersection(raw.loaders), 'CMD6 constant linked')
    check_status_image(symbols, module, base)
