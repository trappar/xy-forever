"""Open-XY builder ZIPs (open-xy.com's download: os.ldr, content/..., build.json, layout.json).

Checked on the computer before anything goes to the OP-XY; the same rules and entry files as the TypeScript client
(clients/ts/src/open-xy-zip.ts and firmware.ts, byte for byte: firmware-parity.spec.ts). Used by `xyf add` and
`xyf dev [--persist] open-xy.zip`.
"""

import io
import json
import re
import zipfile
import zlib
from dataclasses import dataclass
from pathlib import Path

from . import depth, dev_entry, moddev, modsend, native_json, package_records, package_store
from . import usb_proto as P
from .device_client import SLOTS, current_state
from .xyf_entry import read_files_sha256

BUILD_FORMAT = 'opxy-kit-build/1'
LAYOUT_FORMAT = 'opxy-layout/1'
PROFILE = dev_entry.PROFILE
OPEN_XY_CONTENT = 'open-xy'
MAX_MEMBERS = 4096
MAX_TOTAL_BYTES = 32 * 1024 * 1024
MAX_META_BYTES = 256 * 1024
MAX_CONTENT_FILE = 4 * 1024 * 1024
MAX_LIST_PATH = 160
HEX64 = re.compile(r'[0-9a-f]{64}\Z')
PRINTABLE = re.compile(r'[\x20-\x7e]+\Z')
RESERVED_NAMES = ('development a', 'development b', 'development c')
STOCK_ID = 'opxy-121'
CATALOG = 'content/op1_factory.json'
CONFIG = package_store.ROOT + '/config.json'


@dataclass(frozen=True)
class OpenXyBundle:
    """A checked Open-XY builder ZIP ready to install as a library entry with its own content/."""

    version: str
    os_ldr: bytes
    content: dict[str, bytes]
    machines: tuple[str, ...]
    extensions: tuple[str, ...]


def is_zip_data(data):
    """True when data starts with a ZIP local-header or empty-archive signature (PK\\x03\\x04 or PK\\x05\\x06)."""
    return len(data) >= 4 and data[:4] in (b'PK\x03\x04', b'PK\x05\x06')


def is_zip_path(path):
    """True when path is a regular file with a .zip suffix or ZIP magic bytes."""
    path = Path(path)
    if not path.is_file():
        return False
    if path.suffix.lower() == '.zip':
        return True
    try:
        with path.open('rb') as handle:
            return is_zip_data(handle.read(4))
    except OSError:
        return False


def _read_zip_members(data):
    if len(data) < 22:
        raise dev_entry.Refused('it is not a ZIP file.')
    try:
        zf = zipfile.ZipFile(io.BytesIO(data), 'r')
    except zipfile.BadZipFile as error:
        raise dev_entry.Refused('it is not a usable ZIP file (%s).' % error) from None
    with zf:
        infos = zf.infolist()
        if len(infos) > MAX_MEMBERS:
            raise dev_entry.Refused('the ZIP file has more than %d entries.' % MAX_MEMBERS)
        out = {}
        total_unpacked = 0
        for info in infos:
            name = info.filename
            if name.endswith('/'):
                if info.file_size != 0 or info.compress_size != 0:
                    raise dev_entry.Refused('the ZIP file is damaged (%s is a non-empty folder entry).' % name)
                continue
            if name in out:
                raise dev_entry.Refused('the ZIP file lists %s more than once.' % name)
            if info.flag_bits & 1:
                raise dev_entry.Refused('the ZIP file is encrypted (%s).' % name)
            if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
                raise dev_entry.Refused('the ZIP file uses an unsupported compression method for %s.' % name)
            max_for_member = (
                dev_entry.MAX_IMAGE
                if name == 'os.ldr'
                else MAX_META_BYTES
                if name in ('build.json', 'layout.json')
                else MAX_CONTENT_FILE
            )
            if info.file_size > max_for_member:
                raise dev_entry.Refused('%s is too large (%s bytes).' % (name, f'{info.file_size:,}'))
            total_unpacked += info.file_size
            if total_unpacked > MAX_TOTAL_BYTES:
                raise dev_entry.Refused('the ZIP file is larger than an Open-XY build can be.')
            try:
                with zf.open(info, 'r') as member:
                    body = member.read(max_for_member + 1)
            except (zipfile.BadZipFile, RuntimeError, zlib.error, EOFError) as error:
                raise dev_entry.Refused('the ZIP file is damaged (%s: %s).' % (name, error)) from None
            if len(body) != info.file_size:
                raise dev_entry.Refused('the ZIP file is damaged (unpacked size mismatch for %s).' % name)
            if (zlib.crc32(body) & 0xFFFFFFFF) != info.CRC:
                raise dev_entry.Refused('the ZIP file is damaged (CRC mismatch for %s).' % name)
            out[name] = body
    return out


def _parse_json_object(raw, label):
    try:
        value = json.loads(raw.decode('utf-8'))
    except (UnicodeDecodeError, ValueError) as error:
        raise dev_entry.Refused('%s is not valid JSON (%s).' % (label, error)) from None
    if not isinstance(value, dict):
        raise dev_entry.Refused('%s must be a JSON object.' % label)
    return value


def _check_content_path(rel):
    listed = 'content/' + rel
    if not rel or len(listed) > MAX_LIST_PATH:
        raise dev_entry.Refused('content path is empty or too long: %s.' % listed)
    if not PRINTABLE.fullmatch(rel) or any(ch in rel for ch in '\\:"'):
        raise dev_entry.Refused('content path has unsupported characters: %s.' % listed)
    if 'bootloader' in rel.lower():
        raise dev_entry.Refused('content path is not allowed: %s.' % listed)
    parts = rel.split('/')
    if any(not part or part in ('.', '..') or part[-1] in '. ' for part in parts):
        raise dev_entry.Refused('content path is not usable: %s.' % listed)
    first = parts[0].lower()
    if first in ('dlc', 'user'):
        raise dev_entry.Refused('content path may not touch %s/: %s.' % (first, listed))
    if depth.refusal('/yaffs2/xy-forever/firmware/x/' + listed):
        raise dev_entry.Refused(
            'content path is too deep for the OP-XY (%s: at most 2 subfolders inside content/).' % listed
        )


def _string_list(value, label):
    if value is None:
        return ()
    if not isinstance(value, list) or not all(isinstance(item, str) for item in value):
        raise dev_entry.Refused('%s must be a list of names.' % label)
    return tuple(value)


def parse_zip_bytes(data):
    """Parse and check an Open-XY builder ZIP from raw bytes, or raise dev_entry.Refused."""
    members = _read_zip_members(data)
    build_raw = members.get('build.json')
    if build_raw is None:
        raise dev_entry.Refused('it is not an Open-XY build ZIP (missing build.json).')
    build = _parse_json_object(build_raw, 'build.json')
    if build.get('format') != BUILD_FORMAT:
        raise dev_entry.Refused('unsupported Open-XY build format (%s).' % build.get('format', 'missing'))
    if build.get('source_sha256') != dev_entry.STOCK_SHA256:
        raise dev_entry.Refused('this Open-XY build was not built from stock OP-XY OS 1.2.1.')

    version = ''
    if 'version' in build and build['version'] is not None:
        raw_version = build['version']
        if (
            not isinstance(raw_version, str)
            or not raw_version.strip()
            or len(raw_version) > 31
            or not PRINTABLE.fullmatch(raw_version)
            or '=' in raw_version
        ):
            raise dev_entry.Refused('build.json has an invalid version.')
        version = raw_version.strip()

    files_obj = build.get('files')
    if not isinstance(files_obj, dict):
        raise dev_entry.Refused('build.json files must be a JSON object.')
    expected = {}
    for path, digest in files_obj.items():
        if not isinstance(digest, str) or not HEX64.fullmatch(digest):
            raise dev_entry.Refused('build.json has an invalid hash for %s.' % path)
        if path != 'os.ldr' and not path.startswith('content/'):
            raise dev_entry.Refused('build.json lists an unsupported file: %s.' % path)
        expected[path] = digest
    if 'os.ldr' not in expected:
        raise dev_entry.Refused('the Open-XY build ZIP is missing os.ldr.')
    if CATALOG not in expected:
        raise dev_entry.Refused('the Open-XY build ZIP is missing content/op1_factory.json.')

    allowed = set(expected) | {'build.json', 'layout.json'}
    extras = sorted(name for name in members if name not in allowed)
    if extras:
        raise dev_entry.Refused('the ZIP contains unexpected files: %s.' % ', '.join(extras[:5]))
    missing = sorted(name for name in expected if name not in members)
    if missing:
        raise dev_entry.Refused('the Open-XY build ZIP is missing %s.' % ', '.join(missing[:5]))

    for path, want in expected.items():
        if dev_entry.sha256(members[path]) != want:
            raise dev_entry.Refused('%s does not match its SHA-256 in build.json.' % path)

    os_ldr = members['os.ldr']
    dev_entry.check_image(os_ldr)

    machines, extensions = (), ()
    layout_raw = members.get('layout.json')
    if layout_raw is not None:
        layout = _parse_json_object(layout_raw, 'layout.json')
        if layout.get('format') != LAYOUT_FORMAT:
            raise dev_entry.Refused('unsupported Open-XY layout format (%s).' % layout.get('format', 'missing'))
        if 'profile' in layout and layout['profile'] is not None and layout['profile'] != PROFILE:
            raise dev_entry.Refused('this Open-XY build targets %s, not %s.' % (layout['profile'], PROFILE))
        machines = _string_list(layout.get('selected'), 'layout.json selected')
        extensions = _string_list(layout.get('extensions'), 'layout.json extensions')

    content_paths = sorted(p[len('content/') :] for p in expected if p.startswith('content/'))
    if len(content_paths) + 2 > MAX_MEMBERS:
        raise dev_entry.Refused('the Open-XY build has too many content files.')
    content = {}
    for rel in content_paths:
        _check_content_path(rel)
        content[rel] = members['content/' + rel]

    return OpenXyBundle(version=version, os_ldr=os_ldr, content=content, machines=machines, extensions=extensions)


def parse_zip(path):
    """Read and check an Open-XY builder ZIP file on disk."""
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        raise dev_entry.Refused('cannot read %s (%s)' % (path, error)) from None
    return parse_zip_bytes(data)


def default_name(bundle):
    """Suggested display name for an Open-XY bundle (at most 47 characters)."""
    suggested = 'Open-XY %s' % bundle.version if bundle.version else 'Open-XY'
    return suggested[:47].strip()


def name_refusal(name):
    """Why name cannot be a firmware's name, or None (matches clients/ts/src/firmware.ts nameRefusal)."""
    if not name.strip():
        return 'Give the firmware a name.'
    if len(name) > 47:
        return 'A name has at most 47 characters.'
    if not PRINTABLE.fullmatch(name) or '=' in name:
        return 'A name holds plain letters, digits and signs (no =).'
    if name != name.strip():
        return 'A name does not start or end with a space.'
    if name.lower() in RESERVED_NAMES:
        return '%s is kept for xyf dev --persist: choose another name.' % name
    return None


def user_id(name, taken):
    """A new entry's id from its name: `user-` and the name's letters and digits, unique among taken."""
    used = set(taken)
    slug = re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')[:22].rstrip('-') or 'firmware'
    n = 1
    while True:
        candidate = 'user-%s%s' % (slug, '' if n == 1 else '-%d' % n)
        if candidate not in used:
            return candidate
        n += 1


def entry_files(bundle, name, source=''):
    """The library entry files for an Open-XY bundle (matches clients/ts/src/firmware.ts openXyFirmwareFiles)."""
    digest = dev_entry.sha256(bundle.os_ldr)
    fields = dict(
        type='firmware',
        name=name,
        kind=dev_entry.KIND_OPEN_XY,
        bytes=len(bundle.os_ldr),
        crc32='%08x' % (zlib.crc32(bundle.os_ldr) & 0xFFFFFFFF),
        sha256=digest,
        content=OPEN_XY_CONTENT,
        source=source or None,
        machines=len(bundle.machines) if bundle.machines else None,
    )
    files = {
        package_records.NATIVE: package_records.document(fields),
        'os.ldr': bundle.os_ldr,
        **{'content/' + rel: data for rel, data in bundle.content.items()},
    }
    try:
        files['files.sha256'] = package_store.list_text(files)
        package_store.validate(files)
    except ValueError as error:
        raise dev_entry.Refused('the build cannot be a library entry: %s' % error) from None
    return files


def _replaceable(entry_id, kind):
    return kind in (dev_entry.KIND_USER, dev_entry.KIND_OPEN_XY) and entry_id != dev_entry.ENTRY


def _library_entries(dev):
    """[(id, fields)] for every folder under firmware/."""
    code, entries = dev.list_dir(package_store.LIBRARY)
    if code == P.ids.S_NOT_FOUND:
        return []
    if code:
        raise dev_entry.Refused('the library could not be read (%s)' % moddev.plain(code))
    found = []
    for kind, _, raw in sorted(entries, key=lambda item: item[2]):
        if kind != 1:
            continue
        entry_id = raw.decode('utf-8', 'replace')
        code, data = dev.read_all('%s/%s/%s' % (package_store.LIBRARY, entry_id, package_records.NATIVE), limit=4096)
        fields = {}
        if not code:
            try:
                fields = package_records.parse(data)
            except ValueError:
                fields = {}
        found.append((entry_id, fields))
    return found


def _check_official_content(dev, content):
    code, data = dev.read_all('%s/%s/content.sha256' % (package_store.LIBRARY, STOCK_ID), limit=1 << 20)
    if code == P.ids.S_NOT_FOUND:
        return
    if code:
        raise dev_entry.Refused('could not read official content list (%s)' % moddev.plain(code))
    official = {path for _, path in read_files_sha256(data)}
    for rel in content:
        if rel != 'op1_factory.json' and rel in official:
            raise dev_entry.Refused('content/%s would replace an official OS file' % rel)


def _active_switch_plan(dev, entry_id, entries):
    """(restore_before_id_or_None, activate_after_bool) when replacing entry_id."""
    code, record = dev.read_all(dev_entry.CONTENT_STATE, limit=1 << 20)
    head = None
    if code == 0:
        head = native_json.content_state_head(record)
        if not head or head.get('state') == 'switching':
            raise dev_entry.Refused('content needs repair on your OP-XY: repair it before replacing a firmware')
    elif code == P.ids.S_NOT_FOUND:
        old_code, _ = dev.read_file(dev_entry.CONTENT_STATE + '.old', 0, 16)
        if old_code == 0:
            raise dev_entry.Refused('content needs repair on your OP-XY: repair it before replacing a firmware')
    else:
        raise dev_entry.Refused('could not read content state (%s)' % moddev.plain(code))

    installed_here = bool(head and head.get('state') == 'installed' and head.get('entry') == entry_id)
    restore_before = None
    if installed_here:
        official = next((eid for eid, _ in entries if eid == STOCK_ID), None) or next(
            (eid for eid, f in entries if f.get('kind') == 'official'), None
        )
        if official is None:
            raise dev_entry.Refused('switch to another firmware before replacing this one')
        restore_before = official

    activate_after = installed_here
    if not activate_after:
        slots = {}
        for path in SLOTS:
            c, body = dev.read_file(path)
            slots[path] = body if c == 0 else None
        state = current_state(slots)
        running = state[2].get('default') if state else None
        saved_base = ''
        for cfg_path in (CONFIG, CONFIG + '.old'):
            cfg_code, cfg_data = dev.read_all(cfg_path, limit=4096)
            if cfg_code == 0:
                try:
                    saved_base = (
                        native_json.parse(cfg_data, native_json.CONFIG_SCHEMA).get('desired', {}).get('base', '')
                    )
                except ValueError:
                    saved_base = ''
                break
        activate_after = running == entry_id or saved_base == entry_id
    return restore_before, activate_after


def _set_default(dev, entry_id, detail=lambda line: None):
    """library.set_default of entry_id, following its content switch job when started."""
    code, _ = moddev.patient(dev, lambda: dev.set_default(entry_id))
    if code == P.ids.S_STARTED:
        final = modsend.wait(dev, 0, out=detail)
        if final is None or final['phase'] != modsend.DONE:
            reason = final.get('detail') if final else 'content switch failed'
            return False, 'content switch failed: %s' % (reason or 'no reason given')
        modsend.served(dev)
        return True, '%s content in place' % entry_id
    if code:
        return False, moddev.plain(code)
    return True, '%s selected' % entry_id


def add_bundle(dev, bundle, *, name=None, replace=None, out=print, detail=lambda line: None):
    """Add or replace an Open-XY bundle in the OP-XY's library. Returns exit code (0 ok, 1 failed, 2 refused)."""
    entries = _library_entries(dev)
    _check_official_content(dev, bundle.content)

    source = ''
    restore_before, activate_after = None, False
    if replace:
        found = next(((eid, f) for eid, f in entries if eid == replace), None)
        if found is None or not _replaceable(found[0], found[1].get('kind', '')):
            raise dev_entry.Refused('only a firmware added before can be replaced (%s)' % replace)
        entry_id = found[0]
        target_name = found[1].get('name') or entry_id
        source = found[1].get('source', '')
        restore_before, activate_after = _active_switch_plan(dev, entry_id, entries)
    else:
        target_name = default_name(bundle) if name is None else name
        why = name_refusal(target_name)
        if why:
            raise dev_entry.Refused(why)
        for _, fields in entries:
            taken = fields.get('name', '')
            if taken and taken.lower() == target_name.lower():
                raise dev_entry.Refused(
                    'your OP-XY has a firmware named %s already: use --replace or another --name' % taken
                )
        if len(entries) >= dev_entry.LIBRARY_MAX:
            raise dev_entry.Refused(
                'your OP-XY has %d firmwares, as many as it holds: delete one on its Firmware page, or use --replace'
                % dev_entry.LIBRARY_MAX
            )
        entry_id = user_id(target_name, [eid for eid, _ in entries])

    files = entry_files(bundle, target_name, source)
    phases = moddev.Phases(out, 'xyf add', detail)
    ok = True
    try:
        if restore_before:
            ok = phases.run('restore', lambda: _set_default(dev, restore_before, detail))
        if ok:

            def pushed():
                target = '%s/%s' % (package_store.LIBRARY, entry_id)
                refs = [(dev_entry.sha256(data), rel) for rel, data in bundle.content.items()]
                try:
                    with package_store.Session(dev) as session:
                        old = session.read(target + '/files.sha256', optional=True)
                        before = {rel: sha for sha, rel in read_files_sha256(old)} if old else {}
                        session.retain(refs, bundle.content)
                        session.publish(target, files)
                        removed = session.collect({sha for rel, sha in before.items() if rel.startswith('content/')})
                except package_store.StoreError as error:
                    return False, 'failed: %s' % error
                detail('%s: %d content files; blobs collected %d' % (entry_id, len(bundle.content), removed))
                return True, '%s (%s): os.ldr %d KB, %d content files' % (
                    entry_id,
                    target_name,
                    len(bundle.os_ldr) // 1024,
                    len(bundle.content),
                )

            ok = phases.run('push', pushed)
        if ok and activate_after:
            ok = phases.run('content', lambda: _set_default(dev, entry_id, detail))
    finally:
        phases.total()
    return 0 if ok else 1
