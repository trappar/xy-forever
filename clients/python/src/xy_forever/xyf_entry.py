"""A firmware-library entry's records (docs/STORAGE.md) on the host: manifest.json and files.sha256. Offline only."""

import re

from . import package_records
from .common import crc32_hex, sha256_hex

ID = re.compile(r'^[a-z0-9_-]{1,31}$')
ID_RULE = 'id must be 1-31 of [a-z0-9_-]'  # the text every refusal of a bad id uses
KINDS = ('official', 'open-xy', 'unverified', 'custom')


def firmware_fields(name, version, kind, data):
    return dict(
        type='firmware',
        name=name,
        version=version or None,
        kind=kind,
        bytes=len(data),
        crc32=crc32_hex(data),
        sha256=sha256_hex(data),
    )


def firmware_document(name, version, kind, data):
    return package_records.document(firmware_fields(name, version, kind, data))


# The package manifests (docs/storage/packages.md, docs/STORAGE.md): the host twin of
# target/records/manifest.hpp. manifest_fields, parse_manifest and read_files_sha256 give the same answer as the
# device readers (tests/test_native_package_record.py, tests/test_manifest.py compare them); the writers emit only
# what they accept.
MANIFEST_LIMITS = dict(text=4096, line=255, keys=32, key=31, value=127)
MANIFEST_KEYS = (
    'type',
    'name',
    'version',
    'kind',
    'bytes',
    'crc32',
    'sha256',
    'content',
    'needs_os',
    'generation',
    'profile',
    'machine',
    'source',
    'licence',
    'machines',
    'loader',
)
MANIFEST_STATUS = (
    'ok',
    'too_large',
    'empty',
    'no_newline',
    'line_too_long',
    'bad_byte',
    'syntax',
    'bad_key',
    'duplicate_key',
    'too_many_keys',
    'value_too_long',
    'empty_value',
    'bad_number',
    'bad_hex',
    'bad_value',
    'unknown_type',
    'refused_type',
    'key_not_for_type',
    'missing_key',
)
TYPES = ('firmware', 'mod-base', 'mod', 'companion')
MACHINES = ('synth', 'drum', 'sample', 'effect', 'player', 'extension')
_CAPACITY = dict(name=48, version=32, content=32, generation=32, profile=32, source=128, licence=64)
_COMMON_KEYS = {'name', 'version', 'generation', 'profile', 'source', 'licence'}
_BASE_KEYS = _COMMON_KEYS | {'needs_os', 'machines'}
_FIRMWARE_KEYS = _BASE_KEYS | {'kind', 'bytes', 'crc32', 'sha256', 'content', 'loader'}
_ALLOWED = {
    None: _FIRMWARE_KEYS,
    'firmware': _FIRMWARE_KEYS,
    'mod-base': _BASE_KEYS,
    'mod': _COMMON_KEYS | {'machine'},
}
_NEEDS = {
    None: set(),
    'firmware': {'name', 'bytes', 'crc32', 'sha256'},
    'mod-base': {'profile', 'generation', 'needs_os'},
    'mod': {'name', 'machine', 'generation'},
}
_HEX = re.compile(rb'[0-9a-f]+')
_TOKEN = re.compile(rb'[a-z0-9][a-z0-9._-]*')


class ManifestError(ValueError):
    def __init__(self, status, line=0, key=None, type_=None):
        super().__init__('%s (line %d%s)' % (status, line, ', key ' + key if key else ''))
        self.status, self.line, self.key, self.type = status, line, key, type_


def _value(key, v):
    """The stored value of one known key, or the status refusing it."""
    if key == 'type':
        return (v.decode(), None) if v.decode() in TYPES else (None, 'unknown_type')
    if key == 'kind':
        # 'user' is a record written before the rename; it can go after the next release.
        kind = 'custom' if v.decode() == 'user' else v.decode()
        return (kind, None) if kind in KINDS else (None, 'bad_value')
    if key == 'machine':
        return (v.decode(), None) if v.decode() in MACHINES else (None, 'bad_value')
    if key == 'loader':
        return (v.decode(), None) if v in (b'yes', b'no') else (None, 'bad_value')
    if key in ('bytes', 'machines'):
        ok = (
            v.isdigit()
            and len(v) <= 10
            and (len(v) == 1 or v[:1] != b'0')
            and int(v) < (1 << 16 if key == 'machines' else 1 << 32)
        )
        return (int(v), None) if ok else (None, 'bad_number')
    if key in ('crc32', 'sha256', 'needs_os'):
        ok = _HEX.fullmatch(v) and len(v) == (8 if key == 'crc32' else 64)
        return (v.decode(), None) if ok else (None, 'bad_hex')
    if len(v) >= _CAPACITY[key]:
        return None, 'value_too_long'
    if key in ('generation', 'profile') and not _TOKEN.fullmatch(v):
        return None, 'bad_value'
    return v.decode(), None


def _known(name, value, fail):
    """One field (value: its bytes, trimmed): (its known key or None, the value stored); fail refuses it."""
    limit = MANIFEST_LIMITS['value']
    known = name if name in MANIFEST_KEYS else None
    if known is None:
        if len(value) > limit:
            fail('value_too_long')
        return None, None
    if not value:
        fail('empty_value', known)
    if len(value) > limit:
        fail('value_too_long', known)
    stored, status = _value(known, value)
    if status:
        fail(status, known)
    return known, stored


def _admit(fields, lines, type_):
    """The type's rules over the known fields read (lines: the line, or field, of each)."""
    if type_ == 'companion':
        raise ManifestError('refused_type', lines['type'], 'type', type_)
    extra = set(fields) - _ALLOWED[type_] - {'type'}
    if extra:
        key = min(extra, key=lines.get)
        raise ManifestError('key_not_for_type', lines[key], key, type_)
    needs = _NEEDS[type_]
    if type_ in (None, 'firmware') and ('generation' in fields or 'needs_os' in fields):
        needs = needs | {'generation', 'needs_os'}
    for key in MANIFEST_KEYS:
        if key in needs and key not in fields:
            raise ManifestError('missing_key', 0, key, type_)
    return fields


def manifest_fields(values):
    """A package record's fields (native_json.package_fields: {key: text}, in record order) -> {key: value} of the known
    keys present (bytes as int, hex as text), as the firmware's package_record reads them: edge spaces trimmed, the
    errors' line the field's position."""
    fields, lines, type_ = {}, {}, None
    for number, (name, text) in enumerate(values.items(), 1):

        def fail(status, key=None):
            raise ManifestError(status, number, key, type_)

        known, stored = _known(name, text.encode().strip(b' '), fail)
        if known is None:
            continue
        if known == 'type':
            type_ = stored
        fields[known], lines[known] = stored, number
    return _admit(fields, lines, type_)


def parse_manifest(data):
    """A manifest's strict text form (key=value lines) -> {key: value} of the known keys present (bytes as int, hex
    as text): the twin of manifest::parse and the web client's parseManifest."""
    limits = MANIFEST_LIMITS
    if len(data) > limits['text']:
        raise ManifestError('too_large')
    if not data:
        raise ManifestError('empty')
    if not data.endswith(b'\n'):
        n = data.count(b'\n') + 1
        raise ManifestError('no_newline', n)
    fields, seen, lines, type_ = {}, [], {}, None
    raw = data[:-1].split(b'\n')
    for number, line in enumerate(raw, 1):

        def fail(status, key=None):
            raise ManifestError(status, number, key, type_)

        if line.endswith(b'\r'):
            line = line[:-1]
        if len(line) > limits['line']:
            fail('line_too_long')
        if any(c != 9 and not 0x20 <= c <= 0x7E for c in line):
            fail('bad_byte')
        line = line.lstrip(b' \t')
        if not line or line.startswith(b'#'):
            continue
        m = re.match(rb'[a-z0-9_]*', line)
        key, rest = m.group(), line[m.end() :]
        if not key or len(key) > limits['key']:
            fail('bad_key')
        after = rest.lstrip(b' \t')
        if not after.startswith(b'='):
            fail('syntax' if not after or rest[:1] in (b' ', b'\t') else 'bad_key')
        value = after[1:].strip(b' \t')
        if b'\t' in value:
            fail('bad_byte')
        name = key.decode()
        if key in seen:
            fail('duplicate_key', name if name in MANIFEST_KEYS else None)
        if len(seen) == limits['keys']:
            fail('too_many_keys', name if name in MANIFEST_KEYS else None)
        seen.append(key)
        known, stored = _known(name, value, fail)
        if known is None:
            continue
        if known == 'type':
            type_ = stored
        fields[known], lines[known] = stored, number
    if not seen:
        raise ManifestError('empty', 0, None, type_)
    return _admit(fields, lines, type_)


def manifest_values(fields, extra=()):
    """The canonical manifest fields for the given keys (MANIFEST_KEYS order, then extra's other keys) as text;
    refused unless manifest_fields accepts them."""
    fields, unknown = dict(fields), []
    for key, value in extra:
        if not re.fullmatch(r'[a-z0-9_]{1,31}', key) or not str(value) or any(c in str(value) for c in '\r\n'):
            raise ManifestError('syntax')
        if key in fields:
            raise ManifestError('duplicate_key')
        if key in MANIFEST_KEYS:
            fields[key] = value
        else:
            unknown.append((key, value))
    values = {key: str(fields[key]) for key in MANIFEST_KEYS if fields.get(key) is not None}
    values.update((key, str(value)) for key, value in unknown)
    manifest_fields(values)
    return values


LIST_STATUS = (
    'ok',
    'empty',
    'no_newline',
    'line_too_long',
    'bad_hex',
    'syntax',
    'bad_path',
    'refused_path',
    'duplicate',
    'order',
    'too_many',
    'stopped',
)
LIST_LIMITS = dict(path=160, files=4096)


class ListError(ValueError):
    def __init__(self, status, line):
        super().__init__('files.sha256: %s (line %d)' % (status, line))
        self.status, self.line = status, line


_BAD_PATH_BYTE = re.compile(rb'[^\x20-\x7e]|[\\:]')


def _list_path_problem(rel):
    """Why a file-list path is malformed, before checking for refused names."""
    if not 0 < len(rel) <= LIST_LIMITS['path']:
        return 'longer than %d bytes' % LIST_LIMITS['path'] if rel else 'empty path'
    if _BAD_PATH_BYTE.search(rel):
        return 'a byte outside printable ASCII, or \\ or :'
    if any(not part or part.endswith((b'.', b' ')) for part in rel.split(b'/')):
        return 'an empty, "." or ".." name, or a name ending in "." or space'
    return None


def _refused_path(rel):
    return rel == b'files.sha256' or b'bootloader' in rel.lower()


def read_files_sha256(data):
    """files.sha256 bytes -> [(sha256 hex, path)] in file order, or ListError (device rules)."""
    entries, previous, line_length = [], None, 64 + 2 + LIST_LIMITS['path']
    lines = data.split(b'\n')
    for number, line in enumerate(lines[:-1], 1):
        if len(line) > line_length:
            raise ListError('line_too_long', number)
        if len(line) < 64 or not _HEX.fullmatch(line[:64]):
            raise ListError('bad_hex', number)
        if len(line) < 66 or line[64:65] != b' ' or line[65:66] not in (b' ', b'*'):
            raise ListError('syntax', number)
        path = line[66:]
        if _list_path_problem(path):
            raise ListError('bad_path', number)
        if _refused_path(path):
            raise ListError('refused_path', number)
        if previous is not None and path <= previous:
            raise ListError('duplicate' if path == previous else 'order', number)
        if len(entries) == LIST_LIMITS['files']:
            raise ListError('too_many', number)
        entries.append((line[:64].decode(), path.decode()))
        previous = path
    if lines[-1]:
        if len(lines[-1]) > line_length:
            raise ListError('line_too_long', len(lines))
        raise ListError('no_newline', len(lines))
    if not entries:
        raise ListError('empty', 0)
    return entries
