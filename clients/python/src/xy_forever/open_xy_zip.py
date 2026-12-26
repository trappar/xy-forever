"""Open-XY builder ZIPs (open-xy.com's download: os.ldr, content/..., build.json, layout.json, and with the
loader open-xy/modules/<id>.xymod and open-xy/settings.json).

Checked on the computer before anything goes to the OP-XY; the same rules and entry files as the TypeScript client
(clients/ts/src/open-xy-zip.ts and firmware.ts, byte for byte: firmware-parity.spec.ts). Used by `xyf add` and
`xyf dev [--persist] open-xy.zip`.
"""

import hashlib
import io
import json
import re
import struct
import zipfile
import zlib
from dataclasses import dataclass, field
from pathlib import Path

from . import depth, dev_entry, device_jobs, native_json, open_xy_mods, package_records, package_store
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
VERSION_NAME = re.compile(r'Open-XY ([0-9]+(\.[0-9]+)+([-+][0-9A-Za-z.+-]+)?( beta)?|beta)')
INTERFACE = re.compile(r'[0-9]{1,3}\.[0-9]{1,3}')
PRINTABLE = re.compile(r'[\x20-\x7e]+\Z')
RESERVED_NAMES = ('development a', 'development b', 'development c')
STOCK_ID = 'opxy-121'
CATALOG = 'content/op1_factory.json'
MODULE = re.compile(r'open-xy/modules/([^/]+)\.xymod')
MOD_SETTINGS = 'open-xy/settings.json'


@dataclass(frozen=True)
class OpenXyBundle:
    """A checked Open-XY builder ZIP ready to install as a library entry with its own content/."""

    version: str  # with ' beta' after it when build.json's channel is beta
    os_ldr: bytes
    content: dict[str, bytes]
    machines: tuple[str, ...]
    extensions: tuple[str, ...]
    loader: bool = False  # it loads mods from files: its ZIP has files for open-xy/
    mods: dict[str, bytes] = field(default_factory=dict)  # by mod ID; empty without the loader
    numbers: dict[str, tuple] = field(default_factory=dict)  # the numbers layout.json has for them
    interface: str = ''  # the interface it offers mods (build.json's interface), '1.1'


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
    if build.get('channel') == 'beta' and 'beta' not in version.lower() and len(version) <= 26:
        version = ('%s beta' % version).strip()
    offers = build.get('interface')

    files_obj = build.get('files')
    if not isinstance(files_obj, dict):
        raise Refused('build.json files must be a JSON object.')
    expected = {}
    for path, digest in files_obj.items():
        if not isinstance(digest, str) or not HEX64.fullmatch(digest):
            raise Refused('build.json has an invalid hash for %s.' % path)
        if path not in ('os.ldr', MOD_SETTINGS) and not path.startswith('content/') and not MODULE.fullmatch(path):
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
        interface=offers if isinstance(offers, str) and INTERFACE.fullmatch(offers) else '',
    )


def parse_zip(path):
    """Read and check an Open-XY builder ZIP file on disk."""
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        raise Refused('cannot read %s (%s)' % (path, error)) from None
    return parse_zip_bytes(data)


def default_name(taken=()):
    """Suggested name for a new Open-XY entry: "Open-XY", or "Open-XY 2" and so on when names taken have it. Never with
    the version, which the menu and the website show after the name (matches defaultOpenXyName)."""
    used = {name.lower() for name in taken}
    name, n = 'Open-XY', 1
    while name.lower() in used:
        n += 1
        name = 'Open-XY %d' % n
    return name


def updated_name(name, taken):
    """The name an entry has once a build is put in its place, taken being the other entries' names: its own, but one that
    is only Open-XY and a version (what a new entry was called before) becomes the default name (matches
    updatedOpenXyName)."""
    return default_name(taken) if VERSION_NAME.fullmatch(name) else name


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
        firmware_fields(name, bundle.version, dev_entry.KIND_OPEN_XY, bundle.os_ldr),
        content=OPEN_XY_CONTENT,
        source=source or None,
        machines=len(bundle.machines) if bundle.machines else None,
        loader='yes' if bundle.loader else 'no',
    )
    files = {
        package_records.NATIVE: package_records.document(
            fields, [('interface', bundle.interface)] if bundle.interface else ()
        ),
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


def _saved(dev):
    """(the startup firmware's id, '' when none is saved; the saved packs text, which has the delete marks)."""
    code, body = unless_busy(dev, lambda: dev.call(P.ids.CONFIG_GET, struct.pack('<I', 2)))
    if code:
        raise Refused('the startup firmware could not be read (%s)' % device_jobs.plain(code))
    base, _, _, packs = body[20:].split(b'\0')[:4]
    return base.decode('ascii'), packs.decode('ascii')


def _stored(dev, seconds=30, every=0.2):
    """Waits until the OP-XY has written its choices (the startup firmware, the delete marks): it takes one at once, but
    writes it at a quiet moment, about a second later, and not during an upload. Until then a power cut loses it.
    (ok, line)."""
    for _ in range(round(seconds / every)):
        code, body = dev.call(P.ids.CONFIG_GET, struct.pack('<I', 2))
        if code not in (0, P.ids.S_BUSY):
            return False, 'the startup firmware could not be read (%s)' % device_jobs.plain(code)
        saving = 1 if code else struct.unpack_from('<I', body, 16)[0]
        if saving != 1:
            break
        device_jobs.transport.pause(dev.t, every)
    return (
        saving == 0,
        "the OP-XY couldn't save its startup firmware, so nothing was replaced: restart it, then try again",
    )


def _keep(dev, entry_id, base, packs):
    """Takes entry_id's delete mark away: the next start would delete the new build. (ok, line)."""
    kept = []
    for line in packs.splitlines():
        key, _, names = line.partition('=')
        if key == 'deleted':
            line = 'deleted=' + ','.join(name for name in names.split(',') if name != entry_id)
        kept.append(line + '\n')
    text = ''.join(kept)
    if text == packs:
        return True, ''
    request = struct.pack('<II', 2, 0) + b'\0'.join([base.encode('ascii'), b'', text.encode('ascii'), b''])
    request += hashlib.sha256(request).digest()
    code, _ = unless_busy(dev, lambda: dev.call(P.ids.CONFIG_SET, request))
    return not code, '%s is marked for deletion and could not be kept (%s)' % (entry_id, device_jobs.plain(code))


def find_open_xy(dev, entries):
    """The (id, fields) of entries that loads mods from files, which a new build with the loader updates in place, or None:
    the startup firmware when there are several, else the first. One whose record doesn't say (set up with XY Forever)
    counts when none says so and a loader has left its status. Not a slot of `xyf dev`. The same rule as findOpenXy
    (clients/ts/src/firmware.ts)."""
    open_xy = [
        (eid, f)
        for eid, f in entries
        if f.get('kind') == dev_entry.KIND_OPEN_XY
        and _replaceable(eid, f['kind'])
        and not (f.get('source') or f.get('generation'))
        and f.get('loader') != 'no'
    ]
    found = [entry for entry in open_xy if entry[1].get('loader') == 'yes']
    if not found and open_xy:
        code, logs = unless_busy(dev, lambda: dev.list_dir(open_xy_mods.ROOT + '/logs'))
        if not code and {b'status-audio.json', b'status-gui.json'} & {raw for _, _, raw in logs}:
            found = open_xy
    if len(found) < 2:
        return found[0] if found else None
    base, _ = _saved(dev)
    return next((entry for entry in found if entry[0] == base), found[0])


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
    """(the official firmware whose content goes on first, or None; whether entry_id's is in place) when replacing
    entry_id. A switch that was cut (an earlier replace of it, perhaps) is repaired the same way."""
    code, record = _read_all(dev, dev_entry.CONTENT_STATE, limit=1 << 20)
    head, cut = None, False
    if code == 0:
        head = native_json.content_state_head(record)
        if not head:
            raise Refused('content needs repair on your OP-XY: repair it before replacing a firmware')
        cut = head.get('state') == 'switching'
    elif code == P.ids.S_NOT_FOUND:
        old_code, _ = dev.read_file(dev_entry.CONTENT_STATE + '.old', 0, 16)
        cut = old_code == 0
    else:
        raise Refused('could not read content state (%s)' % device_jobs.plain(code))

    installed_here = bool(head and head.get('state') == 'installed' and head.get('entry') == entry_id)
    restore_before = None
    if installed_here or cut:
        official = next((eid for eid, _ in entries if eid == STOCK_ID), None) or next(
            (eid for eid, f in entries if f.get('kind') == 'official'), None
        )
        if official is None:
            raise Refused('switch to another firmware before replacing this one')
        restore_before = official
    return restore_before, installed_here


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
    """Add or replace an Open-XY bundle in the OP-XY's library. A build with the loader always updates the one there
    (find_open_xy), newer or older. Returns exit code (0 ok, 1 failed, 2 refused)."""
    entries = library_entries(dev)
    _check_official_content(dev, bundle.content)

    source, startup, restore_before, found = '', '', None, None
    if replace:
        found = next(((eid, f) for eid, f in entries if eid == replace), None)
        if found is None or not _replaceable(found[0], found[1].get('kind', '')):
            raise Refused('only a firmware added before can be replaced (%s)' % replace)
    if bundle.loader:
        own = find_open_xy(dev, entries)
        if found and own and found[0] != own[0] and found[1].get('loader') != 'yes' and not found[1].get('source'):
            raise Refused('your OP-XY has an Open-XY that loads mods already: --replace %s' % own[0])
        found = found or own
    if found:
        entry_id = found[0]
        old_name = found[1].get('name') or entry_id
        target_name = updated_name(old_name, [f.get('name', '') for eid, f in entries if eid != entry_id])
        source = found[1].get('source', '')
        restore_before, installed = _active_switch_plan(dev, entry_id, entries)
        base, packs = _saved(dev)
        startup = base or (entry_id if installed else '')  # none saved: what is in place is what starts
    else:
        target_name = default_name([f.get('name', '') for _, f in entries]) if name is None else name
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
    if bundle.loader:
        turn_on, first, last = open_xy_mods.plan(dev, bundle.mods)
        open_xy_mods.check(dev, turn_on)
    if found and not replace:
        was = found[1].get('version')
        named = 'keeping its name' if target_name == old_name else 'now named %s' % target_name
        out('xyf add: updates %s%s in place, %s' % (old_name, ' (%s)' % was if was else '', named))
    phases = device_jobs.Phases(out, 'xyf add', detail)
    ok = True
    try:
        if bundle.mods:
            ok = phases.run('mods', lambda: open_xy_mods.send(dev, first))
        if ok and found:
            ok, line = _keep(dev, entry_id, base, packs)
            if not ok:
                out('xyf add: ' + line)
        if ok and restore_before:

            def restored():
                ok, line = _prepare(dev, restore_before, detail)
                # It is the startup firmware now. The choice goes back at once, so that a cut from here on doesn't lose
                # it; one that can't be chosen any more (marked for deletion, or gone) doesn't
                if ok and startup and startup != restore_before:
                    code = dev.set_startup(startup)
                    if code not in (0, P.ids.S_STATE, P.ids.S_NOT_FOUND):
                        return False, 'the startup firmware could not be saved (%s)' % device_jobs.plain(code)
                return ok, line

            ok = phases.run('restore', restored)
        if ok and found:
            ok, line = _stored(dev)
            if not ok:
                out('xyf add: ' + line)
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
        # Otherwise it gets its content when it next starts, as a pick saves it
        if ok and restore_before and startup == entry_id:
            ok = phases.run('content', lambda: _prepare(dev, entry_id, detail))
        if ok and bundle.loader:

            def turned_on():
                ok, line = open_xy_mods.take_over(dev, turn_on, last, bundle.numbers)
                off = len(bundle.mods) - len(turn_on)
                return ok, line + ('; left off: %d' % off if ok and off else '')

            ok = phases.run('settings', turned_on)
    finally:
        phases.total()
    return 0 if ok else 1
