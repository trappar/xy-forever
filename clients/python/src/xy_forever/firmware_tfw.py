"""Add firmware to the OP-XY: unpacked at once at the menu, else at the next start. The client reads only the outer header for display
and duplicate detection. The device checks the package and imports the OS and factory content."""

import re
import struct
from dataclasses import dataclass

from . import (
    dev_entry,
    device_jobs,
    host_write,
    native_json,
    package_records,
    package_store,
    recovery,
    tfw_parts,
    transport,
)
from . import usb_proto as P
from .common import Refused, sha256_hex

INBOX = package_store.ROOT + '/inbox'
HEAD = 0x80 + 0x9C + 32


@dataclass(frozen=True)
class Firmware:
    id: str
    name: str

    @property
    def path(self):
        return f'{INBOX}/{self.id}.tfw'


def identify(head):
    """A firmware's provisional library id and display name, or None for a pack or malformed input."""
    return _preview(head) if len(head) >= HEAD else None


def _preview(head):
    if len(head) < 0x45 or head[:4] != bytes.fromhex('babecafe') or head[64:69] != bytes.fromhex('beefcafe01'):
        return None
    major, minor, patch, build = struct.unpack_from('<4H', head, 8)
    versions = [major, minor, patch]
    version = '.'.join(map(str, versions))
    if build:
        version += f'+{build}'
        versions.append(build)
    separator = '-' if build or max(versions) > 9 else ''
    return Firmware('opxy-' + separator.join(map(str, versions)), f'OP-XY {version}')


def firmware(data):
    entry = identify(data)
    if entry is None:
        raise Refused('expected an OP-XY firmware .tfw file. Add sound packs on the Sound packs page.')
    return entry


def _repairs(store, entry, data):
    """OP-XY 1.2.1 can't be deleted where it is kept for recovery: its original .tfw replaces a damaged or changed
    entry at the next start instead. The device decides the same way (firmware_stock_intact)."""
    if entry.id != 'opxy-121' or not recovery.supported(store.dev) or sha256_hex(data) != recovery.ARCHIVE_SHA256:
        return False
    path = f'{package_store.LIBRARY}/{entry.id}'
    try:
        if package_records.values(store.read(path + '/manifest.json', optional=True) or b'').get('kind') != 'official':
            return True
    except native_json.RecordError:
        return True
    return any(
        store.sha256(f'{path}/{name}', size, optional=True) != bytes.fromhex(expected)
        for name, size, expected in (
            ('os.ldr', dev_entry.STOCK_BYTES, dev_entry.STOCK_SHA256),
            ('content.sha256', 0, recovery.LIST_SHA256),
        )
    )


def _queue(store, entry, data, parts, progress, damaged=None):
    """parts: data as a package in parts, or None to send all of it. damaged: the library's lacks stored files that data
    brings back."""
    sent = data if parts is None or (damaged and entry.id == 'opxy-121') else parts  # 1.2.1's import checks them all
    replace = False
    folders = {name for kind, _, name in store.entries(package_store.LIBRARY) if kind == 1}
    installed = entry.id.encode() in folders
    if installed and not damaged and not _repairs(store, entry, data):
        path = f'{package_store.LIBRARY}/{entry.id}'
        manifest = store.read(path + '/manifest.json', optional=True)
        if (
            manifest
            and package_records.values(manifest).get('kind') == 'official'
            and any(not kind and name == b'os.ldr' for kind, _, name in store.entries(path))
        ):
            return 'already installed'
        raise Refused(f'{entry.id} is in use. Remove it before adding {entry.name}.')
    for kind, size, raw in store.entries(INBOX):
        if (
            kind
            or len(raw) > 63
            or not re.fullmatch(rb'[\x20-\x7e]+\.tfw', raw, re.I)
            or re.search(rb'[/\\:]|bootloader', raw, re.I)
        ):
            continue
        path = INBOX + '/' + raw.decode()
        if installed and path == recovery.ARCHIVE:
            continue  # it leaves the library's entry as it is
        if size >= 0x45:
            code, head = store.dev.read_file(path, 0, HEAD)
            package_store.check(code, 'read ' + path)
            pending = _preview(head)
            if pending:
                if pending == entry:
                    waiting = data if size == len(data) else tfw_parts.stored(store.dev, path, size, data)
                    if waiting is not None:
                        code, same = host_write.holds(store.dev, path, waiting)
                        package_store.check(code, 'hash ' + path)
                        if same and (path != entry.path or waiting in (data, sent)):
                            return 'already queued'
                        replace = same  # its parts are no longer the ones this OP-XY needs
                    if not replace:
                        raise Refused(
                            f'A different file is queued for {entry.name}. To replace it, remove {path} and add this file again.'
                        )
                folders.add(pending.id.encode())
        if path.lower() == entry.path and not replace:
            raise Refused(f'{path} is in use. Move it before adding {entry.name}.')
    if not installed and len(folders) >= P.ids.MAX_LIBRARY:
        raise Refused('The firmware library is full. Delete a firmware first.')
    code = host_write.put(store.dev, sent, entry.path, progress, say=lambda _: None)
    package_store.check(code, 'upload ' + entry.path)
    return 'missing or damaged files. The next start repairs it' if damaged else 'queued'


# job.status's code of an import whose file is wrong (target/boot/mods_save.ipp unusable)
UNUSABLE = (P.ids.S_IMAGE, P.ids.S_CRC, P.ids.S_SHA, P.ids.S_REFUSED, P.ids.S_BAD_REQUEST)


def _waiting(dev, entry):
    """The path of entry's upload if it is still in the inbox: the OP-XY sets one it can never import aside, but not the
    startup firmware's own."""
    code, listed = package_store.unless_busy(dev, lambda: dev.list_dir(INBOX))
    package_store.check(code, 'list ' + INBOX)
    for kind, size, raw in listed:
        if not kind and size >= 0x45 and raw.lower().endswith(b'.tfw'):
            path = INBOX + '/' + raw.decode()
            code, head = dev.read_file(path, 0, HEAD)
            if not code and _preview(head) == entry:
                return path
    return None


def _unpack(dev, ident):
    """Import a queued firmware at the menu. Return (ready, the OP-XY's reason when it tried and stopped, whether the
    file can never be imported)."""
    code, _ = package_store.unless_busy(dev, lambda: device_jobs.converge(dev, device_jobs.IMPORT, ident))
    if code:
        return False, '', False  # the next start's: 1.2.1, an older build's first import, or the OP-XY is busy
    for _ in range(2400):
        code, report = device_jobs.converge(dev, device_jobs.REPORT)
        if not code and report['state'] == device_jobs.ENDED:
            never = False
            if report['job']:  # the import's own: a startup choice's save may have run since
                code, job = device_jobs.job_status(dev, report['job'])
                never = not code and job['code'] in UNUSABLE
            return False, report['reason'].rstrip('.') or 'it did not finish', never
        if not code and not report['state']:
            return True, '', False
        if code not in (0, P.ids.S_BUSY):
            return False, device_jobs.plain(code), False
        transport.pause(dev.t, 0.25)
    return False, 'it did not finish', False


def add_firmware(dev, data, *, startup=False, out=print, progress=None):
    """Send a complete .tfw, have it unpacked (now, else at the next start) and optionally save the startup pick. Return the firmware's library identity."""
    entry = firmware(data)
    info = dev.hello_info
    if not info or not info.proto.startswith('1.') or int(info.proto[2:]) < 49:
        raise Refused('Update XY Forever to import firmware .tfw files (protocol 1.49 or later).')
    damaged, parts = tfw_parts.planned(dev, data)
    package_store.library(dev)  # an entry that is away is put back first
    with package_store.Session(dev, sweep=False) as store:
        outcome = _queue(store, entry, data, parts, progress, damaged)
    queued = 'queued' in outcome
    if queued and int(info.proto[2:]) >= 54:
        out(f'{entry.name}: unpacking.')
        ready, why, never = _unpack(dev, entry.id)
        if ready:
            outcome, queued = 'ready', False
        elif never:
            path = _waiting(dev, entry)
            raise Refused(
                f'{entry.name} was not added. {why}.' + (f' To add it again, remove {path} first.' if path else '')
            )
        elif why:
            outcome += f' ({why})'
    out(f'{entry.name} ({entry.id}): {outcome}.' + (' The OP-XY unpacks it at the next start.' if queued else ''))
    if startup:
        code = dev.set_startup(entry.id)
        if code:
            raise Refused(f'Could not select {entry.name} for startup ({P.status_name(code)}).')
        out(f'Startup firmware: {entry.name}.')
    return entry
