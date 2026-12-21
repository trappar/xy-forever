"""The busy rule's probe (tests/test_sim_busy_rule.py): one request of every type the menu takes, each with a payload
that changes nothing when it runs (a length its command refuses, or a read of RAM), sent with the clock held. A
request that passes the busy rule runs and answers what its payload earns (bad_request, state, a report); one the
rule refuses answers busy (booting while a boot runs). So each answer says which side of the rule the type is on."""

import hashlib
import json
import struct
import time
from pathlib import Path

from xy_forever import bounds
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids

SPEC = json.loads((Path(__file__).resolve().parents[1] / 'protocol/v1.json').read_text())
TUNNEL, NOBODY = 0x61, 0x7E  # the MTP test transport (usb_menu_mtp_session.hpp); a type no build answers
REPORT = 'menu.converge (report)'
PREPARED = 'config.startup (prepare)'
PICKED = 'config.startup (pick)'


def converge_report():
    """menu.converge mode 0 (report): version 1, mode 0, no id, the SHA-256 of the bytes before it."""
    body = struct.pack('<II', 1, 0) + b'\0'
    return body + hashlib.sha256(body).digest()


# Payloads that change nothing where the default (none) would: device.reboot and menu.continue run with none.
PAYLOADS = {
    'device.reboot': struct.pack('<I', 9),  # a target past the last: bad_request
    'menu.continue': struct.pack('<I', 7),  # a mode past the last: not taken (link)
}


def probes():
    """(name, type, payload) of every request the probe sends: each spec command but hello, the two request forms the
    busy rule tells apart (menu.converge's report, config.startup's prepare and pick), the MTP tunnel and a type nobody
    answers."""
    out = [
        (c['name'], int(c['type'], 16), PAYLOADS.get(c['name'], b'')) for c in SPEC['commands'] if c['name'] != 'hello'
    ]
    out.append((REPORT, ids.MENU_CONVERGE, converge_report()))
    out.append((PREPARED, ids.STARTUP, struct.pack('<II', 1, 1) + b'\0\0'))  # prepare, no id: bad_request
    out.append((PICKED, ids.STARTUP, struct.pack('<II', 1, 0) + b'\0\0'))  # a pick (saved later), no id: bad_request
    out.append(('diag.mtp (tunnel)', TUNNEL, b'\x05'))  # op 5: the session's counters
    out.append(('a type nobody answers', NOBODY, b''))
    return out


def answer(sim, dev, kind, payload, held=True):
    """One request, sent raw (any type, the hello's cmds unchecked); its status. held: the clock is held, and each
    read that finds no reply moves device time 1 ms (B needs it to answer)."""
    dev.seq = (dev.seq + 1) & 0xFF or 1
    dev.t.write(P.encode(kind, dev.seq, payload))
    deadline = time.monotonic() + bounds.WAIT_S
    while time.monotonic() < deadline:
        data = dev.t.read(0 if held else 0.05)
        if not data and held:
            sim.advance(1)
        for k, seq, body in dev.parser.feed(data):
            if k == kind | P.REPLY and seq == dev.seq:
                return struct.unpack_from('<I', body)[0]
    raise TimeoutError('no reply to 0x%02x' % kind)


def probe(sim, dev, held=True):
    """{probe name: status} of every probe, in probes() order."""
    return {name: answer(sim, dev, kind, payload, held) for name, kind, payload in probes()}


def refused(statuses, refusal=ids.S_BUSY):
    """The probes the rule refused (their status is refusal)."""
    return {name for name, code in statuses.items() if code == refusal}


def kind_while_busy(kind, payload):
    """What the busy rule makes of this request: answers, saved_later or busy (its command's while_busy; the MTP
    tunnel: answered, as MTP on its own interface)."""
    if kind == TUNNEL:
        return 'answers'
    rule = next(c['while_busy'] for c in SPEC['commands'] if int(c['type'], 16) == kind)
    if not isinstance(rule, dict):
        return rule
    ((form, fields),) = rule.items()
    ((_, values),) = fields.items()  # a u32 after the version (menu.converge's mode, the rehearsal's op, a prepare)
    met = len(payload) >= 8 and struct.unpack_from('<I', payload, 4)[0] in values
    return ('answers' if form == 'answers_if' else 'saved_later') if met else 'busy'


def expected(dev, package=False, takes_later=False):
    """The probes the rule refuses in a busy state: those not answered, nor saved later where the state takes those
    (takes_later: a job, a package session), of the types this build answers (others: unsupported, busy or not); in
    a package session not its own (in_package) either, but job.status, which answers busy itself then (a session
    holds the storage)."""
    own = {int(c['type'], 16) for c in SPEC['commands'] if c.get('in_package')}
    out = set()
    for name, kind, payload in probes():
        if kind == NOBODY or (kind != TUNNEL and not dev.hello_info.answers(kind)):
            continue
        rule = kind_while_busy(kind, payload)
        if (rule == 'busy' and not (package and kind in own)) or (rule == 'saved_later' and not takes_later):
            out.add(name)
    return out | ({'job.status'} if package else set())


def status_name(code):
    return P.status_name(code)
