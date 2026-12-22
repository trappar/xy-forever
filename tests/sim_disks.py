"""The simulator's record of a disk after each storage operation (control `set keep_disks 1`; host/sim/stock.cpp
keep_disk), and a disk put back from it: the power cuts of a whole plan from one run of it."""

import os
import stat


def kept(root):
    """The disks that differ, in order: each {name: (mode, inode, bytes)}, a folder's bytes None."""
    last = {}
    with root.with_name(root.name + '.disks').open('rb') as f:
        while count := f.readline():
            disk = {}
            for _ in range(int(count)):
                name, mode, inode, size, data = f.readline().decode().rstrip('\n').split('\t')
                body = None if stat.S_ISDIR(int(mode)) else f.read(int(size)) if data == '1' else last[name][2]
                disk[name] = (int(mode), int(inode), body)
            yield disk
            last = disk


def read(root):
    """A folder as such a disk."""
    disk = {}
    for path in root.rglob('*'):
        s = path.lstat()
        disk[str(path.relative_to(root))] = (s.st_mode, s.st_ino, None if path.is_dir() else path.read_bytes())
    return disk


def _known(disk):
    """Each name with what it is: its mode, bytes and the names of the same file."""
    names = {}
    for name, (_, inode, body) in disk.items():
        if body is not None:
            names.setdefault(inode, []).append(name)
    return {n: (m, b, tuple(sorted(names[i])) if b is not None else None) for n, (m, i, b) in disk.items()}


def restore(root, disk):
    """root made that disk, its hard links too; only what differs is written."""
    old, new = _known(read(root)), _known(disk)
    for name in sorted(old, reverse=True):
        if old[name] != new.get(name):
            path = root / name
            if old[name][1] is not None:
                path.unlink()
            elif name not in new or new[name][1] is not None:
                path.rmdir()
    for name in sorted(new):
        mode, body, same = new[name]
        path = root / name
        if path.exists():
            continue
        if body is None:
            path.mkdir()
        elif name != same[0]:
            os.link(root / same[0], path)
            continue
        else:
            path.write_bytes(body)
        path.chmod(stat.S_IMODE(mode))
