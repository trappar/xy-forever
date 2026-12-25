"""The mod files an older Open-XY install left in /yaffs2/content/: found by path, size and SHA-256 against the list
of what Open-XY published (old_mod_files.json, scripts/gen/old_mod_files.py), and removed when asked. The one exception
to "XY Forever deletes no file it didn't create" (docs/storage/old-mod-files.md). The same rules as
clients/ts/src/old-mods.ts."""

import json
from importlib import resources

from . import dev_entry, device_jobs, host_write, native_json, open_xy_zip, package_store
from . import usb_proto as P
from .common import Refused
from .transport import unless_busy
from .xyf_entry import ListError, read_files_sha256

CONTENT = '/yaffs2/content/'
LISTED = 'old_mod_files.json'
UNFINISHED = 'a content switch is unfinished: start your OP-XY once, then run this again'


def published():
    """Path in content/ -> each published version of the file, [bytes, 'sha256:' and its first 32 hex digits]."""
    return json.loads(resources.files('xy_forever').joinpath(LISTED).read_text(encoding='utf-8'))['files']


def _entries(dev, folder):
    """{name: (kind, size)} of a folder; none when it is missing."""
    code, entries = unless_busy(dev, lambda: dev.list_dir(folder))
    if code and code != P.ids.S_NOT_FOUND:
        raise Refused('%s could not be read (%s)' % (folder, device_jobs.plain(code)))
    return {} if code else {raw.decode('utf-8', 'replace'): (kind, size) for kind, size, raw in entries}


def _read(dev, path):
    code, data = unless_busy(dev, lambda: dev.read_all(path, limit=1 << 20))
    if code:
        raise Refused('%s could not be read (%s)' % (path, device_jobs.plain(code)))
    return data


def _needed(dev):
    """Every path in content/ that a firmware in the library or the installed content has. Refused when it can't be
    known: a firmware that starts with the files as they are, an unfinished content switch, a list that can't be
    read."""
    needed, own = set(), _entries(dev, package_store.ROOT)
    state = dev_entry.CONTENT_STATE.rsplit('/', 1)[1]
    if {'job.json', 'job.json.old', state + '.old'} & set(own):
        raise Refused(UNFINISHED)
    if state in own:
        record = _read(dev, dev_entry.CONTENT_STATE)
        head = native_json.content_state_head(record)
        if not head or head.get('state') == 'switching':
            raise Refused(UNFINISHED)
        needed.update(line[0] for line in json.loads(record)['files'])
    for entry, fields in open_xy_zip.library_entries(dev):
        folder = '%s/%s' % (package_store.LIBRARY, entry)
        if 'os.ldr' not in _entries(dev, folder):
            continue  # no firmware: one cut short
        kind = fields.get('kind')
        if kind == 'official':
            continue  # its files are never at a mod's paths (scripts/gen/old_mod_files.py)
        if kind != dev_entry.KIND_OPEN_XY and (kind == dev_entry.KIND_CUSTOM or not fields.get('content')):
            raise Refused('%s may use them: it starts with the files as they are' % (fields.get('name') or entry))
        try:
            listed = read_files_sha256(_read(dev, folder + '/files.sha256'))
        except ListError as error:
            raise Refused("%s's list of files is damaged (%s)" % (fields.get('name') or entry, error)) from None
        needed.update(path.removeprefix('content/') for _, path in listed if path.startswith('content/'))
    return needed


def find(dev, files):
    """(paths to remove, mods' own empty folders, how many changed files stay), the paths in content/. Lists the
    folders of known mods, and reads more only when one is there; the OP-XY hashes a file only when its path and size
    match."""
    folders = {path.rsplit('/', 1)[0] for path in files}
    found, empty = [], []

    def read(folder):
        entries = _entries(dev, CONTENT + folder)
        found.extend(
            ('%s/%s' % (folder, name), size)
            for name, (kind, size) in entries.items()
            if kind == 0 and '%s/%s' % (folder, name) in files
        )
        return entries

    for top in sorted({folder.split('/')[0] for folder in folders}):
        for name, (kind, _) in read(top).items():
            folder = '%s/%s' % (top, name)
            if kind == 1 and folder in folders and not read(folder):
                empty.append(folder)
    if not found and not empty:
        return [], [], 0
    needed = _needed(dev)
    old, changed = [], 0
    for path, size in found:
        if path in needed:
            continue
        same = [sha for length, sha in files[path] if length == size]
        if same:
            code, digest = unless_busy(
                dev, lambda path=path, size=size: host_write.stored_sha256(dev, CONTENT + path, size)
            )
            if code:
                raise Refused('content/%s could not be read (%s)' % (path, device_jobs.plain(code)))
            if 'sha256:' + digest.hex()[:32] in same:
                old.append(path)
                continue
        changed += 1
    return old, empty, changed


def _change(dev, kind, path):
    code, _ = unless_busy(dev, lambda: dev.change(kind, CONTENT + path))
    if code and code != P.ids.S_NOT_FOUND:
        raise Refused('content/%s could not be removed (%s): run this again' % (path, device_jobs.plain(code)))


def remove(dev, files):
    """Finds them again and deletes them, then the mods' own folders left empty: (paths removed, folders removed, how
    many changed files stay). Each step leaves a state this finds and finishes when run again."""
    old, empty, changed = find(dev, files)
    for path in old:
        _change(dev, P.ids.DELETE_FILE, path)
    own = {*empty, *(path.rsplit('/', 1)[0] for path in old if path.count('/') > 1)}
    if any(folder.startswith('aux_presets/') for folder in own):
        own.add('aux_presets')  # Open-XY's too: stock has none
    gone = []
    for folder in sorted(own, reverse=True):  # a folder after the ones in it
        if not _entries(dev, CONTENT + folder):
            _change(dev, P.ids.REMOVE_DIR, folder)
            gone.append(folder)
    return old, gone, changed


def counted(old, folders):
    """What there is, in words: '3 mod files', or '2 empty mod folders' when only those are left."""
    n, what = (len(old), 'mod file') if old else (len(folders), 'empty mod folder')
    return '%d %s%s' % (n, what, '' if n == 1 else 's')
