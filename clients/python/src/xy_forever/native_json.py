"""Versioned XY Forever JSON records; the host twin of native/json.hpp.

Records are read straight into their fields (package_fields, config_read), as the
firmware reads them. JSON identity is independent of the package's display version. The device's own small records (settings, state slots,
jobs, ...) use the same identity and bounds: record() writes them as the firmware's
json::Writer does, byte for byte.
"""

import json
import re
import zlib

PACKAGE_SCHEMA = 'xy-forever.package'
CONFIG_SCHEMA = 'xy-forever.config'
# The device's own records (docs/storage/native-json/schemas.md "Device records").
SETTINGS_SCHEMA = 'xy-forever.settings'
STATE_SCHEMA = 'xy-forever.state'
JOB_SCHEMA = 'xy-forever.job'
PACK_SCHEMA = 'xy-forever.pack'
CONVERGED_SCHEMA = 'xy-forever.converged'
ONBOARDING_SCHEMA = 'xy-forever.onboarding'
FOUND_SCHEMA = 'xy-forever.found'  # #407: what the first start found
CONTENT_STATE_SCHEMA = 'xy-forever.content-state'
WORKSPACE_STATE_SCHEMA = 'xy-forever.workspace-state'  # #508: per-firmware workspace swapping
DOCUMENT_BYTES, PROPERTY_COUNT, FIELD_COUNT, LIST_COUNT, MAX_DEPTH = 8448, 128, 32, 96, 4
VALUE_BYTES, KEY_BYTES = 127, 31
NUMBERS = frozenset(
    'bytes machines module_base module_bytes stock_bytes edits objects extensions code data '
    'state runtime_code runtime_data runtime_state catalog_engine_at catalog_fx_at catalog_seq_at '
    'stock_records reserved_bytes heap_fill_base heap_fill_bytes expanded_module_base order link presets'.split()
)
ADDRESSES = frozenset(('module_base', 'heap_fill_base', 'expanded_module_base'))
OPTIONAL_NUMBERS = frozenset(('engine', 'effect', 'player', 'page'))
LISTS = frozenset(('services', 'features', 'claims', 'accessors'))


class RecordError(ValueError):
    """Useful refusal for a present JSON record; callers must not fall back."""


def _need(condition, message):
    if not condition:
        raise RecordError(message)


def _uint(value):
    _need(type(value) is int and 0 <= value <= 0xFFFFFFFF, 'JSON field type or integer range')
    return value


def _text(value, maximum=VALUE_BYTES):
    _need(
        isinstance(value, str) and len(value) <= maximum and all(0x20 <= ord(c) <= 0x7E for c in value),
        'JSON field text',
    )
    return value


def _pairs(pairs):
    out = {}
    for key, value in pairs:
        _need(key not in out, 'duplicate JSON field')
        out[key] = value
    return out


def parse(data, schema):
    """Parse bounded JSON without modifying raw bytes needed by source/hash checks."""
    if isinstance(data, str):
        data = data.encode()
    _need(0 < len(data) <= DOCUMENT_BYTES, 'JSON document size')
    escaped = False
    for c in data:
        _need(c != 0, 'JSON syntax')
        _need(not (escaped and c == ord('u')), 'Unicode escapes unsupported in native JSON')
        escaped = not escaped and c == ord('\\')
    try:
        root = json.loads(
            data,
            object_pairs_hook=_pairs,
            parse_int=lambda number: -0.0 if number == '-0' else int(number),
            parse_constant=lambda _: (_ for _ in ()).throw(RecordError('JSON number')),
        )
    except (ValueError, UnicodeError, RecursionError) as error:
        raise RecordError(str(error)) from error
    _need(isinstance(root, dict), 'JSON object required')
    count, pending = 0, [(root, 0)]
    while pending:
        value, depth = pending.pop()
        count += 1
        _need(count <= PROPERTY_COUNT, 'JSON property limit')
        if isinstance(value, str):
            _text(value)
        if isinstance(value, (dict, list)):
            _need(depth < MAX_DEPTH, 'JSON nesting limit')
            _need(len(value) <= (FIELD_COUNT + 2 if isinstance(value, dict) else LIST_COUNT), 'JSON capacity')
            if isinstance(value, dict):
                _need(all(len(key) <= KEY_BYTES for key in value), 'JSON field name limit')
            pending.extend((v, depth + 1) for v in (value.values() if isinstance(value, dict) else value))
    _need(root.get('schema') == schema, 'unsupported JSON schema')
    _need(type(root.get('schema_version')) is int and root['schema_version'] == 1, 'unsupported JSON schema version')
    return root


def _scalar(key, value):
    if key in NUMBERS | OPTIONAL_NUMBERS:
        if value is None and key in OPTIONAL_NUMBERS:
            return '-'
        number = _uint(value)
        return '0x%08x' % number if key in ADDRESSES else str(number)
    if key in LISTS:
        _need(isinstance(value, list) and len(value) <= LIST_COUNT, 'JSON list type or limit')
        for item in value:
            _need(_text(item) and ',' not in item, 'JSON list item')
        return ','.join(value) or '-'
    if key == 'catalog_number':
        if value is None:
            return '-'
        _need(isinstance(value, list) and len(value) == 2, 'JSON catalog_number pair')
        return ','.join(str(_uint(n)) for n in value)
    if key == 'cpu_peak_percent':
        _need(type(value) in (int, float), 'JSON CPU percent')
        return str(value)
    return _text(value)


def package_fields(data):
    """JSON package -> {field: its value as text} in record order (numbers in decimal, addresses as 0x%08x, lists
    and pairs comma-joined, null as -), every field checked and the record's field budget (each field a name=value
    line, LF: at most 4096 bytes) kept, as the firmware's package_record reads it."""
    root = parse(data, PACKAGE_SCHEMA)
    fields = {k: v for k, v in root.items() if k not in ('schema', 'schema_version')}
    _need('type' in fields and len(fields) <= FIELD_COUNT, 'JSON package fields')
    out, budget = {}, 0
    for key, value in fields.items():
        _need(re.fullmatch(r'[a-z0-9_]{1,31}', key), 'JSON field name')
        scalar = _scalar(key, value)
        _need(len(scalar) <= VALUE_BYTES, 'JSON field value limit')
        out[key] = scalar
        budget += len(key) + len(scalar) + 2
    _need(budget <= 4096, 'JSON capacity')
    return out


def package_document(fields):
    """Existing validated native field values -> their typed JSON representation."""
    out = dict(schema=PACKAGE_SCHEMA, schema_version=1)
    for key, value in fields.items():
        if value is None:
            continue
        if key in NUMBERS | OPTIONAL_NUMBERS:
            value = (
                None if value == '-' and key in OPTIONAL_NUMBERS else int(str(value), 16 if key in ADDRESSES else 10)
            )
        elif key in LISTS:
            value = [] if value in ('', '-') else str(value).split(',')
        elif key == 'catalog_number':
            value = None if value == '-' else [int(n) for n in str(value).split(',')]
        elif key == 'cpu_peak_percent':
            value = float(value)
        out[key] = value
    data = (json.dumps(out, ensure_ascii=False, separators=(',', ':'), allow_nan=False) + '\n').encode()
    package_fields(data)
    return data


def config_read(data):
    """config.json -> its root ({desired, built}), every field checked and the record's field budget (each field a
    name=value line, LF, plus format=1: at most 2048 bytes) kept, as the firmware's json::config_read reads it."""
    root = parse(data, CONFIG_SCHEMA)
    desired, built = root.get('desired'), root.get('built')
    _need(isinstance(desired, dict), 'JSON desired object')
    budget = len('format=1\n')
    for key in ('base', 'profile', 'generation', 'memory'):
        value = _text(desired.get(key), 31)
        if key != 'memory':
            _need(
                re.fullmatch(r'[a-z0-9_-]+' if key == 'base' else r'(?:[a-z0-9][a-z0-9._-]*)?', value),
                'JSON configuration identifier',
            )
        _need(key != 'memory' or value in ('standard', 'expanded'), 'JSON memory choice')
        budget += len(key) + len(value) + 2
    _need(type(desired.get('unverified')) is bool, 'JSON unverified boolean')
    budget += len('unverified=0\n')
    safe = desired.get('safe', False)
    _need(type(safe) is bool, 'JSON safe boolean')
    budget += len('safe=1\n') if safe else 0
    _need('built' in root and (built is None or isinstance(built, dict)), 'JSON built object or null')
    if built is not None:
        for key in ('base', 'generation', 'memory', 'slot', 'sha256'):
            _text(built.get(key), 64 if key == 'sha256' else 31)
        _need(built['memory'] in ('standard', 'expanded') and built['slot'] in ('mods-a', 'mods-b'), 'JSON built state')
        _need(
            re.fullmatch(r'[a-z0-9_-]+', built['base'])
            and re.fullmatch(r'[a-z0-9][a-z0-9._-]*', built['generation'])
            and re.fullmatch(r'[0-9a-f]{64}', built['sha256']),
            'JSON generated build identity',
        )
        count, selected = _uint(built.get('count')), _uint(built.get('set'))
        _need(count <= LIST_COUNT, 'JSON build selection count')
        expanded = ' expanded' if built['memory'] == 'expanded' else ''
        budget += len(
            'built=%s %s %08x %d%s\nslot=%s\nstamp=%s\n'
            % (built['base'], built['generation'], selected, count, expanded, built['slot'], built['sha256'])
        )
    mods = desired.get('mods')
    _need(isinstance(mods, list) and len(mods) <= LIST_COUNT, 'JSON mods list')
    for mod in mods:
        _need(
            isinstance(mod, str)
            and len(mod) <= (36 if mod.startswith('ext-') else 31)
            and re.fullmatch(r'[a-z0-9_.-]+', mod),
            'JSON mod identifier',
        )
    _need(len(set(mods)) == len(mods), 'duplicate JSON selection')
    budget += _pack_budget(desired) + len('mods=%s\n' % ','.join(mods))
    _need(budget <= 2048, 'JSON capacity')
    return root


def _pack_names(names):
    """#290: a list of pack names (a pack folder or the .tfw it is in): printable ASCII without / \\ : , \", at most 63
    bytes, not ending in . or a space; no duplicates."""
    _need(isinstance(names, list) and len(names) <= LIST_COUNT, 'JSON pack list')
    for name in names:
        _need(
            isinstance(name, str)
            and 0 < len(name) <= 63
            and re.fullmatch(r'[\x20-\x7e]+', name)
            and not re.search(r'[/\\:,"]', name)
            and name[-1] not in '. ',
            'JSON pack name',
        )
    _need(len(set(names)) == len(names), 'duplicate JSON pack')
    return names


def _pack_budget(desired):
    """#290: desired.packs (the packs turned on; #413: one list for every base), desired.deleted (delete marks) and
    (#424) desired.off (the packs without our records turned off), each checked; their share of the field budget
    (packs when present, the others when they name any)."""
    budget = 0
    packs = desired.get('packs')
    if packs is not None:
        budget += len('packs=%s\n' % ','.join(_pack_names(packs)))
    for key in ('deleted', 'off'):  # #424: off, the packs without our records turned off
        names = _pack_names(desired.get(key, []))
        if names:
            budget += len('%s=%s\n' % (key, ','.join(names)))
    return budget


def config_document(fields):
    """Validated legacy/native selection fields -> independent desired/build objects."""
    desired = {key: fields.get(key, '') for key in ('base', 'profile', 'generation')}
    desired.update(memory=fields.get('memory', 'standard'), unverified=str(fields.get('unverified', '0')) == '1')
    if str(fields.get('safe', '0')) == '1':
        desired['safe'] = True
    desired['mods'] = fields['mods'].split(',') if fields.get('mods') else []
    if 'packs' in fields:
        desired['packs'] = fields['packs'].split(',') if fields['packs'] else []
    for key in ('deleted', 'off'):
        if fields.get(key):
            desired[key] = fields[key].split(',')
    built = None
    if fields.get('built') and fields.get('slot') in ('mods-a', 'mods-b'):
        parts = fields['built'].split(' ')
        _need(len(parts) in (4, 5), 'legacy built state')
        built = dict(
            base=parts[0],
            generation=parts[1],
            set=int(parts[2], 16),
            count=int(parts[3]),
            memory='expanded' if len(parts) == 5 and parts[4] == 'expanded' else 'standard',
            slot=fields['slot'],
            sha256=fields.get('stamp', ''),
        )
    data = (
        json.dumps(
            dict(schema=CONFIG_SCHEMA, schema_version=1, desired=desired, built=built),
            separators=(',', ':'),
            ensure_ascii=False,
            allow_nan=False,
        )
        + '\n'
    ).encode()
    config_read(data)
    return data


def record(schema, fields):
    """A device record as the firmware writes it (json::Writer): compact, the schema identity first, then fields in
    order, one LF. Values are printable ASCII text, unsigned integers or booleans."""
    for value in fields.values():
        if isinstance(value, str):
            _text(value)
        elif type(value) is not bool:
            _uint(value)
    out = {'schema': schema, 'schema_version': 1, **fields}
    return (json.dumps(out, separators=(',', ':')) + '\n').encode('ascii')


def version(data, schema):
    """The schema_version of a record of schema (a higher one: a newer XY Forever's), 0 when it is none."""
    try:
        root = json.loads(data)
    except (ValueError, UnicodeError, RecursionError):
        return 0
    if not isinstance(root, dict) or root.get('schema') != schema or type(root.get('schema_version')) is not int:
        return 0
    return max(root['schema_version'], 0)


def state_slot(fields, seq):
    """A state slot (state-a.json, state-b.json): fields (default, once, stage2, stage2_previous, stage2_tries; empty
    ones left out), seq, then crc32: the CRC-32 of every byte before the comma that precedes it."""
    body = record(STATE_SCHEMA, {**{k: v for k, v in fields.items() if v}, 'seq': seq})[:-2]
    return body + b',"crc32":"%08x"}\n' % (zlib.crc32(body) & 0xFFFFFFFF)


def parse_state_slot(data):
    """A state slot's fields (seq included), or None when it is not a valid slot (its CRC, its schema)."""
    at = data.rfind(b',"crc32":"')
    if at < 0:
        return None
    try:
        root = parse(data, STATE_SCHEMA)
    except RecordError:
        return None
    crc = root.get('crc32')
    if not isinstance(crc, str) or crc != '%08x' % (zlib.crc32(data[:at]) & 0xFFFFFFFF):
        return None
    if type(root.get('seq')) is not int:
        return None
    return root


def content_state(state, entry='', files=()):
    """content-state.json as the content switch writes it: the head on its own line (state, then entry for installed
    or target for switching), then one file per line, [path] or [path, sha256]. The device reads the head by its exact
    bytes and the files line by line, so this layout is the format."""
    head = {'state': state}
    if entry:
        head['entry' if state == 'installed' else 'target'] = entry
    lines = [json.dumps(list(f), separators=(',', ':')) for f in files]
    first = record(CONTENT_STATE_SCHEMA, head)[:-2] + b',"files":['
    return first + b'\n' + ',\n'.join(lines).encode('ascii') + (b'\n' if lines else b'') + b']}\n'


def content_state_head(data):
    """The head of content-state.json (its first line, which is enough to know what content/ matches): the fields
    without files, or None when it is not one. A cut record or another schema reads as None (switching)."""
    first = bytes(data).split(b'\n', 1)[0]
    if not first.endswith(b',"files":['):
        return None
    try:
        root = parse(first + b']}', CONTENT_STATE_SCHEMA)
    except RecordError:
        return None
    return {k: v for k, v in root.items() if k not in ('schema', 'schema_version', 'files')}
