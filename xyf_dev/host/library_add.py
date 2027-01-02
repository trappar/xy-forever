"""`uv run xyf-host library-add`: an official os.ldr as library entry ID (docs/storage/layout.md).

Writes firmware/ID/os.ldr and manifest.json and, from the user's own extracted official content (--content), the
entry's content set: firmware.version, then content.sha256 (docs/storage/packages.md: the two come together or
not at all; the list goes last, so it is never there without its version). A content switch to an Open-XY entry
with content of its own needs its base's content.sha256. The list is computed here, at run time, from the files the
user gives; the repository never holds official content, and of its hashes only the 1.2.1 set's digests, which the
device checks its own content against when it writes a base's content set. Without --content the entry is
still added (it boots and can be the default; the menu's start writes the set when it is the default) and the tool
says what is missing and how to add it.
"""

import re
import zlib
from pathlib import Path

from xy_forever import package_records, package_store, recovery
from xy_forever.ldr import parse_ldr
from xy_forever.xyf_entry import ID, ID_RULE, ListError, firmware_document, read_files_sha256
from xyf_dev.content_manifest import LIST, VERSION, ContentError, list_text, read_version, scan

INFO_TEXT_RE = re.compile(r'^[ -<>-~]{1,47}$')  # printable ASCII except '='
LIBRARY = package_store.LIBRARY + '/'
WORKSPACES = '/fat32/xy-forever/workspaces/'
WORKSPACE_STATE = package_store.ROOT + '/workspace-state.json'
HOW = (
    "Give --content DIR: the official package's extracted content folder (firmware/blackfin/content, its "
    'firmware.version two folders up, or --version-file FILE), or a folder holding content.sha256 + '
    'firmware.version (`uv run xyf-package content-manifest CONTENT --out DIR` writes one).'
)


def configure(sub):
    stock = sub.add_parser('recovery', help='verify stock recovery and preserve the verified files on the OP-XY')
    stock.add_argument('file', type=Path, nargs='?', help='original 1.2.1 .tfw or stock .ldr backup')
    stock.add_argument('--yes-write', action='store_true')
    queue = sub.add_parser('library-import', help='queue a firmware .tfw for the next start')
    queue.add_argument('archive', type=Path)
    queue.add_argument('--yes-write', action='store_true')
    queue.add_argument(
        '--ble-rehearsal',
        action='store_true',
        help='Bluetooth rehearsal only: stage the candidate from an installed version at the menu',
    )
    add_arguments(sub.add_parser('library-add', help='atomically add a checked firmware package'))
    remove = sub.add_parser('library-remove', help='atomically remove a firmware package and collect unused blobs')
    remove.add_argument('id')
    remove.add_argument('--yes-write', action='store_true')
    gc = sub.add_parser('library-gc', help='collect content blobs no kept firmware entry names')
    gc.add_argument('--yes-write', action='store_true')


def rehearse_import(dev, entry, data):
    """One installed release at the menu. No full-upload fallback, startup choice or boot plan."""
    from xy_forever import firmware_tfw, host_write, tfw_parts
    from xy_forever.common import Refused
    from xy_forever.transport import TcpPort
    from xyf_dev.host import host_inventory

    if dev.hello_info.keys.get('mode') not in ('ble-rehearsal', 'ble-sender') and not isinstance(dev.t, TcpPort):
        raise Refused('expected the Bluetooth rehearsal build')
    if entry.id not in ('opxy-125', 'opxy-126'):
        raise Refused('expected OP-XY 1.2.5 or 1.2.6')
    missing, parts = tfw_parts.planned(dev, data)
    if not missing or not parts:
        raise Refused('expected a partial upload for an installed firmware')
    # Leave room for the candidate and import metadata without asking for cleanup.
    if host_inventory.free_bytes(dev) < len(parts) + (8 << 20):
        raise Refused('Bluetooth rehearsal needs the upload size plus 8 MiB free')
    with package_store.Session(dev, sweep=False) as store:
        if store.entries(firmware_tfw.INBOX):
            raise Refused('expected an empty inbox')
        if any(name.lower().startswith(b'bluetooth') for _, _, name in store.entries(package_store.ROOT)):
            raise Refused('a Bluetooth file already exists')
        if any(name.lower().startswith((b'put-', b'pkg-r-')) for _, _, name in store.entries(package_store.TMP)):
            raise Refused('unfinished upload in tmp')
        code = host_write.put(dev, parts, entry.path)
        package_store.check(code, 'upload ' + entry.path)
    ready, why, _ = firmware_tfw._unpack(dev, entry.id)
    if not ready:
        raise Refused(why or 'the menu did not start the import')
    code, entries = package_store.unless_busy(dev, lambda: dev.list_dir(package_store.ROOT))
    package_store.check(code, 'check the Bluetooth candidate')
    if (0, 244816, b'bluetooth-102.bin') not in entries:
        raise Refused('Bluetooth image missing after import')
    code, entries = package_store.unless_busy(dev, lambda: dev.list_dir(firmware_tfw.INBOX))
    package_store.check(code, 'check the inbox')
    if entries:
        raise Refused('inbox not empty after import')
    print(f'{entry.name}: Bluetooth candidate staged. Verify it on the Bluetooth rehearsal page.')


def add_arguments(parser):
    parser.add_argument('id')
    parser.add_argument('os_ldr', type=Path)
    parser.add_argument('--name', required=True)
    parser.add_argument('--version', required=True)
    parser.add_argument(
        '--content',
        type=Path,
        help='the official content of this release (see the plan): the entry '
        'gets content.sha256 + firmware.version, which content switches need of their base',
    )
    parser.add_argument('--version-file', type=Path, help='firmware.version for --content (default: two folders up)')
    parser.add_argument('--yes-write', action='store_true')


def content_set(source, version_file=None):
    """--content -> (content.sha256 bytes, firmware.version bytes, version text, files). source is an extracted
    official content folder or a folder holding content.sha256 + firmware.version; ContentError says why not."""
    source = Path(source)
    if (source / LIST).is_file():
        data = (source / LIST).read_bytes()
        try:
            count = len(read_files_sha256(data))
        except ListError as error:
            raise ContentError('%s: %s' % (source / LIST, error))
        raw, version = read_version(source, version_file or source / VERSION)
    else:
        if not source.is_dir():
            raise ContentError('not a folder')
        raw, version = read_version(source, version_file)
        entries = scan(source)
        data, count = list_text(entries), len(entries)
    if not count:
        raise ContentError('empty content list: %s' % source)
    return data, raw, version, count


def missing_note(entry_id):
    return (
        'note: firmware/%s gets no content.sha256 + firmware.version, so an Open-XY entry with its own content '
        'cannot switch content against it yet; booting it and making it the default work.\n      %s' % (entry_id, HOW)
    )


def plan(args, capacity, out=print):
    """Checks and prints the plan -> (exit code, [(remote path, bytes)] to write, or None: stop here)."""
    if args.command != 'library-add':
        if args.command == 'library-remove' and not ID.fullmatch(args.id):
            out('refused: ' + ID_RULE)
            return 2, None
        out(
            'Plan: %s; unused content blobs are collected after the package commit.'
            % ('remove firmware/' + args.id if args.command == 'library-remove' else 'collect unreferenced blobs')
        )
        if not args.yes_write:
            out('DRY RUN: nothing sent. Re-run with --yes-write to write.')
            return 0, None
        return 0, []
    if not ID.match(args.id) or not package_store.package_name(args.id):
        out('refused: ' + ID_RULE)
        return 2, None
    if not INFO_TEXT_RE.match(args.name) or not INFO_TEXT_RE.match(args.version) or len(args.version) > 31:
        out('refused: name (<= 47) and version (<= 31) must be printable ASCII without = or newlines')
        return 2, None
    data = args.os_ldr.read_bytes()
    try:
        records = parse_ldr(data)
    except Exception as error:
        out('refused: not an LDR stream: %s' % error)
        return 2, None
    if records[-1].target != 0x11A00000 or not data or len(data) > capacity:
        out('refused: entry must be 0x11a00000 and size 1..%d' % capacity)
        return 2, None
    base = LIBRARY + args.id + '/'
    info = firmware_document(args.name, args.version, 'official', data)
    files = [(base + 'os.ldr', data), (base + package_records.NATIVE, info)]
    out(
        'Plan: %sos.ldr (%d bytes, CRC-32 %08x), then manifest.json:' % (base, len(data), zlib.crc32(data) & 0xFFFFFFFF)
    )
    out('      ' + info.decode().strip().replace('\n', '\n      '))
    if args.content is not None:
        try:
            listed, raw, version, count = content_set(args.content, args.version_file)
        except (ContentError, OSError) as error:
            out('refused: --content %s: %s\n         %s' % (args.content, error, HOW))
            return 2, None
        if version.split('+')[0] != args.version.split('+')[0]:
            out(
                'refused: --content is firmware %s, the entry is --version %s (give the content of the same '
                'release)' % (version, args.version)
            )
            return 2, None
        files += [(base + VERSION, raw), (base + LIST, listed)]
        out('      then %s (%s) and %s (%d files, from %s)' % (VERSION, version, LIST, count, args.content))
    out(
        '      Stage and verify the complete package in tmp/, retain its content by SHA-256, then rename it into place.'
    )
    if args.content is None:
        out(missing_note(args.id))
    if not args.yes_write:
        out('DRY RUN: nothing sent. Re-run with --yes-write to write.')
        return 0, None
    return 0, files


def _workspace_active(session, entry_id):
    """True when entry_id is currently active (or mid-park/restore) in workspace-state.json."""
    from xy_forever import native_json

    for suffix in ('', '.old'):
        raw = session.read(WORKSPACE_STATE + suffix, optional=True)
        if raw is None:
            continue
        try:
            rec = native_json.parse(raw, native_json.WORKSPACE_STATE_SCHEMA)
        except native_json.RecordError:
            return False
        state = rec.get('state')
        if state == 'active':
            return rec.get('entry') == entry_id
        if state == 'parking':
            return rec.get('from') == entry_id
        if state == 'restoring':
            return rec.get('to') == entry_id
        return False
    return False


def _remove_workspace(session, entry_id):
    """Remove /fat32/xy-forever/workspaces/<id> if present and not the active workspace."""
    if _workspace_active(session, entry_id):
        return
    root = WORKSPACES.rstrip('/')
    try:
        names = {name.decode('utf-8', 'strict') for kind, _, name in session.entries(root) if kind == 1}
    except package_store.StoreError:
        return  # /fat32 unavailable: never fail firmware removal
    if entry_id in names:
        session.erase(root + '/' + entry_id)


def write(dev, args, files, out=print):
    """One host job over the device's existing single-job exclusion and file primitives."""
    try:
        if args.command == 'library-remove' and args.id == 'opxy-121' and recovery.supported(dev):
            raise package_store.StoreError('OP-XY 1.2.1 is kept for stock recovery.')
        with package_store.Session(dev) as session:
            if args.command == 'library-remove':
                session.remove(LIBRARY.rstrip('/') + '/' + args.id)
                _remove_workspace(session, args.id)
            elif args.command == 'library-add':
                base = LIBRARY + args.id + '/'
                body = {path[len(base) :]: data for path, data in files}
                body['files.sha256'] = package_store.list_text(body)
                package_store.validate(body)
                sources = {}
                if args.content is not None:
                    for _sha, rel in read_files_sha256(body[LIST]):
                        source = args.content / rel
                        if source.is_file():
                            sources[rel] = source.read_bytes()
                    session.retain(read_files_sha256(body[LIST]), sources, factory=True)
                _, removed = session.replace(base.rstrip('/'), body)
            if args.command != 'library-add':
                removed = session.collect()
        out(
            '%s%s: ok%s'
            % (
                args.command,
                ' ' + args.id if hasattr(args, 'id') else '',
                ' (no content list)' if files and len(files) == 2 else '',
            )
        )
        if files and len(files) == 2:
            out(missing_note(args.id))
        out('content blobs collected: %d' % removed)
        return 0
    except (OSError, ValueError) as error:
        out('refused: %s' % error)
        return 2
