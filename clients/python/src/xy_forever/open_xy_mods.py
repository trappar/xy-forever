"""The mod files of an Open-XY build with the loader (a ZIP's open-xy/ folder), put where the loader reads them:
/yaffs2/open-xy/modules/<id>.xymod and settings.json. Open-XY owns both formats (its docs/loadable-standard.md):
packages first, then the numbers of its machines in state.json (only those the OP-XY has none for), settings.json last,
each written whole by one rename (host_write.py). A copy that an interrupted send of Open-XY's own site left of either
file (*.previous.json) is gone on from when the file itself is missing or damaged. The same rules as
clients/ts/src/open-xy-mods.ts (open-xy-mods.spec.ts)."""

import hashlib
import json
import re
import struct
import zlib

from . import device_jobs, host_write
from . import usb_proto as P
from .common import Refused
from .transport import unless_busy

ROOT = '/yaffs2/open-xy'
MODULES = ROOT + '/modules'
SETTINGS = ROOT + '/settings.json'
SETTINGS_NEWER = ROOT + '/settings.newer.json'  # a newer Open-XY's, when an older one takes its place
STATE = ROOT + '/state.json'
# What each processor's last start said
STATUS = (ROOT + '/logs/status-audio.json', ROOT + '/logs/status-gui.json')
# What an Open-XY leaves of its crashes and unfinished starts, each processor's own
STARTS = (ROOT + '/logs/starting.json', ROOT + '/logs/starting-gui.json', ROOT + '/crash.json')
NEXT_START = ROOT + '/next-start.json'
STATE_DAMAGED = ROOT + '/state.damaged.json'  # the loader's: until it is repaired, no number is given out
SCHEMA = 'open-xy.settings'
FORMAT = 4
HEADER = 32
MAX_FILE = 4 * 1024 * 1024
MAX_MANIFEST = 16 * 1024
MAX_SECTIONS = 32
# What the header's last word can be for each kind; a synth's has two forms. A kind not here is the loader's to judge.
KIND_WORDS = {'synth': (0, 16), 'drum': (1,), 'sample': (2,), 'effect': (3,), 'player': (4,), 'extension': (5,)}
MAX_DEPTH = 16  # the nesting every loader reads
UNLIMITED = '1.9'  # the first Open-XY interface that takes any number of mods
# What a loader before it reads of settings.json and state.json: bytes, JSON values (keys included), IDs turned on
MAX_SETTINGS = 32 * 1024
MAX_VALUES = 2048
MAX_ENABLED = 256
MAX_HELD = 256
MOD_ID = re.compile(r'[a-z][a-z0-9_]{0,18}')  # in settings.json or state.json, a machine's or an extension's
POOLS = ('engine', 'effect', 'player')
# Pages the OS has of its own (2 and 7: samplers, 21: effects): a machine built into the firmware there has no page of
# its own, which its file needs
STOCK_PAGES = (2, 7, 21)
# Pages to give such a machine: of those the loader gives mods (82 to 254), not 82 and 83, which 2op FM and Macro Osc
# always have, nor those from 203, where Open-XY reserves some. One the firmware has itself, the loader changes
PAGES = range(84, 203)
KEPT = 'the mods were not turned on: open-xy/settings.json is from a newer Open-XY and was left as it is'


def _no_constant(name):
    raise ValueError(name)  # NaN and Infinity are not JSON


def _json_object(data):
    """data as a JSON object, or None."""
    try:
        value = json.loads(data.decode('utf-8-sig'), parse_constant=_no_constant)
    except (ValueError, RecursionError):
        return None
    return value if isinstance(value, dict) else None


def package_refusal(data, mod_id):
    """Why data is not the .xymod package of mod_id, or None: its header, size, CRC-32 and the ID in its manifest."""
    if len(data) < HEADER or data[:4] != b'XYMD':
        return 'it is not a mod package'
    if len(data) > MAX_FILE:
        return 'it is too large'
    form, head, size, crc = struct.unpack_from('<HHII', data, 4)
    if form != FORMAT:
        return 'it was made for another version of Open-XY (package format %d, not %d)' % (form, FORMAT)
    if size != len(data):
        return 'it is damaged (wrong size)'
    prefix_crc = zlib.crc32(data[:12] + bytes(4))  # the checksum's own word reads as zero
    if zlib.crc32(memoryview(data)[16:], prefix_crc) != crc:
        return 'it is damaged (wrong checksum)'
    sections, _, at, length, word = struct.unpack_from('<HHIII', data, 16)
    fits = head == HEADER and len(data) % 4 == 0 and sections <= MAX_SECTIONS
    fits = (
        fits and at % 16 == 0 and at >= HEADER + 16 * sections and length <= MAX_MANIFEST and at + length <= len(data)
    )
    manifest = _json_object(data[at : at + length]) if fits else None
    if manifest is None or manifest.get('schema') != 'open-xy.module' or manifest.get('schema_version') != 1:
        return 'it is damaged (unreadable manifest)'
    if manifest.get('device') != 'op-xy':
        return 'it was not made for the OP-XY'
    if word not in KIND_WORDS.get(str(manifest.get('kind')), (word,)):
        return 'it is damaged (its header names another kind)'
    # At most 15 characters for a machine, 19 for an extension
    valid = r'[a-z][a-z0-9_]{0,18}' if manifest.get('kind') == 'extension' else r'[a-z][a-z0-9_]{0,14}'
    own = manifest.get('id')
    if not isinstance(own, str) or not re.fullmatch(valid, own):
        return 'its mod ID is not valid'
    return None if own == mod_id else 'it holds the mod %s' % own


def settings_refusal(data):
    """Why data is not a settings.json this client reads, or None."""
    value = _json_object(data)
    if value is None or value.get('schema') != SCHEMA:
        return 'it is not Open-XY mod settings'
    return None if value.get('schema_version') == 1 else 'its version is not supported'


def unlimited(interface):
    """Whether an Open-XY that offers interface ('1.6'; '' when not known) takes any number of mods."""
    if not re.fullmatch(r'[0-9]+\.[0-9]+', interface):
        return False
    offers, first = ([int(n) for n in text.split('.')] for text in (interface, UNLIMITED))
    return offers >= first


def _within_limits(value, most=MAX_VALUES):
    count, pending = 0, [(value, 0)]
    while pending:
        item, depth = pending.pop()
        count += 1
        if count > most or depth > MAX_DEPTH:
            return False
        if isinstance(item, dict):
            count += len(item)
            pending += [(child, depth + 1) for child in item.values()]
        elif isinstance(item, list):
            pending += [(child, depth + 1) for child in item]
    return count <= most


def _written(value, interface):
    """(settings.json holding value, whether an Open-XY that offers interface reads it)."""
    data = (json.dumps(value, indent=1) + '\n').encode('ascii')
    if unlimited(interface):
        return data, _within_limits(value, float('inf'))
    on = sum(isinstance(entry, dict) and entry.get('enabled') is True for entry in value['modules'].values())
    return data, len(data) <= MAX_SETTINGS and on <= MAX_ENABLED and _within_limits(value)


def older_settings(newer, ids, interface=''):
    """settings.json afresh for an Open-XY older than the one that wrote newer: each mod whose entry there says plainly
    that it is on or off stays so, and ids are on. What else is in newer (its options too) may mean something else by
    now."""
    modules = _json_object(newer).get('modules')
    on = {
        i: entry['enabled']
        for i, entry in (modules.items() if isinstance(modules, dict) else ())
        if MOD_ID.fullmatch(i) and isinstance(entry, dict) and type(entry.get('enabled')) is bool
    }
    on.update(dict.fromkeys(ids, True))
    fresh = {'schema': SCHEMA, 'schema_version': 1, 'modules': {i: {'enabled': on[i]} for i in sorted(on)}}
    return merge_settings(json.dumps(fresh).encode(), ids, interface)


def merge_settings(existing, ids, interface=''):
    """settings.json with ids turned on and everything else existing holds kept. None: existing is a newer version,
    which stays as it is. A missing or unreadable one (the loader turns nothing on from it) starts afresh. interface: what
    the Open-XY that reads it offers; for one with limits, the entries that only say off go when there is no room for them
    (its loader takes a mod without an entry as off). Refused when that one would read none of it."""
    value = None if existing is None else _json_object(existing)
    version = value.get('schema_version') if value and value.get('schema') == SCHEMA else None
    if type(version) is int and version > 1:
        return None
    fresh = {'schema': SCHEMA, 'schema_version': 1}
    if (
        type(version) is not int
        or version != 1
        or not all(isinstance(value.get(key, {}), dict) for key in ('modules', 'options'))
    ):
        value = fresh
    modules = value.setdefault('modules', {})
    value.setdefault('options', {})
    for mod_id in sorted(ids):
        entry = modules.get(mod_id)
        modules[mod_id] = dict(entry if isinstance(entry, dict) else {}, enabled=True)
    data, fits = _written(value, interface)
    if not fits and not unlimited(interface):
        value['modules'] = {i: entry for i, entry in modules.items() if entry != {'enabled': False}}
        data, fits = _written(value, interface)
    if not fits:
        raise Refused('too many mods: open-xy/settings.json would hold more than this Open-XY reads')
    return data


def _settings_whole(data):
    """Whether data is settings.json whole, of this version or a newer one."""
    value = _json_object(data)
    version = value.get('schema_version') if value and value.get('schema') == SCHEMA else None
    if type(version) is not int or version != 1:
        return type(version) is int and version > 1
    return all(isinstance(value.get(key, {}), dict) for key in ('modules', 'options'))


def _known(entry, fields):
    """The fields of an entry that this client knows, in order; None: one has a value it can't have. fields: {name:
    whether a value is one}."""
    known = {name: entry[name] for name in fields if name in entry} if isinstance(entry, dict) else {}
    return known if all(fields[name](value) for name, value in known.items()) else None


def _held(value):
    return type(value) is int and 1 <= value <= 255


NUMBER_FIELDS = dict.fromkeys((*POOLS, 'page'), _held)
SKIP_FIELDS = {
    'crc32': lambda value: isinstance(value, str) and re.fullmatch(r'[0-9a-f]{8}', value),
    'reason': lambda value: isinstance(value, str) and re.fullmatch(r'[a-z0-9-]{1,23}', value),
}


def _numbers(entry):
    """An entry of state.json's or layout.json's numbers, which projects name a mod by, as (pool, number, page): one of
    its kind's pool, and its page. None when it isn't one."""
    known = _known(entry, NUMBER_FIELDS) or {}
    if len(known) != 2 or 'page' not in known:
        return None
    pool, page = known
    return pool, known[pool], known[page]


def layout_numbers(machines, ids):
    """{mod ID: numbers} a build's layout.json (its machines) has for the mods ids; the page is None for one without a
    page of its own."""
    found = {i: _numbers(machines.get(i)) for i in ids} if isinstance(machines, dict) else {}
    return {i: (*n[:2], None) if n[0] != 'player' and n[2] in STOCK_PAGES else n for i, n in found.items() if n}


def _taken(numbers):
    """What no two mods may both have. (The OS reads an effect's number as an engine's; a player's is apart.)"""
    pool, number, page = numbers
    return ('player' if pool == 'player' else 'engine', number), ('page', page)


def _free_page(mod_id, used):
    """The first page not in used, from the mod's own place on (as the loader looks: FNV-1a of its ID), or None."""
    place = 0x811C9DC5
    for byte in mod_id.encode():
        place = (place ^ byte) * 0x01000193 & 0xFFFFFFFF
    pages = (PAGES[(place + i) % len(PAGES)] for i in range(len(PAGES)))
    return next((page for page in pages if ('page', page) not in used), None)


_TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|[][{},:]|[^][{},:"\s]+')


def _rows(text, at):
    """The fields of the object at text[at] (text is JSON): [(name, where the field starts, where its value does, its
    end)]."""
    rows, row, depth = [], None, 0
    for token in _TOKEN.finditer(text, at):
        word = token[0]
        depth -= word in '}]'
        if (depth == 0 and word == '}') or (depth == 1 and word == ','):
            rows += [tuple(row)] if row else []
            row = None
            if depth == 0:
                break
        elif depth and row and word != ':':
            row[2:] = [row[2] or token.start(), token.end()]
        elif depth and not row:
            row = [json.loads(word), token.start(), 0, 0]
        depth += word in '{['
    return rows


def _whole_numbers(value):
    """Every number from 1 to 255 in a JSON value, at any depth."""
    if isinstance(value, (dict, list)):
        return {n for v in (value.values() if isinstance(value, dict) else value) for n in _whole_numbers(v)}
    return {int(value)} if type(value) in (int, float) and 1 <= value <= 255 and value == int(value) else set()


def _read_state(data):
    """state.json, whole and of this version (a missing one: empty), as (its text, {part: [_rows]} of the file (None) and
    of its numbers and skipped, the slots that no other mod may have, the mods it skips); None: damaged, or newer. A
    later version may add fields and entries of another form (Open-XY's docs/loadable-standard.md): any of the numbers
    there may be held, in every pool. A value that a known field can't have is damage."""
    if data is None:
        data = b'{"schema": "open-xy.state", "schema_version": 1,\n"numbers": {\n},\n"skipped": {\n}}\n'
    value = _json_object(data)
    if value is None or value.get('schema') != 'open-xy.state' or value.get('schema_version') != 1:
        return None
    held, skipped = value.get('numbers', {}), value.get('skipped', {})
    if not _within_limits(value, float('inf')) or not isinstance(held, dict) or not isinstance(skipped, dict):
        return None
    text = data.decode('utf-8-sig')
    rows = {None: _rows(text, text.index('{')), 'numbers': [], 'skipped': []}
    rows |= {name: _rows(text, at) for name, _, at, _ in rows[None] if name in rows}
    if [len(value), len(held), len(skipped)] != [len(fields) for fields in rows.values()]:  # a name given twice
        return None
    slots, others, skips = [], set(), set()
    for mod_id, entry in held.items():
        if _known(entry, NUMBER_FIELDS) is None:
            return None
        numbers = _numbers(entry) if MOD_ID.fullmatch(mod_id) else None
        slots += _taken(numbers) if numbers else ()
        others |= _whole_numbers({k: v for k, v in entry.items() if k not in NUMBER_FIELDS} if numbers else entry)
    for mod_id, skip in skipped.items():
        known = _known(skip, SKIP_FIELDS)
        if known is None:
            return None
        if len(known) == len(SKIP_FIELDS) and MOD_ID.fullmatch(mod_id):
            skips.add(mod_id)
    if len(slots) > 2 * MAX_HELD or len(set(slots)) != len(slots):
        return None
    return text, rows, {*slots, *((pool, n) for pool in ('engine', 'player', 'page') for n in others)}, skips


def _state_whole(data):
    """Whether data is state.json whole, of this version or a newer one."""
    value = _json_object(data)
    version = value.get('schema_version') if value and value.get('schema') == 'open-xy.state' else None
    return (type(version) is int and version > 1) or _read_state(data) is not None


def seed_state(existing, numbers, unskip=False):
    """state.json with each mod's numbers in it as well, or None: nothing to add, or existing is damaged or a newer
    version. The rest of its text stays as it stands. A mod that has an entry there keeps it. One without a page of its
    own, or whose page another mod has, gets a free one; one whose number another mod has gets its own from the loader,
    as all do when the file would be more than an Open-XY before UNLIMITED reads. unskip: the mods it skips after a
    crash are no longer skipped."""
    state = _read_state(existing)
    if state is None:
        return None
    text, rows, used, skips = state
    held = {name for name, *_ in rows['numbers']}
    added = []
    # Pages of their own first, so that none of them is given away
    for mod_id, own in sorted(numbers.items(), key=lambda item: (item[1][2] is None, item[0])):
        if own[2] is None or ('page', own[2]) in used:
            own = (*own[:2], _free_page(mod_id, used))
        if own[2] and mod_id not in held and len(held) + len(added) < MAX_HELD and not used.intersection(_taken(own)):
            added.append('  "%s": {"%s": %d, "page": %d}' % (mod_id, *own))
            used.update(_taken(own))
    if not added and not (unskip and skips):
        return None
    at = {name: (start, end) for name, _, start, end in rows[None]}
    edits = []  # (from, to, what takes its place)
    if unskip and skips:
        left = ['  ' + text[start:end] for name, start, _, end in rows['skipped'] if name not in skips]
        edits.append((*at['skipped'], '{\n' + ',\n'.join(left) + '\n' * bool(left) + '}'))
    lines = ',\n'.join(sorted(added))
    if added and rows['numbers']:
        edits.append((rows['numbers'][-1][3],) * 2 + (',\n' + lines,))
    elif added and 'numbers' in at:
        edits.append((*at['numbers'], '{\n' + lines + '\n}'))
    elif added:
        edits.append((rows[None][-1][3],) * 2 + (',\n"numbers": {\n' + lines + '\n}',))
    for start, end, new in sorted(edits, reverse=True):
        text = text[:start] + new + text[end:]
    data = text.encode()
    if added and (len(data) > MAX_SETTINGS or not _within_limits(_json_object(data))):
        return seed_state(existing, {}, unskip)
    return data


def _previous(path):
    """Where Open-XY's site keeps a file while it replaces it."""
    return path.removesuffix('.json') + '.previous.json'


def _read(dev, path):
    """The file at path, or None when there is none."""
    code, data = unless_busy(dev, lambda: dev.read_all(path))
    if code and code != P.ids.S_NOT_FOUND:
        raise Refused('%s could not be read (%s)' % (path.removeprefix('/yaffs2/'), device_jobs.plain(code)))
    return None if code else data


def _contract(dev, path, whole):
    """(the file at path or None, what to go on from, whether that is the copy left of it): the copy counts only when the
    file itself is missing or damaged."""
    stored = _read(dev, path)
    if stored is not None and whole(stored):
        return stored, stored, False
    copy = _read(dev, _previous(path))
    return (stored, copy, True) if copy is not None and whole(copy) else (stored, stored, False)


def _write_contract(dev, path, data, copied):
    """Writes the file at path; a copy it was made from has done its work. (ok, line)."""
    code = host_write.put(dev, data, path, say=lambda _: None)
    if not code and copied:
        path = _previous(path)
        code, _ = dev.change(P.ids.DELETE_FILE, path)
    name = path.removeprefix('/yaffs2/')
    return not code, '%s could not be written (%s)' % (name, device_jobs.plain(code)) if code else ''


def keep_numbers(dev, numbers, unskip=False):
    """Gives each mod its numbers from the build's layout, so projects made with it find it: before Open-XY first starts
    with it, and only where state.json has none. unskip: as seed_state's. No number in state.json is ever changed or
    dropped (a project whose machine has none loses that track's sound when it is next saved), and a newer version's file
    stays as it is: the loader reads the numbers in it. (ok, line)."""
    if numbers or unskip:
        stored, base, copied = _contract(dev, STATE, _state_whole)
        if stored is None and _read(dev, STATE_DAMAGED) is not None:
            return True, ''
        seeded = seed_state(base, numbers, unskip)
        if seeded is not None:
            return _write_contract(dev, STATE, seeded, copied)
    return True, ''


def _merged(dev, ids, interface):
    """(settings.json as the OP-XY holds it, or None; the same with ids turned on, None for a newer version; whether that
    was made from the copy left of it)."""
    stored, base, copied = _contract(dev, SETTINGS, _settings_whole)
    return stored, merge_settings(base, ids, interface), copied


def check(dev, mods, interface):
    """Refuses, before anything is written, mods that are too many for the Open-XY that offers interface."""
    _, base, _ = _contract(dev, SETTINGS, _settings_whole)
    if merge_settings(base, mods, interface) is None:
        older_settings(base, mods, interface)  # a newer Open-XY's: what _start_settings would write


def plan(dev, mods):
    """Which of a build's mods to turn on, asked before any is sent: all but those that are on the OP-XY and off there (a
    switch that waits for the next boot counted), which stay off. A mod that is off without its file, or marked to be
    deleted, was deleted, and is turned on. Its file goes last: a cut after it would leave a mod that is there and off. As planMods
    (clients/ts/src/open-xy-mods.ts). ({ID: bytes} to turn on, to send before that, to send after it)."""
    code, entries = unless_busy(dev, lambda: dev.list_dir(MODULES))
    if code and code != P.ids.S_NOT_FOUND:
        raise Refused('open-xy/modules could not be read (%s)' % device_jobs.plain(code))
    there = set() if code else {raw for _, _, raw in entries}
    _, base, _ = _contract(dev, SETTINGS, _settings_whole)
    modules = (_json_object(base or b'') or {}).get('modules')
    modules = modules if isinstance(modules, dict) else {}
    code, waiting = _waiting(dev)
    if code:
        raise Refused('the switches that wait could not be read (%s)' % device_jobs.plain(code))

    switches = set(waiting)

    def is_off(mod_id):
        for on, sign in (('!+', '!-'), '+-'):  # a mark first: a mod to delete has its -ID too
            if on + mod_id in switches or sign + mod_id in switches:
                return sign + mod_id in switches
        entry = modules.get(mod_id)
        return isinstance(entry, dict) and entry.get('enabled') is False

    off = {i for i in mods if is_off(i)}
    held = {
        i for i in off if (i + '.xymod').encode() in there and '!+' + i not in switches and '!-' + i not in switches
    }
    last = {i: mods[i] for i in off - held}
    return {i: d for i, d in mods.items() if i not in held}, {i: d for i, d in mods.items() if i not in last}, last


def send(dev, mods, modules=MODULES):
    """Writes each package ({mod ID: bytes}) that the OP-XY doesn't hold already in the folder modules. (ok, line)."""
    code, entries = unless_busy(dev, lambda: dev.list_dir(modules))
    if code and code != P.ids.S_NOT_FOUND:
        return False, '%s could not be read (%s)' % (modules.removeprefix('/yaffs2/'), device_jobs.plain(code))
    held = {} if code else {raw: size for kind, size, raw in entries if kind == 0}
    sent = 0
    for mod_id, data in sorted(mods.items()):
        name = mod_id + '.xymod'
        path = modules + '/' + name
        if held.get(name.encode()) == len(data) and host_write.holds(dev, path, data) == (0, True):
            continue
        code = host_write.put(dev, data, path, say=lambda _: None)
        if code:
            return False, '%s could not be written (%s)' % (name, device_jobs.plain(code))
        sent += 1
    return True, 'mod files sent: %d of %d' % (sent, len(mods))


def _waiting(dev):
    """The menu's switches that wait for the next boot (config.get's mods, protocol 1.58): +ID or -ID each, and
    since 1.60 -ID and !+ID or !-ID (on or off once it is kept) for a mod it deletes. (status, switches)."""
    code, body = unless_busy(dev, lambda: dev.call(P.ids.CONFIG_GET, struct.pack('<I', 2)))
    return code, [] if code else body[20:].split(b'\0')[2].decode('ascii').split(',')


def _drop_switches(dev, ids):
    """Takes back what would turn ids off again, or delete them, at the next boot. (ok, line)."""
    code, waiting = _waiting(dev)
    mods = ['+' + mod_id for mod_id in sorted(ids) if '-' + mod_id in waiting]
    if mods:
        request = struct.pack('<II', 2, 0) + b'\0' + ','.join(mods).encode('ascii') + b'\0\0'
        request += hashlib.sha256(request).digest()
        code, _ = unless_busy(dev, lambda: dev.call(P.ids.CONFIG_SET, request))
    return not code, 'the mods could not be turned on (%s)' % device_jobs.plain(code) if code else ''


def _forget_starts(dev, interface):
    """Deletes what an Open-XY that was just replaced left of its crashes and unfinished starts: the new one would count
    them as its own, or keep every mod off for a record from a newer version. So would a newer version's request for one
    start without mods, which an older loader follows at every start; and the last start's status, when it may say that
    more mods can be on than the new one takes (interface: what it offers). (ok, line)."""
    gone = [*STARTS, *(() if unlimited(interface) else STATUS)]
    request = _json_object(_read(dev, NEXT_START) or b'')
    version = request.get('schema_version') if request else None
    if type(version) is int and version > 1:
        gone.append(NEXT_START)
    for path in gone:
        code, _ = unless_busy(dev, lambda path=path: dev.change(P.ids.DELETE_FILE, path))
        if code and code != P.ids.S_NOT_FOUND:
            return False, '%s could not be deleted (%s)' % (path.removeprefix('/yaffs2/'), device_jobs.plain(code))
    return True, ''


def _start_settings(dev, mods, interface):
    """settings.json from a newer Open-XY, from which the build just put in place would turn on nothing, is copied to
    SETTINGS_NEWER (whole before anything else changes), then replaced by older_settings. (ok, line): what was kept."""
    _, base, copied = _contract(dev, SETTINGS, _settings_whole)
    if base is None or merge_settings(base, (), interface) is not None:
        return True, ''
    fresh = older_settings(base, mods, interface)
    for path, data, last in ((SETTINGS_NEWER, base, False), (SETTINGS, fresh, copied)):
        ok, line = _write_contract(dev, path, data, last)
        if not ok:
            return ok, line
    return True, "; the newer Open-XY's mod settings are kept in %s" % SETTINGS_NEWER.removeprefix('/yaffs2/')


def take_over(dev, mods, last, numbers, interface):
    """Once a build with the loader is in place: what would keep its mods off goes (crash records, mods skipped after a
    crash, settings only a newer Open-XY reads), mods are turned on, and the files that go last (plan) are sent. As
    addOpenXyFirmware does (clients/ts/src/firmware.ts). (ok, line)."""
    kept = ''
    for step in (
        lambda: keep_numbers(dev, numbers, unskip=True),
        lambda: _forget_starts(dev, interface),
        lambda: _start_settings(dev, mods, interface),
    ):
        ok, kept = step()
        if not ok:
            return ok, kept
    ok, line = enable(dev, mods, {}, interface)
    if ok and last:
        ok, sent = send(dev, last)
        line = line if ok else sent
    return ok, line + kept if ok else line


def enable(dev, mods, numbers, interface):
    """Keeps the mods' numbers, then turns them on in settings.json, after their packages. (ok, line); a newer version is
    left as it is."""
    ok, line = keep_numbers(dev, numbers)
    if not ok:
        return ok, line
    existing, merged, copied = _merged(dev, mods, interface)
    if merged is None:
        return True, KEPT
    if merged != existing:
        ok, line = _write_contract(dev, SETTINGS, merged, copied)
        if not ok:
            return ok, line
    ok, line = _drop_switches(dev, mods)
    return ok, line or 'mods turned on: %d' % len(mods)
