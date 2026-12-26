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
STATE = ROOT + '/state.json'
STATE_DAMAGED = ROOT + '/state.damaged.json'  # the loader's: until it is repaired, no number is given out
SCHEMA = 'open-xy.settings'
FORMAT = 4
HEADER = 32
MAX_FILE = 4 * 1024 * 1024
MAX_MANIFEST = 16 * 1024
MAX_SECTIONS = 32
# What the header's last word can be for each kind; a synth's has two forms. A kind not here is the loader's to judge.
KIND_WORDS = {'synth': (0, 16), 'drum': (1,), 'sample': (2,), 'effect': (3,), 'player': (4,), 'extension': (5,)}
# What the loader reads of settings.json: bytes, JSON values (keys included), nesting, IDs turned on
MAX_SETTINGS = 32 * 1024
MAX_VALUES = 2048
MAX_DEPTH = 16
MAX_ENABLED = 256
MAX_HELD = 256
MAX_SKIPPED = 32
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
    if zlib.crc32(data[:12] + bytes(4) + data[16:]) != crc:  # the checksum's own word reads as zero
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


def _within_limits(value):
    count, pending = 0, [(value, 0)]
    while pending:
        item, depth = pending.pop()
        count += 1
        if count > MAX_VALUES or depth > MAX_DEPTH:
            return False
        if isinstance(item, dict):
            count += len(item)
            pending += [(child, depth + 1) for child in item.values()]
        elif isinstance(item, list):
            pending += [(child, depth + 1) for child in item]
    return count <= MAX_VALUES


def merge_settings(existing, ids):
    """settings.json with ids turned on and everything else existing holds kept. None: existing is a newer version,
    which stays as it is. A missing or unreadable one (the loader turns nothing on from it) starts afresh."""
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
    data = (json.dumps(value, indent=1) + '\n').encode('ascii')
    on = sum(isinstance(entry, dict) and entry.get('enabled') is True for entry in modules.values())
    if len(data) > MAX_SETTINGS or on > MAX_ENABLED or not _within_limits(value):
        raise Refused('too many mods: open-xy/settings.json would hold more than Open-XY reads')
    return data


def _settings_whole(data):
    """Whether data is settings.json whole, of this version or a newer one."""
    value = _json_object(data)
    version = value.get('schema_version') if value and value.get('schema') == SCHEMA else None
    if type(version) is not int or version != 1:
        return type(version) is int and version > 1
    return all(isinstance(value.get(key, {}), dict) for key in ('modules', 'options'))


def _numbers(entry):
    """An entry of state.json's or layout.json's numbers, which projects name a mod by, as (pool, number, page): one of
    its kind's pool, and its page. None when it isn't one."""
    pools = [pool for pool in POOLS if pool in entry] if isinstance(entry, dict) else []
    if len(pools) != 1:
        return None
    number, page = entry[pools[0]], entry.get('page')
    if not all(type(n) is int and 1 <= n <= 255 for n in (number, page)):
        return None
    return pools[0], number, page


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


def _read_state(data):
    """(numbers, skipped) of state.json, whole and of this version (a missing one: empty); None: damaged, or newer."""
    if data is None:
        return {}, {}
    value = _json_object(data) if len(data) <= MAX_SETTINGS else None
    if value is None or value.get('schema') != 'open-xy.state' or value.get('schema_version') != 1:
        return None
    held, skipped = value.get('numbers', {}), value.get('skipped', {})
    if not _within_limits(value) or not isinstance(held, dict) or not isinstance(skipped, dict):
        return None
    if not all(re.fullmatch(r'[a-z][a-z0-9_]{0,18}', i) for i in (*held, *skipped)):
        return None
    numbers = {i: _numbers(entry) for i, entry in held.items()}
    for skip in skipped.values():
        if not isinstance(skip, dict) or not re.fullmatch(r'[0-9a-f]{8}', str(skip.get('crc32'))):
            return None
        if not re.fullmatch(r'[a-z0-9-]{1,23}', str(skip.get('reason'))):
            return None
    if None in numbers.values() or len(numbers) > MAX_HELD or len(skipped) > MAX_SKIPPED:
        return None
    slots = [slot for n in numbers.values() for slot in _taken(n)]
    return (numbers, skipped) if len(set(slots)) == len(slots) else None


def seed_state(existing, numbers):
    """state.json with each mod's numbers in it as well, as the loader writes it, or None: nothing to add, or existing is
    damaged or a newer version. A mod that has numbers there keeps them. One without a page of its own, or whose page
    another mod has, gets a free one; one whose number another mod has gets its own from the loader."""
    state = _read_state(existing)
    if state is None:
        return None
    held, skipped = state
    used = {slot for n in held.values() for slot in _taken(n)}
    before = len(held)
    # Pages of their own first, so that none of them is given away
    for mod_id, own in sorted(numbers.items(), key=lambda item: (item[1][2] is None, item[0])):
        if own[2] is None or ('page', own[2]) in used:
            own = (*own[:2], _free_page(mod_id, used))
        if own[2] and mod_id not in held and len(held) < MAX_HELD and not used.intersection(_taken(own)):
            held[mod_id] = own
            used.update(_taken(own))
    if len(held) == before:
        return None
    rows = ['  "%s": {"%s": %d, "page": %d}' % (i, *n) for i, n in sorted(held.items())]
    skips = [
        '  "%s": {"crc32": "%s", "reason": "%s"}' % (i, s['crc32'], s['reason']) for i, s in sorted(skipped.items())
    ]
    text = '{"schema": "open-xy.state", "schema_version": 1,\n"numbers": {\n%s},\n"skipped": {\n%s}}\n'
    return (text % tuple(',\n'.join(lines) + '\n' * bool(lines) for lines in (rows, skips))).encode()


def _previous(path):
    """Where Open-XY's site keeps a file while it replaces it."""
    return path.removesuffix('.json') + '.previous.json'


def _read(dev, path):
    """The file at path, or None when there is none."""
    code, data = unless_busy(dev, lambda: dev.read_all(path, limit=1 << 20))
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


def keep_numbers(dev, numbers):
    """Gives each mod its numbers from the build's layout, so projects made with it find it: before Open-XY first starts
    with it, and only where state.json has none. (ok, line)."""
    if numbers:
        stored, base, copied = _contract(dev, STATE, lambda data: _read_state(data) is not None)
        if stored is None and _read(dev, STATE_DAMAGED) is not None:
            return True, ''
        seeded = seed_state(base, numbers)
        if seeded is not None:
            return _write_contract(dev, STATE, seeded, copied)
    return True, ''


def _merged(dev, ids):
    """(settings.json as the OP-XY holds it, or None; the same with ids turned on, None for a newer version; whether that
    was made from the copy left of it)."""
    stored, base, copied = _contract(dev, SETTINGS, _settings_whole)
    return stored, merge_settings(base, ids), copied


def check(dev, mods):
    """Refuses, before anything is written, mods that settings.json has no room for."""
    _merged(dev, mods)


def send(dev, mods):
    """Writes each package ({mod ID: bytes}) that the OP-XY doesn't hold already. (ok, line)."""
    code, entries = unless_busy(dev, lambda: dev.list_dir(MODULES))
    if code and code != P.ids.S_NOT_FOUND:
        return False, 'open-xy/modules could not be read (%s)' % device_jobs.plain(code)
    held = {} if code else {raw: size for kind, size, raw in entries if kind == 0}
    sent = 0
    for mod_id, data in sorted(mods.items()):
        name = mod_id + '.xymod'
        path = MODULES + '/' + name
        if held.get(name.encode()) == len(data) and host_write.holds(dev, path, data) == (0, True):
            continue
        code = host_write.put(dev, data, path, say=lambda _: None)
        if code:
            return False, '%s could not be written (%s)' % (name, device_jobs.plain(code))
        sent += 1
    return True, 'mod files sent: %d of %d' % (sent, len(mods))


def _drop_switches(dev, ids):
    """Takes back the menu's switches (config.get's mods, protocol 1.58) that would turn ids off again at the next boot.
    (ok, line)."""
    code, body = unless_busy(dev, lambda: dev.call(P.ids.CONFIG_GET, struct.pack('<I', 2)))
    waiting = [] if code else body[20:].split(b'\0')[2].decode('ascii').split(',')
    mods = ['+' + mod_id for mod_id in sorted(ids) if '-' + mod_id in waiting]
    if mods:
        request = struct.pack('<II', 2, 0) + b'\0' + ','.join(mods).encode('ascii') + b'\0\0'
        request += hashlib.sha256(request).digest()
        code, _ = unless_busy(dev, lambda: dev.call(P.ids.CONFIG_SET, request))
    return not code, 'the mods could not be turned on (%s)' % device_jobs.plain(code) if code else ''


def enable(dev, mods, numbers):
    """Keeps the mods' numbers, then turns them on in settings.json, after their packages. (ok, line); a newer version is
    left as it is."""
    ok, line = keep_numbers(dev, numbers)
    if not ok:
        return ok, line
    existing, merged, copied = _merged(dev, mods)
    if merged is None:
        return True, KEPT
    if merged != existing:
        ok, line = _write_contract(dev, SETTINGS, merged, copied)
        if not ok:
            return ok, line
    ok, line = _drop_switches(dev, mods)
    return ok, line or 'mods turned on: %d' % len(mods)
