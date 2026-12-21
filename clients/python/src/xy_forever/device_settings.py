"""The device settings over USB (#516, protocol 1.43): settings.get reads them, settings.set changes one, as picking
a value on the OP-XY's own Settings pages does: in effect at once and saved by the device a moment later (1 s after
the last change). The names, values and what each does come from the protocol spec (`settings`,
P.ids.SETTINGS), the same words the web app shows. Used by `xyf settings` (xyf.py)."""

import struct
import time

from . import transport
from . import usb_proto as P
from .common import Refused

SETTINGS = P.ids.SETTINGS
NAMES = tuple(s['name'] for s in SETTINGS)
SAVING = ('saved', 'waiting for a quiet moment to be written', 'the last write failed: change it again')
MTP_ONLY = ('usb', 'mtp_only')  # serial goes off: no host tool reaches the OP-XY until it is changed back there
READ_S = 10.0  # s: busy only until the device has read settings.json, once per boot
SERIAL_OFF_WARNING = (
    'USB mode MTP turns serial off: xyf and the web app cannot reach your OP-XY until you pick MTP + serial (or '
    'serial) in Settings > USB > USB mode on the OP-XY itself.'
)


def setting(name):
    """The spec's setting named name (or its device label), or Refused listing the names."""
    for s in SETTINGS:
        if name in (s['name'], s['label']):
            return s
    raise Refused('no setting %r: one of %s' % (name, ', '.join(NAMES)))


def value_index(s, value):
    """The number of a setting's value given by its word, its device label or its number, or Refused. A word or label
    wins over a number: the screen saver's words are numbers (1, 2, 5, 10), so "1" is its first value, not its second."""
    for i, v in enumerate(s['values']):
        if value in (v['word'], v['label']):
            return i
    for i in range(len(s['values'])):
        if value == str(i):
            return i
    raise Refused('%s takes %s' % (s['name'], ', '.join(v['word'] for v in s['values'])))


def _call(dev, kind, payload, sleep, clock, timeout):
    """(status, body) of one request, sent again while the device answers busy (its first read of settings.json)."""
    start = clock()
    while True:
        code, body = dev.call(kind, payload, timeout=P.ids.COMMANDS[kind]['timeout_ms'] / 1000.0)
        if code != P.ids.S_BUSY or clock() - start > timeout:
            return code, body
        sleep(0.1)


def read(dev, sleep=None, clock=time.monotonic, timeout=READ_S):
    """(status, fields or None) of settings.get: power_on, usb, confirm, saver, workspaces (value numbers), newer, saving."""
    sleep = sleep or (lambda s: transport.pause(dev.t, s))
    code, body = _call(dev, P.ids.SETTINGS_GET, struct.pack('<I', 1), sleep, clock, timeout)
    _, f = P.decode_reply(P.ids.SETTINGS_GET, struct.pack('<I', code) + body)
    if code or f is None:
        return code or P.ids.S_BAD_REQUEST, None
    return code, f


def change(dev, name, value, sleep=None, clock=time.monotonic, timeout=READ_S):
    """settings.set: name (a setting's name or label) to value (its word, label or number). Returns the value's
    number; Refused with the device's reason (settings.json from a newer XY Forever) or a status name."""
    s = setting(name)
    index = value_index(s, value)
    sleep = sleep or (lambda t: transport.pause(dev.t, t))
    payload = struct.pack('<III', 1, NAMES.index(s['name']), index)
    code, body = _call(dev, P.ids.SETTINGS_SET, payload, sleep, clock, timeout)
    if code == P.ids.S_REFUSED:
        raise Refused(body[4:].decode('ascii', 'replace') or 'refused')
    if code:
        raise Refused('the OP-XY answered %s' % P.status_name(code))
    return index


def lines(fields):
    """The listing: each setting with its section, its value and what that value does."""
    out = []
    for s in SETTINGS:
        v = s['values'][fields[s['name']]]
        out.append(('%-18s %-12s %s' % (s['label'], v['label'], v['doc'])).rstrip())
    if fields['newer']:
        out.append('settings.json is from a newer XY Forever: these are the defaults, and nothing can be changed.')
    elif fields['saving']:
        out.append('Not saved yet: %s.' % SAVING[fields['saving']])
    return out


def help_text():
    """Every setting and its values, for --help: name, then each value's word and what it does."""
    rows = []
    for s in SETTINGS:
        note = ' %s%s: %s' % (s['label'][0].upper(), s['label'][1:], s['note']) if s['note'] else ''
        rows.append('%s (%s): %s%s' % (s['name'], s['label'], s['doc'], note))
        rows.append('  ' + ', '.join(v['word'] + (' (%s)' % v['doc'] if v['doc'] else '') for v in s['values']))
    return '\n'.join(rows)
