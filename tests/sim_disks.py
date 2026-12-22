"""A simulator's disk read whole after a storage operation (control `set hold_after`), and put back later: the power cuts
of a whole plan from one run of it."""

import os
import stat


def read(root):
    """The folder: {name: (mode, inode, bytes)}, a folder's bytes None."""
    disk = {}
    for folder, folders, files in os.walk(root):
        for name in folders + files:
            path = os.path.join(folder, name)
            s = os.lstat(path)
            body = None
            if not stat.S_ISDIR(s.st_mode):
                with open(path, 'rb', buffering=0) as f:
                    body = f.read()
            disk[os.path.relpath(path, root)] = (s.st_mode, s.st_ino, body)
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
