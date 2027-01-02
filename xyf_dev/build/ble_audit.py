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
