"""Package transactions over the existing file service (session ABI 1).

Only scratch folders are visible until one directory rename publishes a checked
package. Removal commits by moving it out of the published tree. A session holds
the device's existing job exclusion so MTP, sweep and content jobs cannot race
validation or the reachability snapshot used by blob collection.
"""

import contextlib
import re
import secrets
import struct

from . import depth, host_write, package_records
from . import usb_proto as P
from .common import crc32_hex, sha256_hex
from .transport import BUSY_S, unless_busy
from .xyf_entry import ListError, read_files_sha256

ROOT = '/yaffs2/xy-forever'
TMP = ROOT + '/tmp'
BLOBS = ROOT + '/blobs'
LIBRARY = ROOT + '/firmware'
PACK_RECORDS = ROOT + '/pack-records'  # an imported pack's records, beside its folder (target/content/blob.hpp)
PACK_REFERENCES = '/xyf-pack-v1.sha256'
HEX = re.compile(r'[0-9a-f]{64}\Z')
MISSING = P.ids.S_NOT_FOUND
# An entry that is replaced is away between two renames, its old package ID.old and the complete new one ID.new beside
# it in the library (docs/storage/entry-swap.md). No firmware's id has a dot: the menu passes over both, but its blob
# collection reads their lists, and nothing sweeps them.
SWAP = re.compile(r'(.+)\.(?:old|new)\Z')
# The old package where clients up to 0.4.1 kept it, in tmp/; the new one is beside it, without -old.
EARLIER_SWAP = re.compile(r'((?:pkg-v1|rename)-[0-9a-f]{16})-old\Z')
# How long reading the library waits for the package session a cut client left: the OP-XY ends it after 10 s.
ABANDONED_S = 12
WORKSPACES = '/fat32/xy-forever/workspaces'
READ_LIMIT = 64 * 1024 * 1024 + P.ids.MAX_READ


class StoreError(IOError):
    pass


def check(code, operation):
    if code:
        raise StoreError('%s: %s' % (operation, P.status_name(code)))


def list_text(files):
    text = ''.join('%s  %s\n' % (sha256_hex(data), path) for path, data in sorted(files.items())).encode('ascii')
    read_files_sha256(text)
    return text


def package_name(name):
    return (
        1 <= len(name) <= 127
        and name[-1] not in '. '
        and 'bootloader' not in name.lower()
        and all(0x20 <= ord(c) <= 0x7E and c not in '/\\:' for c in name)
    )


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


def library(dev):
    """(status, the folders' names under firmware/), as every reader of the library takes them. An entry whose
    replacement was cut short is put back first, so that nothing is decided from a library without it: in a package
    session, unless another client keeps one. Costs a listing of tmp/ when nothing was cut."""

    def folders(path):
        code, entries = unless_busy(dev, lambda: dev.list_dir(path))
        return code, [raw.decode('utf-8', 'replace') for kind, _, raw in entries or () if kind == 1]

    code, names = folders(LIBRARY)
    if code:
        return code, []
    if any(map(SWAP.match, names)) or any(map(EARLIER_SWAP.match, folders(TMP)[1])):
        # Another client's session, or a fault: the library as it is. A lost link shows in the next read.
        with contextlib.suppress(OSError, ValueError), Session(dev, False, ABANDONED_S) as session:
            session.recover()
        code, names = folders(LIBRARY)
    return code, [name for name in names if not SWAP.match(name)]


def validate(files):
    """Strict admission before any write. The boot/library reader remains lenient."""
    listed = {path: sha for sha, path in read_files_sha256(files['files.sha256'])}
    if set(files) != set(listed) | {'files.sha256'}:
        raise StoreError('files.sha256 does not own exactly the staged package')
    for path, sha in listed.items():
        if sha256_hex(files[path]) != sha:
            raise StoreError('%s: SHA-256 differs' % path)
    name = package_records.record_name(files)
    if name is None:
        raise StoreError('no manifest.json')
    fields = package_records.parse(files[name], name)
    if fields.get('type') in (None, 'firmware'):
        image = files.get('os.ldr')
        if (
            image is None
            or fields.get('bytes') != len(image)
            or fields.get('sha256') != sha256_hex(image)
            or fields.get('crc32') != crc32_hex(image)
        ):
            raise StoreError('firmware integrity fields differ from os.ldr')
    if ('content.sha256' in files) != ('firmware.version' in files):
        raise StoreError('content.sha256 and firmware.version must come together')
    if 'content.sha256' in files:
        read_files_sha256(files['content.sha256'])
    return fields


class Session:
    def __init__(self, dev, sweep=True, wait=BUSY_S):
        self.dev = dev
        self.wait = wait
        self.sweep_on_enter = sweep
        self.recovered = False  # recover put an entry back: what was read of the library before no longer holds
        self.token = secrets.token_bytes(32)

    def command(self, action):
        code, _ = self.dev.call(P.ids.PACKAGE_SESSION, struct.pack('<II', 1, action) + self.token)
        check(code, 'package.session')

    def __enter__(self):
        request = struct.pack('<II', 1, 0) + self.token
        code = None

        def acquire():
            # Asked for again only once no other session is held: the OP-XY takes every package.session, a refused one
            # too, as a sign that the holder is there, so asking on would keep a cut client's for ever. job.status,
            # busy itself while one is held, is none.
            nonlocal code
            if code == P.ids.S_BUSY and self.dev.call(P.ids.JOB_STATUS, struct.pack('<I', 0))[0] == P.ids.S_BUSY:
                return code, b''
            code, body = self.dev.call(P.ids.PACKAGE_SESSION, request)
            return code, body

        unless_busy(self.dev, acquire, self.wait)
        check(code, 'package.session')
        if self.sweep_on_enter:
            self.sweep()
        return self

    def __exit__(self, kind, value, traceback):
        if kind:
            with contextlib.suppress(OSError, ValueError):
                self.finish()
        else:
            self.finish()

    def finish(self):
        self.command(2)
        # The close resynchronizes A's library view. USB remains live meanwhile.
        code, _ = unless_busy(self.dev, lambda: self.dev.list_dir(ROOT), every=0.02)
        check(code, 'package window close')

    def read(self, path, optional=False):
        self.command(1)
        code, data = self.dev.read_all(path, limit=READ_LIMIT)
        if optional and code == MISSING:
            return None
        check(code, 'read %s' % path)
        return data

    def entries(self, path):
        self.command(1)
        code, entries = self.dev.list_dir(path)
        if code == MISSING:
            return []
        check(code, 'list %s' % path)
        return entries

    def sha256(self, path, size=0, optional=False):
        """Digest of a stored file, or None if optional and missing."""
        self.command(1)
        code, sha = host_write.stored_sha256(self.dev, path, size)
        if optional and code == MISSING:
            return None
        check(code, 'hash %s' % path)
        return sha

    def write(self, path, data):
        """Writes data to path. The device checks the SHA-256 of the bytes it received and compares the file it read back
        with them by CRC-32 before it renames the file onto path (host_write.put): nothing is hashed again."""
        self.command(1)
        if depth.refusal(path):
            raise StoreError(depth.refusal(path))
        check(host_write.put(self.dev, data, path, say=lambda _: None), 'write %s' % path)

    def change(self, kind, path):
        self.command(1)
        code, error = self.dev.change(kind, path)
        if kind == P.ids.MAKE_DIR and code == P.ids.S_STORAGE and error == 17:
            return
        check(code, 'change %s (errno %d)' % (path, error))

    def rename(self, source, target):
        self.command(1)
        code, error = self.dev.rename(source, target)
        check(code, 'rename %s -> %s (errno %d)' % (source, target, error))

    def erase(self, folder):
        for kind, _, raw in self.entries(folder):
            name = raw.decode('utf-8', 'strict')
            if not name or name in ('.', '..') or '/' in name:
                raise StoreError('unsafe directory entry')
            path = folder + '/' + name
            if kind == 1:
                self.erase(path)
            elif kind == 0:
                self.change(P.ids.DELETE_FILE, path)
            else:
                raise StoreError('package scratch contains a non-file: %s' % path)
        self.change(P.ids.REMOVE_DIR, folder)

    def names(self, folder):
        return {raw.decode('utf-8', 'replace') for _, _, raw in self.entries(folder)}

    def sweep(self):
        kept = self.recover()
        for kind, _, raw in self.entries(TMP):
            name = raw.decode('utf-8', 'replace')
            if kind == 1 and name.startswith('pkg-v1-') and name not in kept:
                self.erase(TMP + '/' + name)

    def recover(self):
        """Ends every replacement that was cut short: an entry that is away comes back, its new package if that is
        complete, else the old one; then what is left of the swap goes. Returns the folders of tmp/ it can't tell the
        entry of, which are not to be erased."""
        library, kept = self.names(LIBRARY), set()
        for name in sorted({match[1] for match in map(SWAP.match, library) if match}):
            target = LIBRARY + '/' + name
            self.settle(target, name in library, target + '.new', target + '.old')
        for match in filter(None, map(EARLIER_SWAP.match, sorted(self.names(TMP)))):
            new, old = TMP + '/' + match[1], TMP + '/' + match[0]
            entry = self.earlier_id((old, new), library)
            if not entry or not self.settle(LIBRARY + '/' + entry, entry in library, new, old):
                kept |= {match[0], match[1]}
        return kept

    def settle(self, target, there, new, old):
        """Ends one swap: False, and nothing erased, when the entry is away and neither package is whole."""
        if not there:
            whole = new if self.completed(new, old) else old if self.completed(old, new) else None
            if not whole:
                return False
            self.rename(whole, target)
            self.recovered = True
        for left in (new, old):
            if left.rsplit('/', 1)[1] in self.names(left.rsplit('/', 1)[0]):
                self.erase(left)
        return True

    def completed(self, folder, other):
        """Whether folder has every file its list names, once those publish moves from one to the other are back."""
        listed, others = self.listed(folder), self.listed(other)
        folders = {}
        for rel, sha in sorted(listed.items()):
            parent = (folder + '/' + rel).rsplit('/', 1)[0]
            if parent not in folders:
                folders[parent] = self.names(parent)
            if rel.rsplit('/', 1)[-1] in folders[parent]:
                continue
            if others.get(rel) != sha or '/' in rel or rel not in self.names(other):
                return False
            self.rename(other + '/' + rel, folder + '/' + rel)
        return bool(listed)

    def listed(self, folder):
        with contextlib.suppress(ListError):
            return {
                rel: sha for sha, rel in read_files_sha256(self.read(folder + '/files.sha256', optional=True) or b'')
            }
        return {}

    def earlier_id(self, folders, library):
        """The entry an earlier client's swap was of: the one its name gives, if that is in the library, or if it is
        missing there and the OP-XY knows it (its saved setup, the open project's record or a parked project). Else
        None: a name can have changed since."""
        for folder in folders:
            with contextlib.suppress(ValueError):
                record = self.read(folder + '/' + package_records.NATIVE, optional=True)
                name = record and package_records.parse(record).get('name')
                if not name:
                    continue
                entry = user_id(name, ())
                if entry in library:
                    return entry
                for known in ('config.json', 'workspace-state.json'):
                    if b'"%s"' % entry.encode() in (self.read(ROOT + '/' + known, optional=True) or b''):
                        return entry
                return entry if entry in self.names(WORKSPACES) else None
        return None

    def scratch(self):
        # Versioned names identify only this transaction's disposable scratch.
        self.change(P.ids.MAKE_DIR, TMP)
        name = TMP + '/pkg-v1-' + secrets.token_hex(8)
        self.change(P.ids.MAKE_DIR, name)
        return name

    def has_blob(self, sha):
        self.command(1)
        code, _ = self.dev.read_file(BLOBS + '/' + sha, 0, 1)
        if code != MISSING:
            check(code, 'read blob %s' % sha)
        return code != MISSING

    def retain(self, references, sources=None, *, factory=False):
        """Stores the blobs the references miss: a firmware switch reads only blobs, never the live files."""
        sources = sources or {}
        if factory:
            existing = {name.decode('ascii') for kind, _, name in self.entries(BLOBS) if kind == 0 and name.isascii()}
        else:  # a build's few files: each looked up, as the whole store (a sound pack's files too) takes seconds to list
            existing = {sha for sha in {sha for sha, _ in references} if self.has_blob(sha)}
        for sha, rel in references:
            if sha in existing:
                continue
            data = sources.get(rel)
            if data is None:
                data = self.read('/yaffs2/content/' + rel, optional=True)
                if factory and rel == 'op1_factory.json' and (data is None or sha256_hex(data) != sha):
                    data = self.read(ROOT + '/content-official/op1_factory.json', optional=True)
            if data is None or sha256_hex(data) != sha:
                raise StoreError('content unavailable or differs: %s (%s)' % (rel, sha))
            self.write(BLOBS + '/' + sha, data)
            existing.add(sha)

    def publish(self, target, files, keep=()):
        """Publishes files ({rel: bytes}) as target. keep: rels the published target already holds with these bytes (the
        caller checked them): moved over from it on the device after the rest is staged, never sent."""
        if not package_name(target.rsplit('/', 1)[-1]):
            raise StoreError('unsafe package name')
        if not target.startswith(LIBRARY + '/'):
            raise StoreError('unsupported package destination')
        # Validate every final and temporary path before the first staged byte.
        scratch = self.scratch()
        # A first setup that found no OS made no firmware/ for the rename to land in.
        self.change(P.ids.MAKE_DIR, LIBRARY)
        for rel in files:
            if depth.refusal(scratch + '/' + rel) or depth.refusal(target + '/' + rel):
                raise StoreError('package exceeds storage depth')
        for rel, data in sorted(files.items()):
            if rel not in keep:
                self.write(scratch + '/' + rel, data)
        if target.rsplit('/', 1)[-1] not in self.names(LIBRARY):
            if keep:
                raise StoreError('%s is gone: nothing to keep from it' % target)
            self.rename(scratch, target)
            return
        # The one that is there steps aside, then is erased: after a cut anywhere, recover ends it. The kept files move
        # over only now, so the target is away just for these renames.
        new, old = target + '.new', target + '.old'
        self.rename(scratch, new)
        self.rename(target, old)
        for rel in sorted(keep):
            self.rename(old + '/' + rel, new + '/' + rel)
        self.rename(new, target)
        self.erase(old)

    def replace(self, target, files, keep_unchanged=False):
        """Publishes files as target with its content/ files retained as blobs, then deletes the blobs only the package
        it replaces named: (rels kept on the device, blobs deleted). keep_unchanged: its unchanged top-level files are
        moved over on the device, not sent (publish's scratch has no subfolders to move the others into)."""
        before, dropped = {}, set()
        # No package there, or a damaged list: nothing dropped here, the device frees its blobs when idle.
        with contextlib.suppress(ListError):
            before = {
                rel: sha for sha, rel in read_files_sha256(self.read(target + '/files.sha256', optional=True) or b'')
            }
            dropped = {sha for rel, sha in before.items() if rel.startswith('content/')}
            if 'content.sha256' in before:
                content_list = self.read(target + '/content.sha256', optional=True)
                if content_list is None:
                    del before['content.sha256']  # listed but lost: sent again, not kept
                else:
                    dropped |= {sha for sha, _ in read_files_sha256(content_list)}
        listed = read_files_sha256(files['files.sha256'])
        keep = [rel for sha, rel in listed if keep_unchanged and '/' not in rel and before.get(rel) == sha]
        content = [(sha, rel[len('content/') :]) for sha, rel in listed if rel.startswith('content/')]
        self.retain(content, {rel: files['content/' + rel] for _, rel in content})
        self.publish(target, files, keep=keep)
        return keep, self.collect(dropped)

    def remove(self, target):
        scratch = self.scratch()
        # Remove the empty placeholder; target is detached by one rename.
        self.change(P.ids.REMOVE_DIR, scratch)
        self.rename(target, scratch)
        self.erase(scratch)

    def references(self):
        keep = set()
        overlay = False
        for kind, _, name in self.entries(LIBRARY):
            if kind != 1:
                continue
            folder = LIBRARY + '/' + name.decode('utf-8', 'strict')
            for manifest in ('content.sha256', 'files.sha256'):
                text = self.read(folder + '/' + manifest, optional=True)
                if text is None:
                    continue
                for sha, rel in read_files_sha256(text):
                    if manifest == 'content.sha256' or rel.startswith('content/'):
                        keep.add(sha)
                        overlay |= manifest == 'files.sha256'
        # Recovery remains live even without a library entry or an installed overlay.
        recovery = self.read(ROOT + '/recovery/content.sha256', optional=True)
        if recovery is not None:
            keep.update(sha for sha, _ in read_files_sha256(recovery))
        if overlay:
            # An Open-XY overlay still needs the saved factory set after removing its original base.
            saved = self.read(ROOT + '/content-official/content.sha256', optional=True)
            if saved is not None:
                keep.update(sha for sha, _ in read_files_sha256(saved))
        for kind, _, name in self.entries(PACK_RECORDS):
            if kind != 1:
                continue
            data = self.read(PACK_RECORDS + '/' + name.decode('utf-8', 'strict') + PACK_REFERENCES, optional=True)
            if data is not None:
                keep.update(sha for sha, _ in read_files_sha256(data))
        return keep

    def installed(self):
        """The hashes content-state.json lists. A switch removes a file only when it still is its blob, so these blobs
        stay while their files are installed, even when no package names them any more."""
        record = self.read(ROOT + '/content-state.json', optional=True) or b''
        return {sha.decode('ascii') for sha in re.findall(rb'"([0-9a-f]{64})"', record)}

    def collect(self, dropped=None):
        """Deletes the blobs nothing references; the number deleted. dropped: only these hashes (those the replaced
        package held): nothing else lost a reference, and the device collects a cut push's leftovers when idle."""
        if dropped is not None and not dropped:
            return 0
        # Complete, strict reachability snapshot first. A malformed/newer list
        # aborts before any deletion; the session prevents concurrent mutation.
        if (
            self.read(ROOT + '/job.json', optional=True) is not None
            or self.read(ROOT + '/job.json.old', optional=True) is not None
        ):
            return 0  # unresolved intent retains every content blob until replay or undo completes
        keep = self.references()
        removed = 0
        if dropped is not None:
            unnamed = set(dropped) - keep
            for sha in sorted(unnamed - self.installed() if unnamed else ()):
                if self.has_blob(sha):
                    self.change(P.ids.DELETE_FILE, BLOBS + '/' + sha)
                    removed += 1
            return removed
        keep |= self.installed()
        for kind, _, name in self.entries(BLOBS):
            sha = name.decode('ascii', 'strict')
            if kind == 0 and HEX.fullmatch(sha) and sha not in keep:
                self.change(P.ids.DELETE_FILE, BLOBS + '/' + sha)
                removed += 1
        return removed
