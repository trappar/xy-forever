"""The isolated rehearsal has no callback or serial driver. Audit its final linked calls."""

import pytest

from xyf_dev.build import ble_audit as audit
from xyf_dev.build.otp_audit import ModuleListing
from xyf_dev.build.xyf_build import call_targets

ENTRY = audit.ENTRY + 'EPh'
SEND = audit.BLE + '12_GLOBAL__N_1' + audit.PEER + '4sendE'
ENCODE = audit.BLE + '6encodeE'
CLOCK = 0x8AB06790
BODY = f"""8ab00010 <{audit.CHECK}>:
8ab00010:\tff e3 00 00 \tCALL 0x8ab00020 <{ENTRY}>;
8ab00020 <{ENTRY}>:
8ab00020:\tff e3 00 00 \tCALL 0x8ab00100 <{SEND}>;
8ab00024:\tff e3 00 00 \tCALL 0x8ab00120 <{ENCODE}>;
8ab00028:\tff e3 00 00 \tCALL 0x8ab00140 <{audit.BLE}6decodeE>;
8ab0002c:\tff e3 00 00 \tCALL 0x8ab00160 <{audit.BLE}5crc16E>;
8ab00120 <{ENCODE}>:
8ab00140 <{audit.BLE}6decodeE>:
8ab00160 <{audit.BLE}5crc16E>:
8ab00100 <{SEND}>:
8ab00100:\t4a e1 b0 8a \tP2.H = 0x8ab0;
8ab00104:\t0a e1 90 67 \tP2.L = 0x6790; /* P2=0x{CLOCK:x} */
8ab00108:\t62 00       \tCALL (P2);
"""


def check(text):
    audit.check_rehearsal(ModuleListing(text), {audit.CLOCK: {'value': CLOCK}}, 0x8AB00000, 0x8AB88000, call_targets)


@pytest.mark.parametrize(
    'stray',
    [
        f'8ab00200 <second>:\n8ab00200:\tff e3 00 00 \tCALL 0x8ab00020 <{ENTRY}>;',
        f'8ab00200 <second>:\n8ab00200:\tff e3 00 00 \tCALL 0x8ab00120 <{ENCODE}>;',
        '8ab0010a:\tff e3 00 00 \tCALL 0x8ab00400 <other_transport>;',
        '8ab0010a:\tff e3 00 00 \tJUMP.L 0x8ab00400 <other_transport>;',
        '8ab0010a:\t62 00       \tP2 = [P0];\n8ab0010c:\t62 00       \tCALL (P2);',
        '8ab0010a:\t4a e1 b0 11 \tP2.H = 0x11b0;\n8ab0010e:\t0a e1 8c 12 \tP2.L = 0x128c;',
    ],
)
def test_only_the_menu_can_enter_and_only_the_memory_peer_can_send(stray):
    check(BODY)
    with pytest.raises(ValueError, match='Bluetooth rehearsal'):
        check(BODY + stray)
