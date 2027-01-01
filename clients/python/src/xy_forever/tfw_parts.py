"""Only the bytes of an official firmware .tfw that this OP-XY needs (tfw.plan, protocol 1.52). The package is encrypted,
so the OP-XY itself reads its directory, from the head and the tail, and names the parts. They are put in the inbox as
one file, a package in parts (docs/protocol/cmd-library.md, tfw.plan), which the OP-XY imports as it does a whole one."""

import struct
import zlib

from . import usb_proto as P
from .transport import unless_busy

MAGIC = 0x54505958
END = 16
HEAD = 0x480
TAIL = 128 << 10  # the official packages' ZIP directory is about 82 KB


def join(data, parts):
    """The package in parts: the (offset, bytes) ranges of data, their table, and the end."""
    table = b''.join(struct.pack('<II', *part) for part in parts)
    trailer = table + struct.pack('<III', MAGIC, len(parts), len(data))
    source = memoryview(data)
    ranges = [source[at : at + size] for at, size in parts]
    return b''.join([*ranges, trailer, struct.pack('<I', zlib.crc32(trailer))])


def fits(data, parts):
    """The parts are in order, start with the head, stay inside data and leave most of it out."""
    at = 0
    for offset, size in parts:
        if not size or offset < at or offset + size > len(data):
            return False
        at = offset + size
    return bool(parts) and parts[0][0] == 0 and parts[0][1] >= HEAD and sum(size for _, size in parts) < len(data) // 2


def planned(dev, data):
    """(damaged, parts). damaged: this firmware is in the library and misses stored files, or has damaged ones; False:
    it is there and has them all; None: it is not, or this OP-XY cannot tell. parts: data as a package in parts, or None:
    send all of it (an older OP-XY, or one that made no plan)."""
    if len(data) < 4 * (HEAD + TAIL) or not dev.hello_info.answers(P.ids.TFW_PLAN):
        return None, None
    probe = join(data, [(0, HEAD), (len(data) - TAIL, TAIL)])
    if unless_busy(dev, lambda: (dev.stage(probe),))[0]:
        return None, None
    ask = lambda mode: unless_busy(dev, lambda: dev.call(P.ids.TFW_PLAN, struct.pack('<I', mode)))
    installed = not ask(2)[0]
    code = 0 if installed else ask(1)[0]
    if not code:
        code, body = ask(0)
    if code or len(body) < 8:
        return None, None
    package, count = struct.unpack_from('<II', body)
    if package != len(data) or len(body) != 8 + 8 * count:
        return None, None
    if installed and not count:
        return False, None
    parts = list(struct.iter_unpack('<II', body[8:]))
    return installed or None, join(data, parts) if fits(data, parts) else None


def stored(dev, path, size, data):
    """The file at path (size bytes), if it is a package in parts of data: what it must hold, else None."""
    if size < END:
        return None
    code, end = dev.read_file(path, size - END, END)
    if code or len(end) != END:
        return None
    magic, count, package, _ = struct.unpack('<4I', end)
    if magic != MAGIC or package != len(data) or not 0 < count <= 500 or size < END + 8 * count:
        return None
    table = b''
    while len(table) < 8 * count:
        code, piece = dev.read_file(path, size - END - 8 * count + len(table), min(1024, 8 * count - len(table)))
        if code or not piece:
            return None
        table += piece
    parts = list(struct.iter_unpack('<II', table))
    return join(data, parts) if fits(data, parts) else None
