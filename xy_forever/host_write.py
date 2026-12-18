"""Streamed, replace-safe file writes over XY Forever's serial protocol (1.18: file.write_begin, file.write_data,
file.write_end; #4). The bytes go straight to a temporary file on the device; the device checks them, reads the file
back and renames it onto the target in one step, so a cut cable or a power cut leaves the old file or the new one.
No size limit from the staging buffer. Used by xyf-host put and the tests."""

import hashlib
import struct
import zlib
from contextlib import closing

from xy_forever import usb_proto as P

# put/rm/mkdir/mv/cp write only here (the device checks again: target/file_engine.hpp; xyf_host.py, clients/ts inWriteArea).
AREA_TEXT = 'under /yaffs2/, never bootloader.dev or upgrade/'
WRITE_ROOTS = ('/yaffs2/',)  # since 1.13: all of /yaffs2 but the two below


def in_write_area(path):
    """The device's write area (since 1.13): below /yaffs2/, no empty, '.' or '..' part, never
    /yaffs2/bootloader.dev nor /yaffs2/upgrade or below it (ASCII case ignored). The device checks again."""
    root = next((r for r in WRITE_ROOTS if path.startswith(r)), None)
    rest = path[len(root) :].split('/') if root else []
    if not rest or not all(p and p not in ('.', '..') for p in rest):
        return False
    first = rest[0].lower()
    return first != 'upgrade' and not (len(rest) == 1 and first == 'bootloader.dev')


def timeout_of(kind):
    return P.ids.COMMANDS[kind]['timeout_ms'] / 1000.0


def send_chunks(dev, kind, data, progress):
    """Send stage.data or file.write_data. Return the status and bytes acknowledged before any failure."""
    info = getattr(dev, 'hello_info', None)
    depth = info.pipe if info is not None and hasattr(dev, 'pipeline') else 1
    step = P.ids.MAX_DATA if depth > 1 else P.ids.PUT_CHUNK
    timeout = timeout_of(kind)
    offsets = range(0, len(data), step)
    payloads = (struct.pack('<I', at) + data[at : at + step] for at in offsets)
    replies = (
        dev.pipeline(kind, payloads, depth, timeout)
        if depth > 1
        else (dev.call(kind, payload, timeout=timeout) for payload in payloads)
    )
    with closing(replies):
        for at, (code, body) in zip(offsets, replies, strict=True):
            if code:
                return code, at
            end = min(at + step, len(data))
            # A pipelined retry can report later chunks the device has already received (clients/ts sendPieces).
            if len(body) != 4:
                raise OSError('%s: invalid received count' % P.ids.COMMANDS[kind]['name'])
            received = struct.unpack('<I', body)[0]
            maximum = len(data) if depth > 1 else end
            if not end <= received <= maximum:
                raise OSError('%s: device has %d bytes, expected %d' % (P.ids.COMMANDS[kind]['name'], received, end))
            if progress:
                progress(end, len(data))
    return 0, len(data)


class Upload:
    """The data and checksums shared by the begin request and read-back verification."""

    def __init__(self, data):
        self.data = data
        self.crc = zlib.crc32(data)
        self.sha = hashlib.sha256(data).digest()
        self.header = struct.pack('<II', len(data), self.crc) + self.sha
        self.write_timeout = 60.0 + len(data) / 20000.0

    def stage(self, dev, progress):
        code, _ = dev.call(P.PUT_BEGIN, self.header, timeout=timeout_of(P.PUT_BEGIN))
        if code:
            return code
        code, _ = send_chunks(dev, P.PUT_DATA, self.data, progress)
        if code:
            return code
        code, _ = dev.call(P.PUT_END, timeout=timeout_of(P.PUT_END))
        return code

    def write_staged(self, dev, path, progress):
        """Before 1.18, stage the file and write it in place."""
        code = self.stage(dev, progress)
        if code:
            return code, 0, 0, 0, None
        code, written, back = dev.file_write(path, self.sha, timeout=self.write_timeout)
        return code, written, back, 0, None

    def write_stream(self, dev, path, progress):
        code, _ = dev.call(
            P.ids.WRITE_BEGIN, path.encode('utf-8') + b'\0' + self.header, timeout=timeout_of(P.ids.WRITE_BEGIN)
        )
        if code:
            return code, 0, 0, 0, None
        code, done = send_chunks(dev, P.ids.WRITE_DATA, self.data, progress)
        if code:
            return code, done, 0, 0, None
        code, body = dev.call(P.ids.WRITE_END, timeout=self.write_timeout)
        written, back, error = struct.unpack_from('<III', body) if len(body) >= 12 else (0, 0, 0)
        return code, written, back, error, bytes(body[12:44]) if len(body) >= 44 else None


def write_stream(dev, path, data, progress=None):
    """(status, written, readback_crc, error, readback_sha256) of one streamed write; progress(done, total) after each
    piece. readback_sha256 (1.40, #419): the SHA-256 of the file as the device read it back, which it checked against
    the one sent; None from an earlier device."""
    return Upload(data).write_stream(dev, path, progress)


def streams(dev):
    """The device answers file.write_begin (1.18; a device without a hello list is taken to)."""
    info = getattr(dev, 'hello_info', None)
    return info is None or info.answers(P.ids.WRITE_BEGIN)


def hashes(dev):
    """The device hashes a stored file itself (file.hash, 1.32): a check needs no read-back over USB."""
    info = getattr(dev, 'hello_info', None)
    return info is not None and not info.pre_v1 and info.answers(P.ids.HASH_FILE)


def stored_sha256(dev, path, size=0):
    """(status, SHA-256) of the file stored at path, hashed on the device (file.hash, 1.32); size: the bytes expected
    (the time the host waits). The device hashes a file of any size; an older build's too_large (past 64 MiB) is no
    failure and no mismatch: the file is read back in pieces (any size) and hashed here (#371)."""
    code, body = dev.call(P.ids.HASH_FILE, path.encode('utf-8') + b'\0', timeout=60.0 + size / 20000.0)
    if code == P.ids.S_TOO_LARGE:
        code, data = dev.read_all(path, limit=1 << 40)
        return code, hashlib.sha256(data).digest()
    return code, body[4:36]


def holds(dev, path, data, read):
    """(status, whether the file stored at path holds exactly data): compared by SHA-256, hashed on the device from 1.32
    (stored_sha256), before it read back whole over USB with read(path) -> (status, bytes)."""
    want = hashlib.sha256(data).digest()
    if hashes(dev):
        code, sha = stored_sha256(dev, path, len(data))
    else:
        code, back = read(path)
        sha = hashlib.sha256(back).digest()
    return code, not code and sha == want


def write_staged(dev, path, data, progress=None):
    """The staged equivalent of write_stream for devices before 1.18."""
    return Upload(data).write_staged(dev, path, progress)


def put_checked(dev, data, remote, progress=None, say=print):
    """(status, hashed): write data to remote (streamed, then renamed onto it; staged on a device before 1.18), status 0
    only when written and read back exactly; hashed: that read-back gave the data's SHA-256 too (1.40, #419), so the
    stored file needs no file.hash."""
    upload = Upload(data)
    write = upload.write_stream if streams(dev) else upload.write_staged
    code, written, back, error, sha = write(dev, remote, progress)
    say(
        'put-file %s: %s, written %d/%d, read-back CRC %08x (expected %08x)%s'
        % (remote, P.status_name(code), written, len(data), back, upload.crc, ', error %d' % error if error else '')
    )
    if code == 0 and (written != len(data) or back != upload.crc or (sha is not None and sha != upload.sha)):
        say('NOT verified')
        return 1, False
    return code, code == 0 and sha is not None


def put(dev, data, remote, progress=None, say=print):
    """put_checked's status alone."""
    return put_checked(dev, data, remote, progress, say)[0]
