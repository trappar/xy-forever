"""Only A's isolated passive observer may add MSI register reads to the 1.2.1 storage path."""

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
    SAMPLE: '18fba4d753a677955b70f7c4470eac82213c0fb5570b55e7f88eab6c20875264',  # sampler SHA-256
    READER: '27c205cab617cb49f01911c3cda15f6adef268e1238b4757efd8d2da360de6db',  # reader SHA-256
}


def check_emmc(raw, symbols, module, base, enabled):
    """Fail on a changed observer, additional caller or new register address in any build mode."""
    expected = {BASE + n: {CAPTURE} for n in (0, 0x24, 0x44, 0x4C, 0x64, 0x80, 0x88)}
    expected[BASE + 0x80].add(READY)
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
