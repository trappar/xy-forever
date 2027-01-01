"""Publish or detach an inbox sound pack with one directory rename."""

import hashlib
import json
import secrets
import struct

from xy_forever import depth, transport
from xy_forever import package_store as store
from xy_forever import usb_proto as P
from xyf_dev.host import config_records

DLC = '/yaffs2/content/dlc'
INBOX = store.ROOT + '/inbox'
RETAINED = store.ROOT + '/packs'  # imported packs kept read-only while not active
RECORDS = store.PACK_RECORDS  # an imported pack's records (RECORDS/<id>/xyf-pack.json), outside the folder the OS reads
PACK_RECORD = b'xyf-pack.json'
# Turning a pack on or off, or marking it for deletion, saves the pack inputs (config.set version 3, as the web
# app and the Sound packs page do); the next boot from the menu applies them: one list for every base.
SAVE_ACTIONS = ('enable', 'disable', 'delete', 'keep')
SAVING = ('saved', 'waiting for a quiet moment to be written', 'the last write failed: set it again')  # config.get


def configure(sub):
    packs = sub.add_parser('packs', help='manage installed and inbox sound packs')
    actions = packs.add_subparsers(dest='pack_command', required=True)
    actions.add_parser('list', help='list installed pack IDs and vendor metadata')
    actions.add_parser('saved', help='the packs saved on and the delete marks (applied at the next boot)')
    for action, help_text in (
        ('enable', 'turn a pack (or an inbox .tfw) on at the next boot'),
        ('disable', 'turn a pack off at the next boot (its files stay)'),
        ('delete', 'delete a pack (or an inbox .tfw) at the next boot'),
        ('keep', "take a pack's delete mark away"),
    ):
        parser = actions.add_parser(action, help=help_text)
        parser.add_argument('id', help='exact pack ID or inbox .tfw')
        parser.add_argument('--yes', action='store_true', help='apply the change')
    for name in ('install', 'remove'):
        parser = actions.add_parser(name, help=name + ' one plain-folder pack')
        parser.add_argument('id', help='exact pack folder name')
        parser.add_argument('--yes', action='store_true', help='apply the change')


def plan(args):
    if args.pack_command in ('list', 'saved'):
        return None
    if not valid_name(args.id):
        print('refused: invalid pack folder ID')
        return 2
    print('Plan: %s pack %s.' % (args.pack_command, args.id))
    if not args.yes:
        print('Dry run. Use --yes to apply.')
        return 0
    return None


def valid_name(name):
    return store.package_name(name) and not name.lower().endswith('.cyacd') and name.lower() != 'ble.bin'


def kind_at(session, parent, name):
    for kind, _, raw in session.entries(parent):
        if raw == name.encode('utf-8'):
            return kind
    return None


def folder(session, parent, name, optional=False):
    kind = kind_at(session, parent, name)
    if kind is None and optional:
        return False
    if kind != 1:
        raise store.StoreError('expected a directory: %s/%s' % (parent, name))
    return True


def check_tree(session, source, target):
    """Look at directory entries, not followed links. Preflight the full destination before a change."""
    for kind, _, raw in session.entries(source):
        name = raw.decode('utf-8')
        if kind not in (0, 1) or not valid_name(name):
            raise store.StoreError('unsupported pack entry: %r' % name)
        child = source + '/' + name
        dest = target + '/' + name
        if max(len(child), len(dest)) >= 240 or depth.refusal(dest, folder=kind == 1):
            raise store.StoreError('pack path exceeds device limits: %s' % dest)
        if kind == 1:
            check_tree(session, child, dest)


class ManifestObject(dict):
    def __init__(self, pairs):
        super().__init__(pairs)
        self.folder_count = sum(key == 'folder' for key, _ in pairs)
        self.native_package = any(key == 'schema' and value == 'xy-forever.package' for key, value in pairs)


def nesting(value):
    if isinstance(value, dict):
        value = value.values()
    elif not isinstance(value, list):
        return 0
    return 1 + max((nesting(child) for child in value), default=0)


def reject_constant(value):
    raise ValueError('invalid JSON constant: ' + value)


def manifest(session, source, pack_id):
    entries = {raw: kind for kind, _, raw in session.entries(source)}
    if PACK_RECORD in entries:
        raise store.StoreError('pack record is reserved')
    if entries.get(b'manifest.json') != 0 or b'os.ldr' in entries:
        raise store.StoreError('expected an unambiguous sound pack with a regular manifest.json')
    code, data = session.dev.read_all(source + '/manifest.json', limit=4097)
    store.check(code, 'read pack manifest')
    if len(data) > 4096:
        raise store.StoreError('pack manifest exceeds 4096 bytes')
    value = json.loads(data.decode('utf-8'), object_pairs_hook=ManifestObject, parse_constant=reject_constant)
    if nesting(value) > 32:
        raise store.StoreError('pack manifest exceeds 32 nesting levels')
    if not isinstance(value, ManifestObject) or value.folder_count > 1 or value.get('folder', pack_id) != pack_id:
        raise store.StoreError('manifest folder does not match pack ID %s' % pack_id)
    if value.native_package:
        raise store.StoreError('native package manifests cannot be installed as sound packs')


def change(session, action, pack_id):
    if not valid_name(pack_id) or action not in ('install', 'remove'):
        raise store.StoreError('invalid pack ID or action')
    folder(session, '/yaffs2', 'xy-forever')
    folder(session, '/yaffs2', 'content')
    have_dlc = folder(session, '/yaffs2/content', 'dlc', optional=True)
    installed = DLC + '/' + pack_id
    if action == 'install':
        folder(session, store.ROOT, 'inbox')
        folder(session, INBOX, pack_id)
        if have_dlc and kind_at(session, DLC, pack_id) is not None:
            raise store.StoreError('pack ID already occupied: %s' % pack_id)
        source = INBOX + '/' + pack_id
        manifest(session, source, pack_id)
        check_tree(session, source, installed)
        if not have_dlc:
            session.change(P.ids.MAKE_DIR, DLC)
        session.rename(source, installed)
    else:
        folder(session, DLC, pack_id)
        if imported(session, pack_id):
            raise store.StoreError('imported pack: use packs disable or delete')
        manifest(session, installed, pack_id)
        folder(session, store.ROOT, 'tmp', optional=True)
        scratch = store.TMP + '/pkg-v1-' + secrets.token_hex(8)
        check_tree(session, installed, scratch)
        session.change(P.ids.MAKE_DIR, store.TMP)
        session.rename(installed, scratch)
        try:
            session.erase(scratch)
        except OSError as error:
            print('Pack detached; cleanup pending: %s' % error)


def imported(session, pack_id):
    """Whether pack_id has an imported pack's record."""
    return kind_at(session, RECORDS + '/' + pack_id, PACK_RECORD.decode('ascii')) == 0


def saved(dev):
    """(status, fields or None): config.get version 2, with `on` ([names turned on], the same for every
    base; None: none saved, the enabled packs stay on) and `deleted` ([names marked]) from its `packs`, and `mods` as
    a list."""
    code, body = dev.call(
        P.ids.CONFIG_GET, struct.pack('<I', 2), timeout=P.ids.COMMANDS[P.ids.CONFIG_GET]['timeout_ms'] / 1000.0
    )
    _, f = P.decode_reply(P.ids.CONFIG_GET, struct.pack('<I', code) + body, version=2)
    if code or f is None:
        return code or P.ids.S_BAD_REQUEST, None
    f['mods'] = f['mods'].split(',') if f['mods'] else []
    text, edition, f['pieces'] = '', None, True
    while True:  # version 2 has no room for long lists: version 3, in pieces
        body = struct.pack('<II', 3, len(text))
        code, body = dev.call(P.ids.CONFIG_GET, body, timeout=P.ids.COMMANDS[P.ids.CONFIG_GET]['timeout_ms'] / 1000.0)
        if code == P.ids.S_UNSUPPORTED:  # before 1.61
            code, text, f['pieces'] = 0, f['packs'], False
            break
        _, piece = P.decode_reply(P.ids.CONFIG_GET, struct.pack('<I', code) + body, version=3)
        if code or piece is None:
            return code or P.ids.S_BAD_REQUEST, None
        text = text + piece['packs'] if edition in (None, piece['edition']) else ''
        edition = piece['edition'] if text else None
        if len(text) >= piece['total'] and (text or not piece['total']):
            break
    f['on'], f['deleted'], f['off'] = config_records.pack_inputs(text)
    return code, f


def save_request(f, on, deleted, off=None):
    """config.set version 2 for config.get version 2's fields f (its flags and base sent back as reported; the
    mods that wait stay without being named) with the pack inputs on and deleted, and off (None: f's, kept)."""
    off = f.get('off', ()) if off is None else off
    body = struct.pack('<II', 2, f['flags']) + b''.join(
        text.encode('ascii') + b'\0' for text in (f['base'], '', config_records.pack_text(on, deleted, off))
    )
    return body + hashlib.sha256(body).digest()


def edit_requests(f, on, deleted, off=None):
    """config.set version 3's requests from config.get's fields f to the pack inputs on, deleted and off (None: kept)."""
    lines = {'packs': []} if f['on'] is None and on is not None else {}
    texts, used = [], 0
    for key, was, now in (('packs', f['on'], on), ('deleted', f['deleted'], deleted), ('off', f['off'], off)):
        was, now = dict.fromkeys(was or ()), dict.fromkeys((was if key == 'off' and now is None else now) or ())
        for name in ['-' + n for n in was if n not in now] + ['+' + n for n in now if n not in was]:
            if used + len(name) + 12 > 2900:
                texts.append(lines)
                lines, used = {}, 0
            used += len(name) + (1 if key in lines else 10)
            lines.setdefault(key, []).append(name)
    requests = []
    for request in texts + [lines] * bool(lines):
        text = ''.join('%s=%s\n' % (key, ','.join(names)) for key, names in request.items())
        body = struct.pack('<I', 3) + text.encode('ascii') + b'\0'
        requests.append(body + hashlib.sha256(body).digest())
    return requests


def save(dev, on, deleted, timeout=transport.BUSY_S, off=None):
    """Destructive: (status, reason) of config.set, the pack inputs replaced by on ([names]) and deleted
    ([names]) (and off, when given); the rest sent back as config.get version 2 has it. Sent again while the device
    answers busy. The next boot applies it."""
    code, f = saved(dev)
    if code:
        return code, ''
    answer_s, body = P.ids.COMMANDS[P.ids.CONFIG_SET]['timeout_ms'] / 1000.0, b''
    for payload in edit_requests(f, on, deleted, off) if f['pieces'] else [save_request(f, on, deleted, off)]:
        code, body = store.unless_busy(dev, lambda p=payload: dev.call(P.ids.CONFIG_SET, p, timeout=answer_s), timeout)
        if code:
            break
    return code, body[4:].decode('ascii', 'replace')


def print_saved(dev):
    code, f = saved(dev)
    if code:
        print('packs saved: %s' % P.status_name(code))
        return 1
    print('base: %s' % (f['base'] or 'none'))
    if f['on'] is None:
        print('on: nothing saved (the packs stay as they are)')
    else:
        print('on: %s' % (', '.join(f['on']) or 'none'))
    print('marked for deletion: %s' % (', '.join(f['deleted']) or 'none'))
    print('turned off, not ours yet: %s' % (', '.join(f['off']) or 'none'))
    print('saving: %s' % SAVING[f['saving']])
    return 0


def enabled(dev):
    """The pack folders in content/dlc (each on until a save says otherwise)."""
    code, children = store.unless_busy(dev, lambda: dev.list_dir(DLC))
    if code == P.ids.S_NOT_FOUND:
        return []
    store.check(code, 'list %s' % DLC)
    return [raw.decode('utf-8') for kind, _, raw in children if kind == 1 and raw not in (b'.', b'..')]


def found(dev, name):
    """Whether pack name is in content/dlc without our records (put there some other way)."""
    if name not in enabled(dev):
        return False
    code, _ = store.unless_busy(dev, lambda: dev.list_dir(RECORDS + '/' + name))
    return code == P.ids.S_NOT_FOUND


def edit(dev, action, name, timeout=transport.BUSY_S):
    """Destructive: (status, reason) of saving one pack change as the Sound packs page does (applied at the next boot):
    enable or disable, name on or off (its delete mark kept); delete, name marked (on or off as it was, so keep puts
    it back); keep, the mark taken away. Before the first on or off the enabled packs count as on (a mark alone
    saves no on list: they stay as they are). A pack without our records turned off goes in the off list (the
    next boot takes it over, then turns it off); on takes it out."""
    code, f = store.unless_busy(dev, lambda: saved(dev), timeout)
    if code:
        return code, ''
    on = None if f['on'] is None else list(f['on'])
    deleted, off = list(f['deleted']), [n for n in f['off'] if n != name]
    if action == 'disable' and found(dev, name):
        off.append(name)
    if action in ('enable', 'disable'):
        on = [n for n in (enabled(dev) if on is None else on) if n != name] + ([name] if action == 'enable' else [])
    elif action == 'delete' and name not in deleted:
        deleted.append(name)
    elif action == 'keep':
        deleted = [n for n in deleted if n != name]
    return save(dev, on, deleted, timeout=timeout, off=off)


def command(dev, args):
    if args.pack_command == 'list':
        return list_packs(dev)
    if args.pack_command == 'saved':
        return print_saved(dev)
    action, pack_id = args.pack_command, args.id
    try:
        if action in SAVE_ACTIONS:
            code, reason = edit(dev, action, pack_id)
            if code:
                print('pack %s failed: %s%s' % (action, P.status_name(code), ': ' + reason if reason else ''))
                return 1
            what = {'enable': 'turns on', 'disable': 'turns off', 'delete': 'is deleted', 'keep': 'is kept'}[action]
            print('Saved: pack %s %s at the next boot from the menu.' % (pack_id, what))
            return 0
        with store.Session(dev, sweep=False) as session:
            change(session, action, pack_id)
    except (OSError, ValueError, RecursionError) as error:
        print('pack %s failed: %s' % (action, error))
        return 1
    print('%s pack %s' % ('Installed' if action == 'install' else 'Removed', pack_id))
    return 0


def pack_rows(dev, root, state, rows, records):
    """Append a row per pack folder of root (one with a manifest.json); 0, or the status that stopped it. records: the
    IDs with an imported pack's record."""
    code, children = store.unless_busy(dev, lambda: dev.list_dir(root))  # a toggle's window still settling
    if code == P.ids.S_NOT_FOUND:
        children = []
    elif code:
        print('list %s: %s' % (root, P.status_name(code)))
        return code
    for kind, _, raw in children:
        if kind != 1:
            continue
        pack = raw.decode('utf-8')
        if not pack or pack in ('.', '..') or '/' in pack or '\0' in pack:
            print('invalid pack folder in directory listing: %r' % pack)
            return 1
        folder = root + '/' + pack
        code, entries = store.unless_busy(dev, lambda: dev.list_dir(folder))
        if code:
            print('list %s: %s' % (folder, P.status_name(code)))
            return code
        names = {name for k, _, name in entries if k == 0}
        if b'manifest.json' not in names:
            continue
        path = folder + '/manifest.json'
        code, body = store.unless_busy(dev, lambda: dev.read_all(path, limit=1 << 16))
        if code and code != P.ids.S_TOO_LARGE:
            print('read %s: %s' % (path, P.status_name(code)))
            return code
        row = dict(id=pack, state=state)
        if raw in records:
            row['imported'] = True
            row['firmware'] = 'every official firmware'  # TE's sound packs run on each one
        if code:
            row['error'] = 'manifest too large'
        else:
            try:
                manifest = json.loads(body)
                if not isinstance(manifest, dict):
                    raise ValueError('expected an object')
                for field in ('name', 'version', 'author', 'description'):
                    if field in manifest:
                        row[field] = manifest[field]
            except (ValueError, RecursionError) as error:
                row['error'] = 'invalid manifest: %s' % error
        rows.append(row)
    return 0


def list_packs(dev):
    """Installed packs (content/dlc/, state active) and retained imported packs (xy-forever/packs/, state retained),
    with their manifest's metadata; an imported pack (its record in pack-records/) runs on every official firmware, and
    says so."""
    rows = []
    code, folders = store.unless_busy(dev, lambda: dev.list_dir(RECORDS))
    if code == P.ids.S_NOT_FOUND:
        folders = []
    elif code:
        print('list %s: %s' % (RECORDS, P.status_name(code)))
        return code
    records = set()
    for kind, _, raw in folders:
        if kind != 1:
            continue
        folder = RECORDS + '/' + raw.decode('utf-8')
        code, entries = store.unless_busy(dev, lambda: dev.list_dir(folder))
        if code:
            print('list %s: %s' % (folder, P.status_name(code)))
            return code
        if (0, PACK_RECORD) in {(k, name) for k, _, name in entries}:
            records.add(raw)
    for root, state in ((DLC, 'active'), (RETAINED, 'retained')):
        code = pack_rows(dev, root, state, rows, records)
        if code:
            return code
    print(json.dumps(rows, ensure_ascii=False, indent=2))
    return 0
