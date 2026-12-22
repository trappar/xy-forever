"""Streamed, replace-safe file writes over XY Forever's serial protocol (1.18: file.write_begin, file.write_data,
file.write_end; #4). The bytes go straight to a temporary file on the device; the device checks them, reads the file
back and renames it onto the target in one step, so a cut cable or a power cut leaves the old file or the new one.
No size limit from the staging buffer. Used by xyf-host put and the tests."""

import contextlib
import hashlib
import struct
import zlib
from contextlib import closing

from xy_forever import usb_proto as P
from xy_forever.transport import unless_busy

# put/rm/mkdir/mv/cp write only here (the device checks again: target/link/file_engine.hpp; xyf_host.py, clients/ts inWriteArea).
AREA_TEXT = 'under /yaffs2/ (never bootloader.dev or upgrade/) or /fat32/'
WRITE_ROOTS = ('/yaffs2/', '/fat32/')  # since 1.13: all of /yaffs2 but the two below; all of /fat32


def in_write_area(path):
    """The device's write area (since 1.13): below /yaffs2/ or /fat32/, no empty, '.' or '..' part, never
    /yaffs2/bootloader.dev nor /yaffs2/upgrade or below it (ASCII case ignored). The device checks again."""
    root = next((r for r in WRITE_ROOTS if path.startswith(r)), None)
    rest = path[len(root) :].split('/') if root else []
    if not rest or not all(p and p not in ('.', '..') for p in rest):
        return False
    first = rest[0].lower()
    return root == '/fat32/' or (first != 'upgrade' and not (len(rest) == 1 and first == 'bootloader.dev'))


# A piece cut short on the way is dropped by the device (bad CRC), and the pieces after it in flight answer range.
# Resume at the first unconfirmed byte in smaller pieces, after a wait past the device's partial-frame reset (as
# clients/ts sendPieces).
WRITE_RETRY_S = (P.ids.IDLE_RESET_MS + 100) / 1000.0
WRITE_RESUMES = 4
# After those the piece is still sent again, in twice the time each, until the timeout is over (as clients/ts writeAgain).
WRITE_AGAIN_S = 1.0


def write_again(copy):
    return WRITE_RETRY_S if copy < WRITE_RESUMES - 1 else WRITE_AGAIN_S * 2 ** (copy - WRITE_RESUMES + 1)


def timeout_of(kind):
    return P.ids.COMMANDS[kind]['timeout_ms'] / 1000.0


def send_chunks(dev, kind, data, progress):
    """Send stage.data or file.write_data. Return the status and bytes acknowledged before any failure.

    Pipelined (hello pipe above 1), a lost piece (range) or a stall resumes at the first unconfirmed byte: one PUT_CHUNK
    piece alone, whose reply says what the device has, then PUT_CHUNK pieces in flight. After WRITE_RESUMES
    tries without progress the piece is sent in ever longer waits until the timeout is over. A resend inside what the
    device has is ok and leaves it unchanged; the end request checks the file."""
    info = getattr(dev, 'hello_info', None)
    depth = info.pipe if info is not None and hasattr(dev, 'pipeline') else 1
    name = P.ids.COMMANDS[kind]['name']
    timeout = timeout_of(kind)
    done = 0

    def check(body, end, ahead):
        """The device's received count after the piece ending at end; pipelined, it can be ahead (a resend's)."""
        nonlocal done
        if len(body) != 4:
            raise OSError('%s: invalid received count' % name)
        received = struct.unpack('<I', body)[0]
        if not end <= received <= (len(data) if depth > 1 else end):
            raise OSError('%s: device has %d bytes, expected %d' % (name, received, end))
        done = received if ahead else end
        if progress:
            progress(done, len(data))

    if depth <= 1:
        for at in range(0, len(data), P.ids.PUT_CHUNK):
            piece = data[at : at + P.ids.PUT_CHUNK]
            code, body = dev.call(kind, struct.pack('<I', at) + piece, timeout=timeout)
            if code:
                return code, at
            check(body, at + len(piece), False)
        return 0, len(data)

    wait = min(WRITE_RETRY_S, timeout)
    patience = (WRITE_RESUMES - 1) * wait + timeout  # the short retries, then the whole timeout
    step, stalled = P.ids.MAX_DATA, False
    while done < len(data):
        try:
            if stalled:
                piece = data[done : done + step]
                code, body = dev.call(
                    kind,
                    struct.pack('<I', done) + piece,
                    timeout=patience,
                    again=write_again,
                    stalls=WRITE_RESUMES - 1,
                )
                if code:
                    return code, done
                check(body, done + len(piece), True)
                stalled = False
                continue
            offsets = range(done, len(data), step)
            payloads = (struct.pack('<I', at) + data[at : at + step] for at in offsets)
            with closing(dev.pipeline(kind, payloads, depth, wait)) as replies:
                for at, (code, body) in zip(offsets, replies, strict=True):
                    if code:
                        break
                    check(body, min(at + step, len(data)), False)
            if not code:
                return 0, len(data)
            if code != P.ids.S_RANGE or timeout <= wait:
                return code, done
        except TimeoutError:
            if stalled or timeout <= wait:
                raise
            getattr(getattr(dev, 't', None), 'pause', lambda _: None)(
                WRITE_RETRY_S
            )  # the simulator's clock; real time has passed
        stalled = True
        step = P.ids.PUT_CHUNK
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
        try:
            code, _ = send_chunks(dev, P.PUT_DATA, self.data, progress)
        except KeyboardInterrupt:  # an unfinished staging holds the OP-XY's other work: end it
            with contextlib.suppress(Exception):
                dev.call(P.PUT_END, timeout=2.0)
            raise
        if code:
            return code
        code, _ = dev.call(P.PUT_END, timeout=timeout_of(P.PUT_END))
        return code

    def write_stream(self, dev, path, progress):
        begin = path.encode('utf-8') + b'\0' + self.header
        code, _ = unless_busy(dev, lambda: dev.call(P.ids.WRITE_BEGIN, begin, timeout=timeout_of(P.ids.WRITE_BEGIN)))
        if code:
            return code, 0, 0, 0, None
        code, done = send_chunks(dev, P.ids.WRITE_DATA, self.data, progress)
        if code:
            return code, done, 0, 0, None
        end = lambda: dev.call(P.ids.WRITE_END, timeout=self.write_timeout)
        try:
            code, body = end()
        except TimeoutError:  # its reply was lost: the device answers a repeat of a successful end the same
            code, body = unless_busy(dev, end)
        written, back, error = struct.unpack_from('<III', body) if len(body) >= 12 else (0, 0, 0)
        return code, written, back, error, bytes(body[12:44]) if len(body) >= 44 else None


def write_stream(dev, path, data, progress=None):
    """(status, written, readback_crc, error, readback_sha256) of one streamed write; progress(done, total) after each
    piece. readback_sha256 (1.40): the SHA-256 of the bytes as the device received them, which it checked
    against the one sent and whose CRC-32 the file read back matched; None from an earlier device."""
    return Upload(data).write_stream(dev, path, progress)


def stored_sha256(dev, path, size=0):
    """Return (status, SHA-256), hashed on the device (file.hash). A file over its limit (too_large) is read back
    one piece at a time and hashed here."""
    code, body = dev.call(P.ids.HASH_FILE, path.encode('utf-8') + b'\0', timeout=60.0 + size / 20000.0)
    if code != P.ids.S_TOO_LARGE:
        return code, body[4:36]
    digest = hashlib.sha256()
    code = dev.read_into(path, digest.update, limit=1 << 40)
    return code, digest.digest() if not code else b''


def holds(dev, path, data):
    """Return the status and whether the stored file has the same SHA-256 as data."""
    code, sha = stored_sha256(dev, path, len(data))
    return code, not code and sha == hashlib.sha256(data).digest()


def put_checked(dev, data, remote, progress=None, say=print):
    """(status, hashed): write data to remote (streamed, then renamed onto it), status 0 only when written and read
    back exactly; hashed: that read-back gave the data's SHA-256 too, so the stored file needs no file.hash."""
    upload = Upload(data)
    code, written, back, error, sha = upload.write_stream(dev, remote, progress)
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
