"""Queue firmware on the OP-XY for the next start. The client reads only the outer header for display
and duplicate detection. The device checks the package and imports the OS and factory content."""

import re
import struct
from dataclasses import dataclass

from . import host_write, package_records, package_store
from . import usb_proto as P
from .common import Refused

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
        raise Refused('expected an OP-XY firmware .tfw file. Add sound packs on the Content page.')
    return entry


def _queue(store, entry, data, progress):
    folders = {name for kind, _, name in store.entries(package_store.LIBRARY) if kind == 1}
    if entry.id.encode() in folders:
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
        if size >= 0x45:
            code, head = store.dev.read_file(path, 0, HEAD)
            package_store.check(code, 'read ' + path)
            pending = _preview(head)
            if pending:
                if pending == entry:
                    if size == len(data):
                        code, same = host_write.holds(store.dev, path, data)
                        package_store.check(code, 'hash ' + path)
                        if same:
                            return 'already queued'
                    raise Refused(
                        f'A different file is queued for {entry.name}. To replace it, remove {path} and add this file again.'
                    )
                folders.add(pending.id.encode())
        if path.lower() == entry.path:
            raise Refused(f'{path} is in use. Move it before adding {entry.name}.')
    if len(folders) >= P.ids.MAX_LIBRARY:
        raise Refused('The firmware library is full. Delete a firmware first.')
    code, _ = host_write.put_checked(store.dev, data, entry.path, progress, say=lambda _: None)
    package_store.check(code, 'upload ' + entry.path)
    return 'queued'


def add_firmware(dev, data, *, startup=False, out=print, progress=None):
    """Queue a complete .tfw and optionally save the startup pick. Return the firmware's library identity."""
    entry = firmware(data)
    info = dev.hello_info
    if not info or not info.proto.startswith('1.') or int(info.proto[2:]) < 49:
        raise Refused('Update XY Forever to import firmware .tfw files (protocol 1.49 or later).')
    with package_store.Session(dev, sweep=False) as store:
        outcome = _queue(store, entry, data, progress)
    out(
        f'{entry.name} ({entry.id}): {outcome}.'
        + (' The OP-XY unpacks it at the next start.' if 'queued' in outcome else '')
    )
    if startup:
        code = dev.set_startup(entry.id)
        if code:
            raise Refused(f'Could not select {entry.name} for startup ({P.status_name(code)}).')
        out(f'Startup firmware: {entry.name}.')
    return entry
