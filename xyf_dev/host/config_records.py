"""Selection and bounded decoding of saved Mods configuration on the host."""

from xy_forever import native_json
from xy_forever import usb_proto as P

ROOT = '/yaffs2/xy-forever'
NAMES = ('config.json', 'config.json.old')


def record_name(names):
    entries = set(names)
    return next((name for name in NAMES if name in entries or name.encode('ascii') in entries), None)


def limit(name):
    return native_json.DOCUMENT_BYTES


def fields(data, name):
    """Decode the selected record (its size, then its JSON) into its text view's fields."""
    cap = limit(name)
    if len(data) > cap:
        raise ValueError('%s exceeds %d bytes' % (name, cap))
    try:
        text = native_json.config_text(data).decode('utf-8', 'replace')
    except ValueError as error:
        raise ValueError('%s: %s' % (name, error)) from error
    return dict(line.split('=', 1) for line in text.splitlines() if '=' in line)


def read(dev):
    """Return (name, exact bytes, fields), or None if no configuration is present."""
    code, entries = dev.list_dir(ROOT)
    if code == P.ids.S_NOT_FOUND:
        return None
    if code:
        raise ValueError('list saved configuration: %s' % P.status_name(code))
    name = record_name(raw for _, _, raw in entries)
    if name is None:
        return None
    code, data = dev.read_all(ROOT + '/' + name, limit=limit(name) + 1)
    if code:
        raise ValueError('read %s: %s' % (name, P.status_name(code)))
    return name, data, fields(data, name)


def pack_inputs(text):
    """#290: the saved pack inputs in a text view (config.get version 2's `packs`, or a record's `fields` lines):
    ([names turned on] or None when none was ever saved, [names marked for deletion], #424 [packs without our records
    turned off]). #413: one list for every base (a `packs:<base>=` line of before is ignored)."""
    on, deleted, off = None, [], []
    for line in text.splitlines():
        key, sep, value = line.partition('=')
        names = value.split(',') if value else []
        if sep and key == 'packs':
            on = names
        elif sep and key == 'deleted':
            deleted = names
        elif sep and key == 'off':
            off = names
    return on, deleted, off


def pack_text(on, deleted, off=()):
    """The text view config.set version 2 sends: the `packs=` line (on: a list; None: none), then `deleted=` when any
    is marked, then (#424) `off=` when any pack without our records is turned off."""
    lines = [] if on is None else ['packs=' + ','.join(on)]
    if deleted:
        lines.append('deleted=' + ','.join(deleted))
    if off:
        lines.append('off=' + ','.join(off))
    return ''.join(line + '\n' for line in lines)
