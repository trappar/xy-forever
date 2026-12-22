"""The device client every host tool shares: the connection to the XY Forever USB service (the OP-XY's CDC port, or
the simulator's TCP endpoint), the request and reply calls (Device) and the wait for the menu (connect). xyf-host
(xyf_host.py) and the developer package's `xyf` (xyf.py) both use it, so its imports must ship with that package.

Protocol (docs/PROTOCOL.md): the HELLO reply's `cmds` lists the commands the device answers; Device refuses to send
any other. A device without `cmds` (pre-v1, build 153 and earlier) is assumed to answer every 1.0 command.
"""

import errno
import hashlib
import os
import socket
import struct
import subprocess
import sys
import time
from contextlib import closing

from xy_forever import bounds, device_lock, host_trust, host_write, transport
from xy_forever import usb_proto as P
from xy_forever.common import POWER_ON_WITH_PLAY
from xy_forever.native_json import parse_state_slot
from xy_forever.transport import SerialPort, TcpPort, device_ports, sim_address

# The stock CDC receive ring holds 0x800 bytes and the device drains it
# 256 bytes per poll; a 4 KiB PUT_DATA frame overflowed it (no reply). One
# 1 KiB frame (+ 20 bytes framing) is in flight at a time, unless hello says pipe= above 1 (1.33).
PUT_CHUNK = P.ids.PUT_CHUNK
READ_RANGE = P.ids.MAX_READ  # 4 KiB replies hung B on the stock serial (seen on the device).
RESEND_S = 3.0  # Device.pipeline: the last request in flight is sent once more when its reply has not come in this
INSTALL_TIMEOUT = 900.0  # host bound for one INSTALL (v3 link sessions have no device cap)
COPY_RATE = 10000.0  # file.copy: the host waits its timeout plus 1 s per this many bytes
SLOTS = ('/yaffs2/xy-forever/state-a.json', '/yaffs2/xy-forever/state-b.json')


SIM = os.environ.get('XYF_SIM') or None  # HOST:PORT,CONTROL of the device simulator (--sim)


def sim_listening(address):
    """True when the simulator's USB endpoint accepts a connection (the device's port exists)."""
    try:
        socket.create_connection(sim_address(address)[:2], timeout=0.5).close()
        return True
    except OSError:
        return False


def find_port():
    if SIM:
        return 'sim:' + SIM if sim_listening(SIM) else None
    ports = device_ports()
    return ports[0] if ports else None


def open_port(port):
    return TcpPort(port[len('sim:') :]) if port.startswith('sim:') else SerialPort(port)


def print_log(ms, text):
    sys.stderr.write('[device %8.3f s] %s\n' % (ms / 1000.0, text))
    sys.stderr.flush()


class Unsupported(Exception):
    """The device's HELLO says it does not answer this command (nothing was sent)."""


class Device:
    def __init__(self, transport, on_log=print_log):
        self.t = transport
        self.parser = P.Parser()
        self.seq = 0
        self.on_log = on_log
        self.log = []  # (device ms, text) of every LOG frame received
        self.progress = []  # (phase, done, total) of every PROGRESS event received (1.37: boot.install's sectors)
        self.hello_info = None  # P.Hello of the last HELLO reply (None: not seen, nothing refused)
        self.on_ask = host_trust.say_ask  # the device asks (waiting): said once per call, sent again
        # The simulator answers at once, so a whole call to it (asks included) ends within this
        self.sim_call_s = bounds.SIM_CALL_S if isinstance(transport, TcpPort) else None

    def _log_frame(self, body):
        if len(body) < 8:
            return
        ms, text = struct.unpack_from('<I', body, 4)[0], body[8:].decode('ascii', 'replace')
        self.log.append((ms, text))
        if self.on_log:
            self.on_log(ms, text)

    def _event(self, kind, body):
        """An event frame (seq 0): a log line or (1.37) install progress; other events are ignored."""
        if kind == P.LOG | P.REPLY:
            self._log_frame(body)
        elif kind == P.PROGRESS | P.REPLY and len(body) >= 16:
            self.progress.append(struct.unpack_from('<III', body, 4))

    def call(self, kind, payload=b'', timeout=5.0, **copies):
        """(status, body); copies: once()'s again and stalls, only for a request that may run twice."""
        end = time.monotonic() + (self.sim_call_s or 0)
        return host_trust.call(
            lambda: self.once(
                kind,
                payload,
                timeout if not self.sim_call_s else min(timeout, max(0.0, end - time.monotonic())),
                **copies,
            ),
            kind,
            self.on_ask,
            lambda seconds: transport.pause(self.t, seconds),  # not_ready waits on the device's clock
        )

    def once(self, kind, payload=b'', timeout=5.0, again=None, stalls=0):
        """One request. again(n): the wait after copy n (from 0) before it is sent once more; a reply to any copy answers
        it, all within timeout. stalls: how many copies may find the port taking no bytes (WRITE_STALL each)."""
        info = self.hello_info
        if kind != P.HELLO and info is not None and not info.answers(kind):
            name = P.ids.COMMANDS[kind]['name'] if kind in P.ids.COMMANDS else '0x%02x' % kind
            raise Unsupported(
                'the device (%s) does not answer %s (0x%02x); update XY Forever' % (info.describe(), name, kind)
            )
        seqs, wait, due = set(), 0.0, None

        def send():
            nonlocal wait, due
            self.seq = (self.seq + 1) & 0xFF
            seqs.add(self.seq)
            wait = again(len(seqs) - 1) if again else None
            try:
                self.t.write(P.encode(kind, self.seq, payload))
            except TimeoutError:
                if len(seqs) > stalls:
                    raise
            due = None if wait is None else time.monotonic() + wait

        deadline = time.monotonic() + timeout
        send()
        while time.monotonic() < deadline:
            if due is not None and time.monotonic() >= due:
                self.parser.reset()  # a cut frame then cannot swallow the next reply
                getattr(self.t, 'pause', lambda _: None)(wait)  # the simulator's clock; real time has passed
                send()
            for k, seq, body in self.parser.feed(self.t.read(0.2 if due is None else min(0.2, wait))):
                if seq == 0 and (k & 0xF0) == 0xD0:
                    self._event(k, body)
                    continue
                if k == kind | P.REPLY and seq in seqs:
                    if len(body) < 4:
                        raise OSError('short reply')
                    return struct.unpack_from('<I', body)[0], body[4:]
                if due is not None:  # a late reply to an older request: the device is at work through its queue
                    due = time.monotonic() + wait
        self.parser.reset()  # a late reply then cannot complete a frame
        raise TimeoutError('no reply to 0x%02x within %.1f s' % (kind, timeout))

    def pipeline(self, kind, payloads, depth, timeout):
        """(status, body) of each request in payloads (an iterable), in order, with up to depth requests in flight
        (protocol 1.33, hello pipe=: file.read_stream, file.write_data and stage.data only; depth 1 is one at a time).
        The device answers in order, so a reply that is missing while a later one came was lost on the way: that request
        is sent again (all three answer a resend), as is the oldest when its reply has not come in RESEND_S, then in
        twice the time each until timeout is over: a resend's reply can be lost as well. A reply to any copy counts. Closing
        the generator early leaves the requests still out unanswered: their replies are dropped as stale. The caller
        sends the first request of a transfer with call() (the Ask before USB control question)."""
        payloads = iter(payloads)
        out = []  # [seqs, payload, sent at, left of timeout (None: not resent), next wait], oldest first
        early = {}  # id of the entry -> (status, body) of a reply that came before the oldest's

        def send(entry):
            self.seq = self.seq % 255 + 1
            entry[0].add(self.seq)
            entry[2] = time.monotonic()
            self.t.write(P.encode(kind, self.seq, entry[1]))

        def fill():
            while len(out) < depth:
                payload = next(payloads, None)
                if payload is None:
                    return
                out.append([set(), payload, 0.0, None, min(timeout, RESEND_S)])
                send(out[-1])

        fill()
        while out:
            head = out[0]
            if id(head) in early:
                yield early.pop(id(head))
                out.pop(0)
                fill()
                continue
            wait = head[4] if head[3] is None else min(head[4], head[3])
            if time.monotonic() - head[2] > wait:
                self.parser.reset()  # a cut frame then cannot swallow the next reply
                if head[3] is None:
                    head[3] = timeout
                else:
                    head[3] -= wait
                    head[4] *= 2
                    if head[3] <= 0:
                        raise TimeoutError('no reply to 0x%02x within %.1f s' % (kind, timeout))
                send(head)
                continue
            for k, seq, body in self.parser.feed(self.t.read(0.05)):
                if seq == 0 and (k & 0xF0) == 0xD0:
                    self._event(k, body)
                    continue
                at = next((i for i, e in enumerate(out) if seq in e[0]), None)
                if k != kind | P.REPLY or at is None:
                    continue  # stale
                if len(body) < 4:
                    raise OSError('short reply')
                early[id(out[at])] = struct.unpack_from('<I', body)[0], body[4:]
                if at and id(out[0]) not in early and out[0][3] is None:
                    out[0][3] = timeout  # a later reply came first: the oldest's was lost
                    send(out[0])

    def hello(self):
        code, body = self.call(P.HELLO)
        text = body.decode('ascii', 'replace')
        if code == 0:
            self.hello_info = P.Hello(text)
        return code, text

    def read_file(self, path, offset=None, length=READ_RANGE):
        """Whole small file, or (offset given) up to length bytes from offset."""
        payload = path.encode() + b'\0' + (struct.pack('<II', offset, length) if offset is not None else b'')
        code, body = self.call(P.READ_FILE, payload, timeout=15.0)
        return code, body

    def menu_log(self, start=0):
        """diag.menu_log (1.34): (status, boot, at, end, durable, text) of this boot's menu log from offset start;
        boot 0 until the menu read its file, at past start when older lines were dropped."""
        code, body = self.call(P.ids.MENU_LOG, struct.pack('<I', start))
        if code or len(body) < 16:
            return code, 0, start, start, 0, ''
        boot, at, end, durable = struct.unpack_from('<4I', body)
        return code, boot, at, end, durable, body[16:].decode('ascii', 'replace')

    def read_all(self, path, limit=16 << 20, progress=None):
        """Return the status and all bytes read, including any successful pieces before an error."""
        data = bytearray()
        code = self.read_into(path, data.extend, limit, progress)
        return code, bytes(data)

    def read_stream(self, path, limit=16 << 20, progress=None, masked=False):
        """Read explicitly over file.read_stream (1.33). masked: ask for replies without a 0xFF byte (1.53), which Chrome
        on a Mac needs; this client opens the port raw and loses nothing without."""
        data = bytearray()
        code = self.read_into(path, data.extend, limit, progress, stream=True, masked=masked)
        return code, bytes(data)

    def read_into(self, path, consume, limit=16 << 20, progress=None, *, stream=None, masked=False):
        """Pass each successful piece to consume and return the final status. A short piece ends the file."""
        if stream is None:
            info = self.hello_info
            stream = info is not None and not info.pre_v1 and info.answers(P.ids.READ_STREAM)
        if stream:
            piece = P.ids.MAX_DATA if self.hello_info.pipe > 1 else READ_RANGE
            replies = self._stream_replies(path, piece, limit, masked)
        else:
            piece = READ_RANGE
            replies = (self.read_file(path, at) for at in range(0, limit, piece))

        done = 0
        with closing(replies):
            for code, body in replies:
                if code:
                    return code
                if masked:
                    body = P.unmask(body)
                consume(body)
                done += len(body)
                if progress:
                    progress(done)
                if len(body) < piece:
                    return 0
        return P.ids.S_TOO_LARGE

    def _stream_replies(self, path, piece, limit, masked):
        # Only the first request can ask for confirmation. Start the pipeline if another piece is needed.
        head = path.encode() + b'\0'
        timeout = P.ids.COMMANDS[P.ids.READ_STREAM]['timeout_ms'] / 1000.0
        tail = struct.pack('<I', 1) if masked else b''
        request = head + struct.pack('<II', 0, piece) + tail
        yield self.call(P.ids.READ_STREAM, request, timeout=timeout, again=lambda copy: RESEND_S * 2**copy)
        # A full initial reply still needs its EOF probe even when the limit is one piece.
        stop = max(limit, piece + 1) if limit > 0 else limit
        payloads = (head + struct.pack('<II', at, piece) + tail for at in range(piece, stop, piece))
        yield from self.pipeline(P.ids.READ_STREAM, payloads, self.hello_info.pipe, timeout)

    def stage(self, data, progress=None):
        return host_write.Upload(data).stage(self, progress)

    def set_startup(self, entry_id, prepare=False):
        """config.startup (protocol 1.45): entry_id picked as the startup firmware, as the menu's Firmware page picks
        it (saved at a quiet moment; the next start switches to it). prepare: pick it and get it ready now, its content
        installed at once, still at the menu, so the next start boots straight in (device tests, and replacing the
        firmware whose content is in place); `started` then means the content switch runs as a job (device_jobs.wait).
        Its status, asked again while busy: right after a pack change the write window is still settling."""
        from xy_forever import package_store

        body = struct.pack('<II', 1, 1 if prepare else 0) + entry_id.encode('ascii') + b'\0'
        return package_store.unless_busy(
            self, lambda: self.call(P.ids.STARTUP, body, timeout=75.0 if prepare else 5.0), every=0.25
        )[0]

    def library_boot(self, entry_id):
        """library.boot (1.7): boot entry_id once; ok means the device leaves the menu and USB goes away."""
        raw = entry_id.encode('ascii')
        code, _ = self.call(
            P.ids.LIBRARY_BOOT,
            raw + b'\0' + hashlib.sha256(raw).digest(),
            timeout=P.ids.COMMANDS[P.ids.LIBRARY_BOOT]['timeout_ms'] / 1000.0,
        )
        return code

    def file_write(self, path, sha, timeout):
        code, body = self.call(P.FILE_WRITE, path.encode('utf-8') + b'\0' + sha, timeout=timeout)
        written, back = struct.unpack_from('<II', body) if len(body) >= 8 else (0, 0)
        return code, written, back

    def list_page(self, path, skip=0):
        """One file.list page: (status, entries [(kind, size, name bytes)], more)."""
        code, body = self.call(
            P.LIST_DIR,
            path.encode('utf-8') + b'\0' + struct.pack('<I', skip),
            timeout=P.ids.COMMANDS[P.LIST_DIR]['timeout_ms'] / 1000.0,
        )
        if code:
            return code, [], 0
        if len(body) < 8:
            raise OSError('file.list: short reply for %s' % path)
        count, more = struct.unpack_from('<II', body)
        entries = parse_entries(body[8:])
        if len(entries) != count:
            raise OSError('file.list: %d entries announced, %d decoded' % (count, len(entries)))
        return code, entries, more

    def list_dir(self, path):
        """Every entry of a folder, page by page: (status, entries)."""
        found = []
        while True:
            code, entries, more = self.list_page(path, len(found))
            if code:
                return code, found
            found += entries
            if not more:
                return 0, found

    def change(self, kind, path):
        """file.delete, file.rmdir or file.mkdir, bound to the path's SHA-256: (status, error number)."""
        raw = path.encode('utf-8')
        code, body = self.call(
            kind, raw + b'\0' + hashlib.sha256(raw).digest(), timeout=P.ids.COMMANDS[kind]['timeout_ms'] / 1000.0
        )
        return code, struct.unpack_from('<I', body)[0] if len(body) >= 4 else 0

    def rename(self, source, target):
        """file.rename, bound to the SHA-256 of source NUL target: (status, error number)."""
        pair = source.encode('utf-8') + b'\0' + target.encode('utf-8')
        code, body = self.call(
            P.RENAME_FILE,
            pair + b'\0' + hashlib.sha256(pair).digest(),
            timeout=P.ids.COMMANDS[P.RENAME_FILE]['timeout_ms'] / 1000.0,
        )
        return code, struct.unpack_from('<I', body)[0] if len(body) >= 4 else 0

    def copy(self, source, target, size=0):
        """file.copy, bound to the SHA-256 of source NUL target: (status, bytes, error number, partial)."""
        pair = source.encode('utf-8') + b'\0' + target.encode('utf-8')
        code, body = self.call(
            P.COPY_FILE,
            pair + b'\0' + hashlib.sha256(pair).digest(),
            timeout=P.ids.COMMANDS[P.COPY_FILE]['timeout_ms'] / 1000.0 + size / COPY_RATE,
        )
        return (code,) + (struct.unpack_from('<III', body) if len(body) >= 12 else (0, 0, 0))

    def install(self, sha):
        code, body = self.call(P.INSTALL, sha, timeout=INSTALL_TIMEOUT)
        written, partition, sectors = struct.unpack_from('<III', body) if len(body) >= 12 else (0, 0, 0)
        return code, written, partition, sectors

    def uninstall(self, sha):
        code, body = self.call(P.UNINSTALL, sha, timeout=INSTALL_TIMEOUT)
        written, partition, sectors = struct.unpack_from('<III', body) if len(body) >= 12 else (0, 0, 0)
        return code, written, partition, sectors


def parse_entries(data):
    """file.list entries: [(kind, size, name bytes)] ({u8 kind, u32 size, u8 name bytes, name} each)."""
    out, at = [], 0
    while at + 6 <= len(data):
        kind, size, n = struct.unpack_from('<BIB', data, at)
        if at + 6 + n > len(data):
            raise OSError('file.list: an entry runs past the reply')
        out.append((kind, size, bytes(data[at + 6 : at + 6 + n])))
        at += 6 + n
    if at != len(data):
        raise OSError('file.list: %d bytes after the last entry' % (len(data) - at))
    return out


def parse_slot(data):
    """Host copy of xyf::state::parse_slot: (seq, fields) or None; fields are the slot's text values and seq as
    text (native_json.parse_state_slot)."""
    if len(data) > 4096:
        return None
    root = parse_state_slot(bytes(data))
    if root is None:
        return None
    fields = {k: str(v) for k, v in root.items() if k not in ('schema', 'schema_version', 'crc32')}
    return root['seq'], fields


def current_state(slot_bytes):
    """Newest valid slot from {path: bytes or None}: (path, seq, fields) or None."""
    best = None
    for path, data in slot_bytes.items():
        parsed = parse_slot(data) if data else None
        if parsed and (best is None or parsed[0] > best[1]):
            best = (path, parsed[0], parsed[1])
    return best


T0 = time.monotonic()
BUSY_S = 3.0  # connect: a port another program holds this long without a break is reported, never waited out


class PortBusy(SystemExit):
    """connect(): the OP-XY's serial port is held by another program (its open refused: EBUSY on macOS and Linux,
    access denied on Windows). The device itself is fine: no power cycle helps; the other program has to let go."""


def port_busy(error):
    """Whether an open's OSError means another program holds the port."""
    if isinstance(error, PermissionError) or getattr(error, 'errno', None) in (errno.EBUSY, errno.EACCES, errno.EPERM):
        return True
    text = str(error).lower()
    return 'busy' in text or 'access is denied' in text or 'permissionerror' in text


def port_holders(port, run=subprocess.run):
    """[(name, pid)] of the other processes that have port open, as lsof tells (macOS, Linux); [] when it cannot."""
    if sys.platform == 'win32' or port.startswith('sim:'):
        return []
    try:
        listed = run(['lsof', '-F', 'pc', port], capture_output=True, text=True, timeout=3)
    except (OSError, subprocess.SubprocessError):
        return []
    holders, pid = [], None
    for line in listed.stdout.splitlines():
        if line.startswith('p') and line[1:].isdigit():
            pid = int(line[1:])
        elif line.startswith('c') and pid is not None and pid != os.getpid():
            holders.append((line[1:], pid))
            pid = None
    return holders


def busy_text(port, holders):
    """What to tell the user when another program holds the OP-XY's port: who, when the system can tell, and how to
    free it (no power cycle: the device is fine)."""
    who = ', '.join('%s (PID %d)' % holder for holder in holders) or 'another program'
    return (
        "the OP-XY's serial port %s is in use by %s: click Disconnect in the XY Forever page or close it (or the other "
        'tool using the port), then run this again' % (port, who)
    )


def log(message):
    """Timestamped progress on stderr (device-test evidence: when the port appeared, what was sent)."""
    sys.stderr.write('[%7.2f s] %s\n' % (time.monotonic() - T0, message))
    sys.stderr.flush()


def connect(timeout, hello_every=0.1, hello_window=8.0, log=log, waiting=None):
    """Waits for a /dev/cu.usbmodem* port and sends HELLO every hello_every seconds on the same open
    port (the device answers only during its ~6 s service window). After a restart the menu answers about 0.2 s after
    its port appears and drops the HELLOs before that, so a short interval is the wait: 0.5 s cost about 0.35 s per
    reconnect on the device; a late extra reply has an old seq and is dropped. Every failed port is closed; the
    whole wait never exceeds timeout. The device lock first (clients/python/src/xy_forever/device_lock.py; not for the simulator).
    log: its progress lines (stderr); waiting(): called on each look at which no port is there or a port does not
    answer HELLO (the OP-XY is off or in its OS: the XY Forever menu is not running), until it returns True."""
    deadline = time.monotonic() + (min(timeout, bounds.SIM_CONNECT_S) if SIM else timeout)
    if not SIM:
        device_lock.hold(timeout)
    seen, busy_since = None, None

    def wait_once():
        nonlocal waiting
        if waiting and waiting():
            waiting = None

    while time.monotonic() < deadline:
        port = find_port()
        if port != seen:
            log('port %s' % (port or 'gone'))
            seen = port
        if not port:
            wait_once()
            pause(0.1)
            continue
        try:
            transport = open_port(port)
        except OSError as error:
            log('open %s failed: %s' % (port, error))
            if not port_busy(error):
                busy_since = None
            elif busy_since is None:
                busy_since = time.monotonic()
            elif time.monotonic() - busy_since >= BUSY_S or time.monotonic() + 0.3 >= deadline:
                raise PortBusy(busy_text(port, port_holders(port))) from None
            pause(0.3)
            continue
        busy_since = None
        dev, sent, received = Device(transport), 0, 0
        window = min(deadline, time.monotonic() + hello_window)
        try:
            while time.monotonic() < window:
                dev.seq = (dev.seq + 1) & 0xFF
                transport.write(P.encode(P.HELLO, dev.seq, b''))
                sent += 1
                until = time.monotonic() + hello_every
                while time.monotonic() < until:
                    data = transport.read(0.05)
                    received += len(data)
                    for k, _, body in dev.parser.feed(data):
                        if k == P.HELLO | P.REPLY and len(body) >= 4:
                            code = struct.unpack_from('<I', body)[0]
                            log('HELLO reply after %d sent, %d bytes received' % (sent, received))
                            if code == 0:
                                text = body[4:].decode('ascii', 'replace')
                                dev.hello_info = P.Hello(text)
                                return dev, port, text
        except (OSError, TimeoutError) as error:
            log('%s: %s' % (port, error))
        log('no HELLO reply on %s: %d sent, %d bytes received' % (port, sent, received))
        try:
            transport.close()
        except OSError:
            pass
        wait_once()  # closed first: waiting may end the wait (xyf's GaveUp)
        pause(0.3)
    raise SystemExit(
        'XY Forever USB service not found within %g s (USB attached; to reach the menu, %s)'
        % (timeout, POWER_ON_WITH_PLAY)
    )


def pause(seconds):
    """The host waits on the device: on the simulator its clock moves on instead (transport.sim_pause); a simulator
    that is not there ends the command, as no port would."""
    if SIM:
        try:
            transport.sim_pause(SIM, seconds)
        except ConnectionRefusedError as error:
            raise SystemExit('%s: is the simulator running (mise run sim)? --sim %s' % (error, SIM)) from error
    else:
        time.sleep(seconds)
