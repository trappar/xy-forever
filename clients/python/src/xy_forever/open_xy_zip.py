"""Open-XY builder ZIPs (open-xy.com's download: os.ldr, content/..., build.json, layout.json, with the loader
open-xy/modules/<id>.xymod and open-xy/settings.json, and open-xy/core.xymod when the core is a file of its own).

Checked on the computer before anything goes to the OP-XY; the same rules and entry files as the TypeScript client
(clients/ts/src/open-xy-zip.ts and firmware.ts, byte for byte: firmware-parity.spec.ts). Used by `xyf add` and
`xyf dev [--persist] open-xy.zip`.
"""

import io
import json
import re
import zipfile
import zlib
from dataclasses import dataclass, field
from pathlib import Path

from . import depth, dev_entry, device_jobs, native_json, open_xy_core, open_xy_mods, package_records, package_store
from . import usb_proto as P
from .common import Refused, sha256_hex
from .transport import unless_busy
from .xyf_entry import firmware_fields, read_files_sha256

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
MODULE = re.compile(r'open-xy/modules/([^/]+)\.xymod')
MOD_SETTINGS = 'open-xy/settings.json'
CORE = 'open-xy/core.xymod'


@dataclass(frozen=True)
class OpenXyBundle:
    """A checked Open-XY builder ZIP ready to install as a library entry with its own content/."""

    version: str
    os_ldr: bytes
    content: dict[str, bytes]
    machines: tuple[str, ...]
    extensions: tuple[str, ...]
    loader: bool = False  # it loads mods from files: its ZIP has files for open-xy/
    mods: dict[str, bytes] = field(default_factory=dict)  # by mod ID; empty without the loader
    numbers: dict[str, tuple] = field(default_factory=dict)  # the numbers layout.json has for them
    core: open_xy_core.Core | None = None  # None: the core is in os.ldr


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
        raise Refused('it is not a ZIP file.')
    try:
        zf = zipfile.ZipFile(io.BytesIO(data), 'r')
    except zipfile.BadZipFile as error:
        raise Refused('it is not a usable ZIP file (%s).' % error) from None
    with zf:
        infos = zf.infolist()
        if len(infos) > MAX_MEMBERS:
            raise Refused('the ZIP file has more than %d entries.' % MAX_MEMBERS)
        out = {}
        total_unpacked = 0
        for info in infos:
            name = info.filename
            if name.endswith('/'):
                if info.file_size != 0 or info.compress_size != 0:
                    raise Refused('the ZIP file is damaged (%s is a non-empty folder entry).' % name)
                continue
            if name in out:
                raise Refused('the ZIP file lists %s more than once.' % name)
            if info.flag_bits & 1:
                raise Refused('the ZIP file is encrypted (%s).' % name)
            if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
                raise Refused('the ZIP file uses an unsupported compression method for %s.' % name)
            max_for_member = (
                dev_entry.MAX_IMAGE
                if name == 'os.ldr'
                else MAX_META_BYTES
                if name in ('build.json', 'layout.json')
                else MAX_CONTENT_FILE
            )
            if info.file_size > max_for_member:
                raise Refused('%s is too large (%s bytes).' % (name, f'{info.file_size:,}'))
            total_unpacked += info.file_size
            if total_unpacked > MAX_TOTAL_BYTES:
                raise Refused('the ZIP file is larger than an Open-XY build can be.')
            try:
                with zf.open(info, 'r') as member:
                    body = member.read(max_for_member + 1)
            except (zipfile.BadZipFile, RuntimeError, zlib.error, EOFError) as error:
                raise Refused('the ZIP file is damaged (%s: %s).' % (name, error)) from None
            if len(body) != info.file_size:
                raise Refused('the ZIP file is damaged (unpacked size mismatch for %s).' % name)
            if (zlib.crc32(body) & 0xFFFFFFFF) != info.CRC:
                raise Refused('the ZIP file is damaged (CRC mismatch for %s).' % name)
            out[name] = body
    return out


def _parse_json_object(raw, label):
    try:
        value = json.loads(raw.decode('utf-8'))
    except (UnicodeDecodeError, ValueError) as error:
        raise Refused('%s is not valid JSON (%s).' % (label, error)) from None
    if not isinstance(value, dict):
        raise Refused('%s must be a JSON object.' % label)
    return value


def _check_content_path(rel):
    listed = 'content/' + rel
    if not rel or len(listed) > MAX_LIST_PATH:
        raise Refused('content path is empty or too long: %s.' % listed)
    if not PRINTABLE.fullmatch(rel) or any(ch in rel for ch in '\\:"'):
        raise Refused('content path has unsupported characters: %s.' % listed)
    if 'bootloader' in rel.lower():
        raise Refused('content path is not allowed: %s.' % listed)
    parts = rel.split('/')
    if any(not part or part in ('.', '..') or part[-1] in '. ' for part in parts):
        raise Refused('content path is not usable: %s.' % listed)
    first = parts[0].lower()
    if first in ('dlc', 'user'):
        raise Refused('content path may not touch %s/: %s.' % (first, listed))
    if depth.refusal('/yaffs2/xy-forever/firmware/x/' + listed):
        raise Refused('content path is too deep for the OP-XY (%s: at most 2 subfolders inside content/).' % listed)


def _string_list(value, label):
    if value is None:
        return ()
    if not isinstance(value, list) or not all(isinstance(item, str) for item in value):
        raise Refused('%s must be a list of names.' % label)
    return tuple(value)


def _core(build, data):
    """The build's core (data: its file, or None), for the firmware number build.json gives its os.ldr; None when it has
    neither: the core is in the os.ldr."""
    number = build.get('firmware')
    if data is None:
        if number is not None:
            raise Refused('the Open-XY build ZIP is missing %s.' % CORE)
        return None
    if open_xy_core.firmware_number(number) is None:
        raise Refused('build.json has no firmware number for %s.' % CORE)
    try:
        core = open_xy_core.read(data)
    except Refused as error:
        raise Refused("%s can't be used: %s." % (CORE, error)) from None
    if core.firmware != number:
        raise Refused(
            "%s can't be used: it is for firmware %d, and this build is firmware %d." % (CORE, core.firmware, number)
        )
    return core


def parse_zip_bytes(data):
    """Parse and check an Open-XY builder ZIP from raw bytes, or raise Refused."""
    members = _read_zip_members(data)
    build_raw = members.get('build.json')
    if build_raw is None:
        raise Refused('it is not an Open-XY build ZIP (missing build.json).')
    build = _parse_json_object(build_raw, 'build.json')
    if build.get('format') != BUILD_FORMAT:
        raise Refused('unsupported Open-XY build format (%s).' % build.get('format', 'missing'))
    if build.get('source_sha256') != dev_entry.STOCK_SHA256:
        raise Refused('this Open-XY build was not built from stock OP-XY OS 1.2.1.')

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
            raise Refused('build.json has an invalid version.')
        version = raw_version.strip()

    files_obj = build.get('files')
    if not isinstance(files_obj, dict):
        raise Refused('build.json files must be a JSON object.')
    expected = {}
    for path, digest in files_obj.items():
        if not isinstance(digest, str) or not HEX64.fullmatch(digest):
            raise Refused('build.json has an invalid hash for %s.' % path)
        if (
            path not in ('os.ldr', MOD_SETTINGS, CORE)
            and not path.startswith('content/')
            and not MODULE.fullmatch(path)
        ):
            raise Refused('build.json lists an unsupported file: %s.' % path)
        expected[path] = digest
    if 'os.ldr' not in expected:
        raise Refused('the Open-XY build ZIP is missing os.ldr.')
    if CATALOG not in expected:
        raise Refused('the Open-XY build ZIP is missing content/op1_factory.json.')

    allowed = set(expected) | {'build.json', 'layout.json'}
    extras = sorted(name for name in members if name not in allowed)
    if extras:
        raise Refused('the ZIP contains unexpected files: %s.' % ', '.join(extras[:5]))
    missing = sorted(name for name in expected if name not in members)
    if missing:
        raise Refused('the Open-XY build ZIP is missing %s.' % ', '.join(missing[:5]))

    for path, want in expected.items():
        if sha256_hex(members[path]) != want:
            raise Refused('%s does not match its SHA-256 in build.json.' % path)

    os_ldr = members['os.ldr']
    dev_entry.check_image(os_ldr)

    mods, numbers = {}, {}
    for path in sorted(expected):
        module = MODULE.fullmatch(path)
        if module:
            why = open_xy_mods.package_refusal(members[path], module[1])
            mods[module[1]] = members[path]
        else:
            why = open_xy_mods.settings_refusal(members[path]) if path == MOD_SETTINGS else None
        if why:
            raise Refused("%s can't be used: %s." % (path, why))
    core = _core(build, members.get(CORE))

    machines, extensions = (), ()
    layout_raw = members.get('layout.json')
    if layout_raw is not None:
        layout = _parse_json_object(layout_raw, 'layout.json')
        if layout.get('format') != LAYOUT_FORMAT:
            raise Refused('unsupported Open-XY layout format (%s).' % layout.get('format', 'missing'))
        if 'profile' in layout and layout['profile'] is not None and layout['profile'] != PROFILE:
            raise Refused('this Open-XY build targets %s, not %s.' % (layout['profile'], PROFILE))
        machines = _string_list(layout.get('selected'), 'layout.json selected')
        extensions = _string_list(layout.get('extensions'), 'layout.json extensions')
        numbers = open_xy_mods.layout_numbers(layout.get('machines'), mods)

    content_paths = sorted(p[len('content/') :] for p in expected if p.startswith('content/'))
    if len(content_paths) + 2 > MAX_MEMBERS:
        raise Refused('the Open-XY build has too many content files.')
    content = {}
    for rel in content_paths:
        _check_content_path(rel)
        content[rel] = members['content/' + rel]

    return OpenXyBundle(
        version=version,
        os_ldr=os_ldr,
        content=content,
        machines=machines,
        extensions=extensions,
        loader=any(path.startswith('open-xy/') for path in expected),
        mods=mods,
        numbers=numbers,
        core=core,
    )


def parse_zip(path):
    """Read and check an Open-XY builder ZIP file on disk."""
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        raise Refused('cannot read %s (%s)' % (path, error)) from None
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
    fields = dict(
        firmware_fields(name, None, dev_entry.KIND_OPEN_XY, bundle.os_ldr),
        content=OPEN_XY_CONTENT,
        source=source or None,
        machines=len(bundle.machines) if bundle.machines else None,
        loader='yes' if bundle.loader else 'no',
        core=bundle.core.firmware if bundle.core else None,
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
        raise Refused('the build cannot be a library entry: %s' % error) from None
    return files


def _replaceable(entry_id, kind):
    return kind in (dev_entry.KIND_CUSTOM, dev_entry.KIND_OPEN_XY) and entry_id != dev_entry.ENTRY


def _read_all(dev, path, limit):
    """The whole file, once the device is not busy: right after a content switch it still ends a save."""
    return unless_busy(dev, lambda: dev.read_all(path, limit=limit))


def library_entries(dev):
    """[(id, fields)] for every folder under firmware/."""
    code, entries = unless_busy(dev, lambda: dev.list_dir(package_store.LIBRARY))
    if code == P.ids.S_NOT_FOUND:
        return []
    if code:
        raise Refused('the library could not be read (%s)' % device_jobs.plain(code))
    found = []
    for kind, _, raw in sorted(entries, key=lambda item: item[2]):
        if kind != 1:
            continue
        entry_id = raw.decode('utf-8', 'replace')
        code, data = _read_all(dev, '%s/%s/%s' % (package_store.LIBRARY, entry_id, package_records.NATIVE), limit=4096)
        fields = {}
        if not code:
            try:
                fields = package_records.parse(data)
            except ValueError:
                fields = {}
        # 0.4.0 wrote 'custom' (today's unverified) for these two; it can go after the next release.
        if entry_id in ('previous', 'upgrade') and fields.get('kind') == 'custom':
            fields['kind'] = 'unverified'
        found.append((entry_id, fields))
    return found


def _check_official_content(dev, content):
    code, data = _read_all(dev, '%s/%s/content.sha256' % (package_store.LIBRARY, STOCK_ID), limit=1 << 20)
    if code == P.ids.S_NOT_FOUND:
        return
    if code:
        raise Refused('could not read official content list (%s)' % device_jobs.plain(code))
    official = {path for _, path in read_files_sha256(data)}
    for rel in content:
        if rel != 'op1_factory.json' and rel in official:
            raise Refused('content/%s would replace an official OS file' % rel)


def _active_switch_plan(dev, entry_id, entries):
    """(restore_before_id_or_None, activate_after_bool) when replacing entry_id."""
    code, record = _read_all(dev, dev_entry.CONTENT_STATE, limit=1 << 20)
    head = None
    if code == 0:
        head = native_json.content_state_head(record)
        if not head or head.get('state') == 'switching':
            raise Refused('content needs repair on your OP-XY: repair it before replacing a firmware')
    elif code == P.ids.S_NOT_FOUND:
        old_code, _ = dev.read_file(dev_entry.CONTENT_STATE + '.old', 0, 16)
        if old_code == 0:
            raise Refused('content needs repair on your OP-XY: repair it before replacing a firmware')
    else:
        raise Refused('could not read content state (%s)' % device_jobs.plain(code))

    installed_here = bool(head and head.get('state') == 'installed' and head.get('entry') == entry_id)
    restore_before = None
    if installed_here:
        official = next((eid for eid, _ in entries if eid == STOCK_ID), None) or next(
            (eid for eid, f in entries if f.get('kind') == 'official'), None
        )
        if official is None:
            raise Refused('switch to another firmware before replacing this one')
        restore_before = official

    # Only then: a firmware not in place gets its content when it next starts, as a pick saves it (the web app's
    # rule, clients/ts/src/firmware.ts activeSwitchPlan)
    activate_after = installed_here
    return restore_before, activate_after


def _prepare(dev, entry_id, detail=lambda line: None):
    """entry_id picked and prepared (config.startup with prepare), following its content switch job when started."""
    code = dev.set_startup(entry_id, prepare=True)
    if code == P.ids.S_STARTED:
        final = device_jobs.wait(dev, 0, out=detail)
        if final is None or final['phase'] != device_jobs.DONE:
            reason = final.get('detail') if final else 'content switch failed'
            return False, 'content switch failed: %s' % (reason or 'no reason given')
        device_jobs.served(dev)
        return True, '%s content in place' % entry_id
    if code:
        return False, device_jobs.plain(code)
    return True, '%s selected' % entry_id


def add_bundle(dev, bundle, *, name=None, replace=None, out=print, detail=lambda line: None):
    """Add or replace an Open-XY bundle in the OP-XY's library. Returns exit code (0 ok, 1 failed, 2 refused)."""
    entries = library_entries(dev)
    _check_official_content(dev, bundle.content)

    source = ''
    restore_before, activate_after = None, False
    if replace:
        found = next(((eid, f) for eid, f in entries if eid == replace), None)
        if found is None or not _replaceable(found[0], found[1].get('kind', '')):
            raise Refused('only a firmware added before can be replaced (%s)' % replace)
        entry_id = found[0]
        target_name = found[1].get('name') or entry_id
        source = found[1].get('source', '')
        restore_before, activate_after = _active_switch_plan(dev, entry_id, entries)
    else:
        target_name = default_name(bundle) if name is None else name
        why = name_refusal(target_name)
        if why:
            raise Refused(why)
        for _, fields in entries:
            taken = fields.get('name', '')
            if taken and taken.lower() == target_name.lower():
                raise Refused('your OP-XY has a firmware named %s already: use --replace or another --name' % taken)
        if len(entries) >= dev_entry.LIBRARY_MAX:
            raise Refused(
                'your OP-XY has %d firmwares, as many as it holds: delete one on its Firmware page, or use --replace'
                % dev_entry.LIBRARY_MAX
            )
        entry_id = user_id(target_name, [eid for eid, _ in entries])

    files = entry_files(bundle, target_name, source)
    if bundle.mods:
        open_xy_mods.check(dev, bundle.mods)
    phases = device_jobs.Phases(out, 'xyf add', detail)
    ok = True
    try:
        if bundle.mods:
            ok = phases.run('mods', lambda: open_xy_mods.send(dev, bundle.mods))
        if ok and restore_before:
            ok = phases.run('restore', lambda: _prepare(dev, restore_before, detail))
        if ok:

            def pushed():
                target = '%s/%s' % (package_store.LIBRARY, entry_id)
                try:
                    with package_store.Session(dev) as session:
                        _, removed = session.replace(target, files)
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
        # Right after the firmware it belongs to: until then the old pair is whole. Cut in between, a core of the same
        # firmware number still starts the new firmware, and for another number the menu says so before it boots.
        if ok and bundle.core:
            ok = phases.run('core', lambda: open_xy_core.send(dev, bundle.core))
        if ok and activate_after:
            ok = phases.run('content', lambda: _prepare(dev, entry_id, detail))
        if ok and bundle.mods:
            ok = phases.run('settings', lambda: open_xy_mods.enable(dev, bundle.mods, bundle.numbers))
    finally:
        phases.total()
    return 0 if ok else 1
