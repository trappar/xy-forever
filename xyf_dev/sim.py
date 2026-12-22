"""XY Forever device simulator: build, seed, run and control (docs/architecture/simulator.md, "Simulator").

The simulator runs the device's own C++ on the Mac: B's USB service and menu link, A's storage
server, both sides of the file boot and the peer session, cold_storage's yaffs session. Each
processor is a process; they talk through shared memory (host/sim/link.cpp). The board (host/sim/runtime.cpp)
injects faults, the link's included, and power-cycles. B's USB CDC endpoint is a TCP port on 127.0.0.1 that carries
the device's raw byte stream; it exists only while the service has USB on, so a restart drops
the connection and the port comes back as the device re-enumerates.

The simulator compiles target/ as the product does, with XYF_SIM: target/platform/hw.hpp holds the few hardware
primitives twice (device addresses through emulated memory, stock calls to the host shims in host/sim/stock.cpp, the
cycle counter, cache and stack pointer from the board), and a hosted source's device part is guarded
`defined(__bfin__) || defined(XYF_SIM)`. The stock 1.2.1 bootloader image (private) is loaded into each processor's
memory, so every CRC identity check runs against the real bytes.
"""

import atexit
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from xy_forever import bounds, usb_proto_ids
from xy_forever.common import sha256_hex
from xy_forever.startup_ready import wait_startup_ready
from xyf_dev import paths, procgroup

ROOT = Path(__file__).resolve().parents[1]
SIM = ROOT / 'sim'
CXX = '/usr/bin/clang++'
DEFAULT_PORT = 7341  # mise run sim: the USB endpoint
DEFAULT_CONTROL_PORT = 7342  # and the control port (each its own setting: never derived from the other)
STOCK_BOOTLOADER = paths.STOCK_121 / 'bootloader.ldr'
STOCK_OS = paths.STOCK_121 / 'os.ldr'
STATE = paths.SESSIONS / 'simulator'  # default storage folder, boot partition and build cache


def product_defines(version=None, mode='xyf-product', switches=None):
    """The product build's defines (xyf_build.py build()), the hello release version (another one: version)
    and mode, and optionally other usb build switches."""
    from xyf_dev.build import release, xyf_build

    if switches is None:
        switches = xyf_build.usb_switches(mode) | ({'XYF_A_STAGE'} if mode == xyf_build.FRAMES_MODE else set())
    switches = set(switches)
    flags = [
        '-DXYF_SIM=1',
        '-DXYF_STACK_END=%#xu' % xyf_build.WIDE_STACK_END,
        '-DXYF_CENSUS_BASE=%#xu' % (xyf_build.REPORTER - xyf_build.CENSUS_BYTES),
        '-DXYF_CENSUS_BYTES=%#xu' % xyf_build.CENSUS_BYTES,
        '-DXYF_VERSION="%s"' % (version or release.VERSION),
        '-DXYF_VERSION_CODE=%#xu' % release.code(version or release.VERSION),
        '-DXYF_BUILD_MODE="%s"' % mode[len('xyf-') :],
    ]
    flags += ['-D%s=1' % s for s in sorted(switches)]
    if mode == xyf_build.CRASH_TRIGGER_MODE:  # diag.crash; host/sim/key_ui.cpp halts B in place of the fault
        flags += xyf_build.CRASH_TRIGGER_DEFINES
    if mode == xyf_build.REHEARSAL_MODE:  # the uninstall rehearsal
        flags += xyf_build.REHEARSAL_DEFINES
    return flags


ZERO_RUN = 0x80000000  # a stock image record's bytes with this bit: that many zero bytes, none stored
ZERO_CHUNK = 4096


def stock_image(out):
    """The stock 1.2.1 bootloader's loaded memory as {u32 address, u32 bytes, bytes} records, its zeros (whole
    ZERO_CHUNK chunks) as {u32 address, u32 bytes | ZERO_RUN} records: a processor's fresh memory skips them."""
    from xyf_dev.build.build_formats import Firmware

    firmware = Firmware(STOCK_BOOTLOADER.read_bytes())
    spans = sorted((r.address, r.address + r.length) for r in firmware.records if r.length and not r.ignored)
    merged = []
    for lo, hi in spans:
        if merged and lo <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], hi)
        else:
            merged.append([lo, hi])
    with open(out, 'wb') as f:
        for lo, hi in merged:
            data, runs = firmware.read(lo, hi - lo), []  # runs: [zero, start, end] of data
            for at in range(0, len(data), ZERO_CHUNK):
                chunk = data[at : at + ZERO_CHUNK]
                zero = len(chunk) == ZERO_CHUNK and not any(chunk)
                if runs and runs[-1][0] == zero:
                    runs[-1][2] = at + len(chunk)
                else:
                    runs.append([zero, at, at + len(chunk)])
            for zero, start, end in runs:
                if zero:
                    f.write(struct.pack('<II', lo + start, (end - start) | ZERO_RUN))
                else:
                    f.write(struct.pack('<II', lo + start, end - start) + data[start:end])


def available():
    """None when the simulator can be built here, else why not."""
    if not Path(CXX).exists():
        return 'no %s' % CXX
    if not STOCK_BOOTLOADER.is_file():
        return 'private stock 1.2.1 bootloader absent (%s)' % STOCK_BOOTLOADER
    return None


# --pre-v1: what builds 153 and earlier answer to hello (the simulator takes it from XYF_SIM_HELLO)
PRE_V1_HELLO = 'XYF1;service=usb;role=b;proto=1;install=stock-88a06a7e'
# The variants `uv sync` builds (host/CMakeLists.txt): name -> product_defines() options. Another one (--version,
# --crash-trigger) is built on first use (build()).
VARIANTS = {
    'default': {},
    'uninstall-rehearsal': {'mode': 'xyf-uninstall-rehearsal'},
    'frames': {'mode': 'xyf-frames'},  # the lab build's USB commands (XYF_A_STAGE: #8's A staging rehearsal)
}


def build(**options):
    """The simulator binary for product_defines(**options): a variant `uv sync` built (VARIANTS), else one CMake
    builds into the repository's build/sim/ (host/sim/CMakeLists.txt; incremental, one folder per variant)."""
    import xyf_hosttest

    defines = product_defines(**options)
    for name, known in VARIANTS.items():
        if product_defines(**known) == defines:
            return xyf_hosttest.program('sim-' + name)
    key = json.dumps(options, sort_keys=True)
    folder = ROOT / 'build' / 'sim' / sha256_hex(key.encode())[:12]
    venv = Path(sys.executable).parent  # cmake and ninja: the native dependency group
    configure = [str(venv / 'cmake'), '-S', str(ROOT / 'host/sim'), '-B', str(folder), '-G', 'Ninja']
    configure += ['-DCMAKE_MAKE_PROGRAM=%s' % (venv / 'ninja'), '-DPython_EXECUTABLE=%s' % sys.executable]
    for argv in (configure + ['-DXYF_SIM_OPTIONS=' + key], [str(venv / 'cmake'), '--build', str(folder)]):
        result = procgroup.run(argv, capture_output=True, text=True, timeout=bounds.COMPILE_S)
        if result.returncode:
            raise RuntimeError('simulator build failed:\n%s' % (result.stdout + result.stderr)[-4000:])
    return folder / 'xyf_sim'


def stock_mem():
    """The stock image file (stock_image()) the simulator loads, rewritten when the private bootloader changes."""
    out = STATE / ('stock-zero-runs-%s.mem' % sha256_hex(STOCK_BOOTLOADER.read_bytes())[:16])
    if not out.is_file():
        out.parent.mkdir(parents=True, exist_ok=True)
        fd, partial = tempfile.mkstemp(prefix='.stock-', dir=out.parent)
        os.close(fd)
        stock_image(partial)
        os.replace(partial, out)  # whole, never half-written: parallel tests start simulators at once
    return out


def write_generated(out, write):
    """The simulator's generated include (host/sim/generate.py, at build time): gen/trace_expected.inc, the trace
    fixture. write(path, bytes) writes one file."""
    from xyf_dev.build.probe_report import report_only_fixture

    write(Path(out) / 'gen/trace_expected.inc', ','.join(str(b) for b in report_only_fixture()) + '\n')


def slot_text(default, seq):
    from xy_forever.native_json import state_slot

    return state_slot({'default': default}, seq)


def manifest_document(data, name, version):
    from xy_forever.xyf_entry import firmware_document

    return firmware_document(name, version, 'official', data)


def found_text(differs):
    """xy-forever/found.json as the first start writes it (whether OS 1.2.1's content differs from official)."""
    from xy_forever.native_json import FOUND_SCHEMA, record

    return record(FOUND_SCHEMA, {'differs': differs})


def settings_text(**fields):
    """settings.json with these fields (confirm=False: tests run unattended)."""
    from xy_forever.native_json import SETTINGS_SCHEMA, record

    return record(SETTINGS_SCHEMA, fields)


from .sim_fresh import STOCK_UPGRADE, seed_fresh  # noqa: E402,F401


def copy_seed(seeded, root, copy=shutil.copy2):
    """A test's own copy of a seed (seed()) at root: on macOS an APFS clone of the tree (clonefile: copy-on-write, no
    bytes copied), else each file by copy."""
    root = Path(root)
    root.parent.mkdir(parents=True, exist_ok=True)
    if sys.platform == 'darwin':
        import ctypes

        clonefile = ctypes.CDLL(None, use_errno=True).clonefile
        if clonefile(os.fsencode(seeded), os.fsencode(root), 0) == 0:
            return root
    shutil.copytree(seeded, root, copy_function=copy)
    return root


def seed(root, image=None, listed=True):
    """A typical library: opxy-121 (the default) and opxy-121-stock, both the stock 1.2.1
    os.ldr (a plain official image), and state-a.json naming the default; content/ with a stand-in
    op1_factory.json. listed: with OP-XY 1.2.1's content list, as after the menu's first start; without it each start
    makes it first (test_sim_startup.py: PreparedDisk). Returns root."""
    root = Path(root)
    if image is None and not root.exists():  # one made for all of this process's
        key = 'listed' if listed else 'plain'
        if key not in _seeds:
            folder = tempfile.mkdtemp(prefix='xyf-seed-')
            atexit.register(shutil.rmtree, folder, ignore_errors=True)
            _seeds[key] = _write_seed(Path(folder) / 'yaffs2', STOCK_OS.read_bytes(), listed)
        return copy_seed(_seeds[key], root)
    return _write_seed(root, STOCK_OS.read_bytes() if image is None else image, listed)


_seeds = {}  # seed()'s, by kind


def _write_seed(root, image, listed):
    base = root / 'xy-forever'
    for entry, name in (('opxy-121', 'OP-XY 1.2.1'), ('opxy-121-stock', 'OP-XY 1.2.1 (stock copy)')):
        folder = base / 'firmware' / entry
        folder.mkdir(parents=True, exist_ok=True)
        (folder / 'os.ldr').write_bytes(image)
        (folder / 'manifest.json').write_bytes(manifest_document(image, name, '1.2.1'))
    (base / 'log').mkdir(exist_ok=True)
    (base / 'recovery/checked').mkdir(parents=True, exist_ok=True)  # the menu's one stock check after an upgrade: done
    (base / 'state-a.json').write_bytes(slot_text('opxy-121', 1))
    (base / 'settings.json').write_bytes(settings_text(confirm=False))  # the Settings file: tests run unattended
    (root / 'firmware.version').write_text('1.2.1\n')
    content = root / 'content'  # the OS's content folder (writable), a stand-in catalog
    content.mkdir(exist_ok=True)
    catalog = b'{"xyf_sim": "stand-in op1_factory.json"}\n'
    (content / 'op1_factory.json').write_bytes(catalog)
    if listed:
        lines = '%s  op1_factory.json\n' % sha256_hex(catalog)
        official = base / 'content-official'
        official.mkdir(exist_ok=True)
        (official / 'op1_factory.json').write_bytes(catalog)
        for folder in (official, base / 'firmware/opxy-121'):
            (folder / 'content.sha256').write_text(lines)
        (base / 'firmware/opxy-121/firmware.version').write_text('1.2.1+0\n')
        (base / 'tmp').mkdir(exist_ok=True)
    return root


def otp_fields(keys=None, public_key_file=None):
    """Processor B's OTP for the simulator's ROM stand-in, from the private area (keys/
    opxy-update-keys.json, keys/opxy-tfw-public-key.json; xyf_dev/tfw_extract.py reads them):
    selectors 3/4 = the .tfw key of index 0 (16 bytes each), 5/6 = index 1, 9 = the vendor public
    key, as the stock wrappers read them. Bytes for --otp-stdin; None when a file is missing."""
    from .tfw_extract import ExtractError, key_records, public_key

    try:
        records, vendor = key_records(keys), public_key(public_key_file)
    except ExtractError:
        return None
    out = bytearray(bytes((9, 56)) + vendor)
    for at in range(0, len(records), 33):
        index, key = records[at], records[at + 1 : at + 33]
        if index <= 1:
            out += bytes((3 + 2 * index, 16)) + key[:16] + bytes((4 + 2 * index, 16)) + key[16:]
    return bytes(out)


DEADLINE_EXIT = 124  # xyf_sim's exit status at its deadline (host/sim/runtime.cpp exit_deadline)


# The work of the simulators stopped so far, for the test budgets (tests/conftest.py): the instructions of their
# processes and those processes' CPU time (macOS; a simulator that did not stop when asked is in neither).
WORK = {'instructions': 0, 'cpu_s': 0.0}


class DeadlinePassed(TimeoutError):
    """The simulator stopped on its own at its deadline (xyf_sim --deadline-s)."""


class NotListening(RuntimeError):
    """The simulator stopped before its endpoint listened."""


class Simulator:
    """One running simulator: start() it, talk to 127.0.0.1:port, control() its board."""

    def __init__(
        self,
        root,
        bootpart,
        port=None,
        binary=None,
        play=True,
        log=None,
        capacity=0x400000,
        otp=None,
        otp_initialized=False,
        otp_a=None,
        a_otp_initialized=False,
        ask=False,
        deadline_s=bounds.SIM_DEADLINE_S,
        faults=None,
        control_port=0,
    ):
        """otp: B's OTP fields for the ROM stand-in (otp_fields()); None: an OTP that answers nothing.
        Device time moves only under the simulator's control (host/sim/clock.cpp). otp_initialized starts B with both its ROM and the stock initialization
        guard already set, as after the stock bootloader's encrypted-image read. ask: the Ask before USB control question as on the device
        (Ask before USB control as settings.json says); False (tests that are not about it): the setting reads Off,
        so no serial request waits for an answer nobody gives. deadline_s: the board stops on its own that
        long after it started (None: never, interactive runs); default bounds.SIM_DEADLINE_S. faults: {name: value} armed before the power-on (control set)."""
        self.root, self.bootpart = Path(root), Path(bootpart)
        # B records retain their original framing; bit7 marks independent A selectors.
        a_records = bytearray()
        at = 0
        while otp_a and at < len(otp_a):
            selector, count = otp_a[at : at + 2]
            a_records += bytes((selector | 0x80, count)) + otp_a[at + 2 : at + 2 + count]
            at += 2 + count
        self.otp = (otp or b'') + a_records
        self.a_otp_initialized = a_otp_initialized
        self.otp_initialized = otp_initialized
        # port None: no port is picked here (parallel runs raced for picked ones). B's endpoint binds port 0 when USB
        # first comes on and keeps it (start() reads it from the board's status). control_port 0: the one
        # listen_control() gets. Two independent ports: a host names both (address).
        self.port = port
        self.control_port = control_port
        self.binary = Path(binary) if binary else build()
        self.play, self.log, self.capacity, self.ask = play, log, capacity, ask
        self.deadline_s = deadline_s
        self.process = None
        self.faults = dict(faults or {})

    @property
    def address(self):
        """The host's --sim value: the USB endpoint and the control port (transport.sim_address)."""
        return '127.0.0.1:%d,%d' % (self.port, self.control_port)

    def argv(self, control_fd=None):
        """control_fd: the control port's listening socket, made here and inherited (else xyf_sim binds it)."""
        return (
            [
                str(self.binary),
                '--root',
                str(self.root),
                '--bootpart',
                str(self.bootpart),
                '--stock',
                str(stock_mem()),
                '--port',
                str(self.port or 0),
            ]
            + (['--control-fd', str(control_fd)] if control_fd is not None else ['--control', str(self.control_port)])
            + ['--capacity', str(self.capacity)]
            + ([] if self.play else ['--plain'])
            + (['--otp-stdin'] if self.otp else [])
            + (['--otp-initialized'] if self.otp_initialized else [])
            + (['--a-otp-initialized'] if self.a_otp_initialized else [])
            + (['--ask'] if self.ask else [])
            + (['--deadline-s', '%g' % self.deadline_s] if self.deadline_s else [])
            + [w for name, value in self.faults.items() for w in ('--set', '%s=%d' % (name, value))]
        )

    def listen_control(self):
        """The control port's socket, listening before the simulator starts (control() never waits for it): port 0
        the first time (the system picks it), the same port after."""
        listener = socket.socket()
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            listener.bind(('127.0.0.1', self.control_port))
            listener.listen(8)
        except OSError:
            listener.close()
            raise
        self.control_port = listener.getsockname()[1]
        return listener

    def start(self, timeout=10.0, settle=True):
        """Starts the board; returns once B's USB endpoint listens and (settle) the device is at rest."""
        os.environ.setdefault('XYF_ASK_LIMIT_S', '30')  # a host here never waits on the question unbounded
        listener = self.listen_control()
        # Its own session: stop() ends its whole group (the board and both processors).
        try:
            self.process = procgroup.spawn(
                self.argv(listener.fileno()),
                stdin=subprocess.PIPE if self.otp else None,
                output=self.log and str(self.log),
                pass_fds=(listener.fileno(),),
            )
        finally:
            listener.close()  # the simulator's copy only: gone with it
        if self.otp:  # on a pipe: never on disk or the command line
            self.process.stdin.write(self.otp)
            self.process.stdin.close()
        self.wait_listening(timeout)
        if settle:
            self.settle()
        return self

    def control(self, line, timeout=5.0):
        """One control line on one kept connection (the board serves many lines per client), so a test
        polling status does not leave a closed socket per call (TIME_WAIT exhausts local ports). Any failure
        (a timeout too) closes the connection: a reply that comes late must never answer the next line. A board
        gone at its deadline raises DeadlinePassed."""
        try:
            if getattr(self, '_control', None) is None:
                self._control = socket.create_connection(('127.0.0.1', self.control_port), timeout=timeout)
                self._control_in = b''
            s = self._control
            s.settimeout(timeout)
            s.sendall(line.encode() + b'\n')
            while b'\n' not in self._control_in:
                chunk = s.recv(4096)
                if not chunk:
                    raise ConnectionResetError('control connection closed')
                self._control_in += chunk
            reply, self._control_in = self._control_in.split(b'\n', 1)
            return json.loads(reply.decode())
        except BaseException as e:
            self._close_control()
            if (
                isinstance(e, (ConnectionRefusedError, ConnectionResetError, BrokenPipeError))
                and self.deadline_passed()
            ):
                raise DeadlinePassed(
                    'simulator: stopped at its %g s deadline (--deadline-s; a test that needs '
                    'longer: it is not a simulator core test)' % self.deadline_s
                ) from e
            raise

    def deadline_passed(self, wait=2.0):
        """Whether the board ended at its deadline (exit 124): waits up to wait s for it to end."""
        if self.process is None:
            return False
        try:
            return self.process.wait(timeout=wait) == DEADLINE_EXIT
        except subprocess.TimeoutExpired:
            return False

    def _close_control(self):
        if getattr(self, '_control', None) is not None:
            self._control.close()
        self._control = None

    def status(self):
        return self.control('status')

    def set(self, name, value):
        reply = self.control('set %s %d' % (name, value))
        if not reply.get('ok'):
            raise ValueError('simulator: no fault %r' % name)

    def wait_storage(self, dev):
        """Allow the startup scan an idle turn between busy replies, inside the same host deadline."""

        def probe(remaining):
            start = time.monotonic()
            code = dev.call(usb_proto_ids.STORAGE_SPACE, struct.pack('<I', 1), timeout=remaining)[0]
            if code == usb_proto_ids.S_BUSY:
                # The recovery scan waits for an idle link. A stream of USB probes
                # can starve it, and sleeping on the host cannot move a resting board.
                left = remaining - (time.monotonic() - start)
                if left > 0:
                    self.advance(10, timeout=min(left, bounds.WAIT_S))
            return code

        wait_startup_ready(dev.hello_info.text, probe)

    def advance(self, ms, *, timeout=bounds.WAIT_S):
        """Moves device time ms ahead (both processors' cycle counters and the board's clock) in the simulator's own
        steps, the link kept alive as on the device; returns once the clock is there and both processors are idle."""
        if ms <= 0:
            return
        if not self.control('advance %d' % ms, timeout=timeout).get('ok'):
            raise ValueError('simulator: advance %r refused' % ms)

    def settle(self, limit_ms=2000):
        """Returns once the device is at rest, as a host that comes a moment later finds it: device time moves on
        until 10 ms pass with nothing done (at most limit_ms: a device that polls on its own never comes to rest),
        then until its clock stands still, nothing due (host/sim/clock.cpp)."""
        work = self.status()['work']
        for _ in range(limit_ms // 10):
            self.advance(10)
            work, before = self.status()['work'], work
            if work == before:
                break
        self.control('settle', timeout=bounds.WAIT_S)

    def reset(self, which):
        """Resets processor 'a' or 'b' alone (no handler runs, the other keeps running); after the
        board's reset delay its stock bootloader stand-in runs (status a_bootloader/b_bootloader)."""
        reply = self.control('reset %s' % which)
        if not reply.get('ok'):
            raise RuntimeError('simulator: %s' % reply.get('error'))

    def inject(self, cls, op, argument=0, argument2=0, body=b''):
        """Sends one raw stock request to processor A, as if from B but past B's checks (the
        board's own link end); returns its tag for injected()."""
        line = 'inject %x %x %x %x' % (cls, op, argument, argument2) + (' ' + body.hex() if body else '')
        reply = self.control(line)
        if not reply.get('ok'):
            raise RuntimeError('simulator: %s' % reply.get('error'))
        return reply['tag']

    def injected(self, tag):
        """A's answer to an injected request: {done, result (signed), error (errno), body (bytes)}."""
        return self.control('injected %d' % tag)

    def until(self, predicate, what='simulator state', limit_ms=60000):
        """predicate()'s value once true, the clock moved on between tries (advance 1 ms, doubling to 1 s): no
        host time waited. AssertionError past limit_ms of device time."""
        spent, step = 0, 1
        while True:
            value = predicate()
            if value:
                return value
            if spent >= limit_ms:
                raise AssertionError('%s not reached within %d ms of device time: %s' % (what, limit_ms, self.status()))
            self.advance(step)
            spent, step = spent + step, min(step * 2, 1000)

    def ask_a(self, cls, op, argument=0, argument2=0, body=b'', timeout=3.0):
        """inject() and wait for A's answer: (result, errno), or None if A did not answer within timeout s of
        device time."""
        tag = self.inject(cls, op, argument, argument2, body)
        try:
            reply = self.until(lambda: self.injected(tag)['done'] and self.injected(tag), "A's answer", timeout * 1000)
        except AssertionError:
            return None
        return reply['result'], reply['error']

    def wait_listening(self, timeout=10.0):
        """Until the USB endpoint accepts a connection (the service has USB on): timeout s of device time."""

        def listening():
            if self.process and self.process.poll() is not None:  # the board ended
                raise NotListening('simulator exited with %s' % self.process.returncode)
            status = self.status()
            if status.get('b') == 'crashed' and status.get('b_boots') == 1:  # the endpoint's bind failed, say
                raise NotListening('simulator: B crashed at its first boot')
            if status.get('listening'):
                self.port = status['port']  # port 0: the one B's endpoint got
            return status.get('listening')

        try:
            self.until(listening, 'the USB endpoint', timeout * 1000)
        except AssertionError as e:
            raise TimeoutError(str(e))

    def stop(self):
        if self.process:
            processors = None  # the instructions of every processor process of its life
            try:
                processors = self.control('quit', timeout=2.0).get('instructions')
                self.process.wait(timeout=5.0)
            except Exception:
                pass
            procgroup.kill_group(self.process, grace=1.0)  # whatever is left of its group: SIGKILL
            self._close_control()
            if processors and self.process.instructions:
                WORK['instructions'] += processors + self.process.instructions
                WORK['cpu_s'] += self.process.cpu_s
            self.process = None
            if self.port and self.control_port:
                from xy_forever import transport  # setup doctor imports sim before pyserial is installed

                transport.close_sim_control(self.address)

    def __enter__(self):
        return self.start()

    def __exit__(self, *_):
        self.stop()


def main(argv=None):
    """uv run -m xyf_dev.sim: the simulator in the foreground (xyf_dev/sim_main.py)."""
    from .sim_main import main as run

    return run(argv)


if __name__ == '__main__':
    procgroup.tie_to_parent()
    sys.exit(main())
