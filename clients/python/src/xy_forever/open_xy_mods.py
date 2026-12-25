"""The mod files of an Open-XY build with the loader (a ZIP's open-xy/ folder), put where the loader reads them:
/yaffs2/open-xy/modules/<id>.xymod and settings.json. Open-XY owns both formats (its docs/loadable-standard.md):
packages first, settings.json last, each written whole by one rename (host_write.py), nothing deleted, and state.json
never written. The same rules as clients/ts/src/open-xy-mods.ts (open-xy-mods.spec.ts)."""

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
SCHEMA = 'open-xy.settings'
FORMAT = 4
HEADER = 32
MAX_FILE = 4 * 1024 * 1024
MAX_MANIFEST = 16 * 1024
# What the loader reads of settings.json: bytes, JSON values (keys included), nesting, IDs turned on
MAX_SETTINGS = 32 * 1024
MAX_VALUES = 2048
MAX_DEPTH = 16
MAX_ENABLED = 256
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
    form, _, size, crc = struct.unpack_from('<HHII', data, 4)
    if form != FORMAT:
        return 'its package format is %d, not %d' % (form, FORMAT)
    if size != len(data):
        return 'its size is wrong'
    if zlib.crc32(data[:12] + bytes(4) + data[16:]) != crc:  # the checksum's own word reads as zero
        return 'its checksum is wrong'
    at, length = struct.unpack_from('<II', data, 20)
    fits = at >= HEADER and length <= MAX_MANIFEST and at + length <= len(data)
    manifest = _json_object(data[at : at + length]) if fits else None
    if manifest is None or manifest.get('schema') != 'open-xy.module':
        return 'its manifest is unreadable'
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


def _merged(dev, ids):
    """(settings.json as the OP-XY holds it, or None; the same with ids turned on, None for a newer version)."""
    code, data = unless_busy(dev, lambda: dev.read_all(SETTINGS, limit=1 << 20))
    if code and code != P.ids.S_NOT_FOUND:
        raise Refused('open-xy/settings.json could not be read (%s)' % device_jobs.plain(code))
    existing = None if code else data
    return existing, merge_settings(existing, ids)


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


def enable(dev, mods):
    """Turns the mods on in settings.json, after their packages. (ok, line); a newer version is left as it is."""
    existing, merged = _merged(dev, mods)
    if merged is None:
        return True, KEPT
    if merged != existing:
        code = host_write.put(dev, merged, SETTINGS, say=lambda _: None)
        if code:
            return False, 'open-xy/settings.json could not be written (%s)' % device_jobs.plain(code)
    return True, 'mods turned on: %d' % len(mods)
