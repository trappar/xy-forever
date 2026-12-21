#!/usr/bin/env python3
"""Device pass: the regression that proves an XY Forever build on the OP-XY.

Every device command goes through xyf_host.py's own main() (imported), with its
checks, confirmation flags and dry-run defaults. The OS is never booted: this
script refuses `continue` without --dry-run, `reboot --to os` and `uninstall`.

Stages, in order. The first FAIL stops its stage; every later step is SKIP
(SAFETY.md: stop at the first unexpected result). The end stage always runs.
  check    always: HELLO + STATUS within --wait s. No answer: one `NEED:` line,
           exit 3, no session folder, nothing sent but HELLO. (keepalive.sh
           processes already running are stopped first: they share the port.) HELLO
           confirm=1 (#65): FAIL, CONFIRM_ON.
  session  always: hold on.
  read     default: status; state slots; the default entry's package metadata; ls firmware/
           lists the default and ls /yaffs2/xy-forever lists firmware; 8 ranged
           reads of its os.ldr (compared with the local stock os.ldr when the manifest
           names it); screenshot; peek of the reboot marker (held bit set).
  install  --install BUILD_DIR: `install --yes-install` (xyf_host's build checks;
           the device verifies the partition), REBOOT, fresh boot back home.
  protocol default (after install, before any restart): one port per step. HELLO text
           recorded; a pre-v1 device (no cmds) gets SKIP "pre-v1 device" for every step,
           nothing sent but HELLO. v1: proto 1.x and the HELLO round trip; after
           --install, build=/mode/cmds equal the installed build's manifest and its spec
           bitmap; error model with requests that change nothing (an unknown type:
           unsupported; file.write_staged outside /yaffs2/xy-forever/ with a 16 B staging
           that is never complete: refused, the path stays absent, stage.end discards
           it; the same request one byte short: bad_request; CONTINUE mode 2: link, then
           STATUS); throughput of 1 KiB ranged reads of the default os.ldr and of 1 KiB
           stage.data into an announced-but-never-complete staging (discarded by
           stage.end). No reply above HELLO's read= limit unless --big-replies (whole-file
           reads of 1-4 KiB, 4 KiB stage.data; Test 038: a 4 KiB reply hung B). Every
           request passes Wire, which refuses anything that could write or leave home.
  boot     default: `continue --dry-run` and back with a new result; REBOOT to the
           menu and back; keys m1, knob 1 to the first row, then one row on (#187: the content row; the
           screen must change and show the content row selected, the first row not; never m4).
  writes   default: put-file /yaffs2/xy-forever/log/device-pass.txt (2,500 B,
           overwritten each pass) and log/device-pass-2.txt (1,000 B) back to back,
           ranged read-back of both (one read-write window); no write for ~10 s:
           STATUS shows B closed it (op 9: it was open; the menu log's own writes, #356,
           may open and close more) and fetched the
           catalog; put-file firmware/xyf-pass-scratch/manifest.json (a scratch entry with
           no os.ldr, its name new each pass) and, once the window closed, the menu's
           catalog (PEEK of B's copy) shows that name, no restart; startup --prepare to another
           entry and back to the starting default; rm the scratch entry (manifest.json, then its
           folder: also the one build 163's pass left); file commands in a scratch
           folder /yaffs2/xy-forever/xyf-pass-files it creates and removes (a leftover's
           two files and the folder removed first, by name): mkdir, put a
           300,000 B and a 2,500 B file, ls shows both with their sizes, get both back
           identical, rm both, rmdir, ls shows the folder gone (put and get KiB/s); then
           the same folder again: mv a file into a subfolder, mv that subfolder (a whole
           folder), mv onto an existing name (state), rm all; then again: cp a 100,000 B
           file on the device, get both identical, cp onto an existing name (state), rm all;
           REBOOT; both files and the default checked again, the scratch entry absent. Around
           startup --prepare: before and after, all saved configuration records,
           the default, the library and home's rows (m1, knob 1 to the first row, screenshot: no
           orange mark of a pending change) must be as found.
  end      always once the device answered: status (a crash count left by a
           restart is cleared by a clean REBOOT), hold off, then scripts/device/keepalive.sh
           started on the session folder. No step anywhere turns a watchdog on: there is none.

Simulator (--sim HOST:PORT, docs/architecture/simulator.md "Simulator"): the same steps through
xyf-host --sim; steps the simulator does not host are SKIP with the reason (SIM_SKIPS).

End state: the XY Forever boot menu (home) with USB, hold off, crash count 0,
polled by keepalive.sh (a host stays attached). Not in the OS. Hold is off
because keepalive.sh gives up after 3 misses and SAFETY.md forbids hold with
no host; the v3 menu never times out once a host said HELLO.
Before any other device command: touch FOLDER/stop-keepalive (this script stops
running keepalives itself; one that will not stop is a NEED line, exit 3).

Evidence: ../private/xy-forever/sessions/<date>-device-pass-<n>/: one file per
step (every command, its stdout and stderr), artifacts, summary.json. A simulator run
(<date>-sim-pass-<n>) removes its folder when every step passed, unless --keep.
Exit codes: 0 nothing failed, 1 a step failed, 2 bad arguments or build, 3 NEED.
"""

import argparse
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import signal
import struct
import sys
import time
import traceback
import zlib
from datetime import UTC, datetime
from pathlib import Path

from PIL import Image

from scripts.device.device_pass_keepalive import Keepalive
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xy_forever.common import POWER_ON_WITH_PLAY
from xyf_dev import paths
from xyf_dev.build import xyf_build
from xyf_dev.host import census, config_records
from xyf_dev.host import xyf_host as host

ROOT = Path(__file__).resolve().parents[2]

EXIT_PASS, EXIT_FAIL, EXIT_USAGE, EXIT_NEED = 0, 1, 2, 3
NEED = 'NEED: %s; release it at the logo' % POWER_ON_WITH_PLAY
NO_ANSWER, ERROR, PORT_BUSY = 100, 101, 102  # command results: connect failed (no HELLO), exception, port held
NOT_FOUND = P.STATUS_NAMES.index('not_found')
SESSIONS = paths.SESSIONS
STOCK_OS_LDR = paths.STOCK_121 / 'os.ldr'

# Waits (s), sized to the known outcome time (OPERATING.md, usb_menu.hpp).
T_ANSWER = 5.0  # home answers HELLO within ~10 ms (session logs); xyf_host: 5 s per call
T_GONE = 5.0  # REBOOT: USB stops ~150 ms after the reply (home_reboot: 50 + 100 ms)
T_BACK = 15.0  # REBOOT -> service answers again in ~3.7 s (Test 040)
T_DRY = 20.0  # dry run: A mounts (up to ~5 s, 076), reads the default (0.5 s, 014), hand-off
# 0.4 s (090), then the reset drops USB
T_INSTALL = 120.0  # install ~14 s + verify 1.3 s (039); xyf_host's own bound is 900 s
T_KEEPALIVE = 10.0  # keepalive.sh's first status
MARKER, MARKER_MAGIC = 0x8BFFF000, 0x52465859  # usb_menu.hpp reboot marker ("YXFR")
MARKER_BITS = ((0x100, 'held'), (0x400, 'menu'))
PASS_FILE = '/yaffs2/xy-forever/log/device-pass.txt'
PASS_FILE2 = '/yaffs2/xy-forever/log/device-pass-2.txt'
SCRATCH_ID = 'xyf-pass-scratch'  # the library change (an entry without os.ldr)
SCRATCH_INFO = '/yaffs2/xy-forever/firmware/%s/manifest.json' % SCRATCH_ID
FILES_DIR = '/yaffs2/xy-forever/xyf-pass-files'  # the file commands' scratch folder (removed again)
FILES_LEAVES = ('big.bin', 'small.txt')  # the files it holds (an interrupted pass leaves them)
LIBRARY = '/yaffs2/xy-forever/firmware'  # never empty: the default entry is in it
CONTENT_SCRATCH = '/yaffs2/content/xyf-pass-scratch.txt'  # no official content has this name
# file.rename in the same scratch folder: a file renamed into a subfolder, then that subfolder
# renamed as a whole (left by an interrupted pass: these names, removed first, deepest first).
MOVE_LEFT = ('a.txt', 'sub/b.txt', 'sub2/b.txt', '--dir sub', '--dir sub2')
STATE = P.STATUS_NAMES.index('state')
COPY_LEFT = ('a.bin', 'b.bin')  # file.copy's source and target in FILES_DIR
COPY_BYTES = 100000
FILES_BIG = 300000  # a few hundred KB: the measured put and get
T_FILES = 240.0
SETTLE = 9.0  # B closes the write window 8 s after the last write (storage_server window_settle_ms) ...
T_WINDOW = 30.0  # ... then op 9 (yaffs checkpoint) and the catalog fetch: polled once a second
ALT_DEFAULTS = ('opxy-121', 'opxy-121-stock')
RANGES = 8
# The saved configuration (target/records/config.hpp) and what home shows. Screenshots (xyf_host screen_png: 480 x 216
# RGB, filter none) of #187's frame (target/ui/frame.cpp): home's rows are 23 px apart from y 49 (frame_rows_top_home):
# firmware, content, changes (only while the next boot changes something), settings. Knob 1 moves the selection,
# an outline from x 2 (a row's text starts at x 8): row i's probe is (2, 59 + 23 i). The content row is row 1.
HOME_ROWS, ROW_TOP, ROW_PITCH, SELECT_X, CONTENT_HOME_ROW = 4, 49, 23, 2, 1
HOME_BAND = (46, 166)  # the rows' pixels (up to five; not the header, not the bottom line), compared before and after
ACCENT = bytes((255, 154, 24))  # frame tone::accent (0xfcc3): the orange dots and the changes count
# Protocol stage (docs/PROTOCOL.md).
PRE_V1 = 'pre-v1 device'
HELLO_ROUNDS = 5
REFUSED_PATH = '/yaffs2/upgrade/device-pass-refused.txt'  # readable; 1.13: the stock updater's inbox is never written
TINY = bytes(range(16))  # refused step: staged, never complete
TOKEN = bytes((0xFF,)) * 32  # its confirmation token: no staging's SHA-256
SPEED_BYTES = 64 * 1024  # per throughput measurement ...
SPEED_BUDGET = 8.0  # ... or this many seconds, whichever comes first
T_SPEED = 20.0
BIG_CHUNK = 4096  # --big-replies: stage.data size (Test 034: a 4 KiB frame got no reply)

STAGES = (  # (stage, steps: (name, bound in s, what it does))
    ('check', (('check', None, 'HELLO + STATUS: the USB service answers at home (else NEED, exit 3)'),)),
    ('session', (('hold-on', T_ANSWER, 'hold on'),)),
    (
        'read',
        (
            ('status', T_ANSWER, 'STATUS: service version 4, role b'),
            ('read-state', T_ANSWER, 'whole reads of state-a.json/state-b.json: the default entry'),
            ('read-info', T_ANSWER, 'read default package metadata'),
            (
                'ls-library',
                T_ANSWER,
                'ls firmware/ lists the default entry, ls /yaffs2/xy-forever/ lists '
                'firmware (build 165 listed every folder empty)',
            ),
            ('read-ranges', T_ANSWER, '%d ranged reads (1 KiB) of firmware/<default>/os.ldr' % RANGES),
            ('screenshot', T_ANSWER, 'screenshot of home'),
            ('peek', T_ANSWER, 'peek 16 B at 0x%08x: reboot marker, held bit set' % MARKER),
        ),
    ),
    (
        'install',
        (
            ('install', T_INSTALL, 'install BUILD_DIR --yes-install: device verifies the partition'),
            ('install-restart', T_GONE + T_BACK, 'REBOOT --to menu; a fresh boot answers'),
        ),
    ),
    (
        'protocol',
        (
            (
                'hello',
                T_ANSWER,
                'HELLO text; pre-v1: every protocol step SKIP; v1: proto 1.x, %d HELLO round trips' % HELLO_ROUNDS,
            ),
            ('build', T_ANSWER, 'image=, version=, mode, cmds: those of the --install build (manifest, spec bitmap)'),
            ('unsupported', T_ANSWER, 'an unknown type (no command, not in cmds): unsupported'),
            (
                'refused',
                T_ANSWER,
                'stage 16 of 17 B; file.write_staged %s: refused, absent '
                'before and after; stage.end discards (state)' % REFUSED_PATH,
            ),
            ('bad-request', T_ANSWER, 'the same file.write_staged one byte short: bad_request'),
            ('continue-link', T_ANSWER, 'CONTINUE mode 2: link; STATUS still answers'),
            (
                'read-speed',
                T_SPEED,
                'ranged reads of firmware/<default>/os.ldr: 1 KiB, and HELLO read= '
                'if larger (%d KiB or %g s each); KiB/s' % (SPEED_BYTES >> 10, SPEED_BUDGET),
            ),
            (
                'stage-speed',
                T_SPEED,
                '1 KiB stage.data into a never-complete staging (%d KiB or %g s); '
                'stage.end discards it; KiB/s' % (SPEED_BYTES >> 10, SPEED_BUDGET),
            ),
        ),
    ),
    (
        'boot',
        (
            ('dry-run', T_DRY + T_BACK, 'continue --dry-run; back home with a new dry-run result'),
            ('restart', T_GONE + T_BACK, 'REBOOT --to menu; back home, crash restarts 0'),
            (
                'keys',
                T_ANSWER,
                'keys m1, knob 1 to the top, then 1 row on: screen stable, then changed, the content row selected and '
                'the first row not (never m4)',
            ),
        ),
    ),
    (
        'writes',
        (
            ('put-file', 2 * T_ANSWER, 'put-file %s (2,500 B) and %s (1,000 B) back to back' % (PASS_FILE, PASS_FILE2)),
            ('read-back', T_ANSWER, 'ranged read-back of both, identical'),  # startup --prepare: xyf_host waits 75 s
            (
                'window-closed',
                T_WINDOW,
                'no write for %g s: STATUS shows the window closed by B (op 9: it was '
                'open; the menu log may close its own too) and the catalog fetched' % SETTLE,
            ),
            (
                'library-change',
                T_ANSWER + T_WINDOW,
                'put-file %s (new name), window closed: the menu catalog (PEEK) shows it, no restart' % SCRATCH_INFO,
            ),
            (
                'prepare-alt',
                75.0,
                'startup --prepare to another usable entry, content installed (xyf_host reads the slots back)',
            ),
            ('prepare-back', 75.0, 'startup --prepare back to the starting default'),
            ('scratch-cleanup', 2 * T_ANSWER, 'rm %s and rm --dir its folder; ls firmware/: gone' % SCRATCH_INFO),
            (
                'file-commands',
                T_FILES,
                'in %s (created, removed): mkdir; put %d B and 2,500 B; ls sizes; get '
                'both identical; rm both; rmdir; ls: gone; put/get KiB/s' % (FILES_DIR, FILES_BIG),
            ),
            (
                'rename',
                T_FILES,
                'in %s (created, removed; build 169+): put a.txt (2,500 B); mv it to '
                'sub/b.txt; mv sub to sub2 (a whole folder with a file in it); ls; get '
                'sub2/b.txt identical; mv onto an existing name: state; rm all' % FILES_DIR,
            ),
            (
                'copy',
                T_FILES,
                'in %s (created, removed; build 170+): put a.bin (%d B); cp it to b.bin '
                '(on the device); get both identical; cp onto an existing name: state; rm all'
                % (FILES_DIR, COPY_BYTES),
            ),
            (
                'content-scratch',
                T_FILES,
                'put %s (2,500 B; build 168+: the content folder), get it '
                'identical, rm it; ls content/: gone' % CONTENT_SCRATCH,
            ),
            ('writes-restart', T_GONE + T_BACK, 'REBOOT --to menu'),
            ('after-restart', T_ANSWER, 'file and default unchanged on the fresh boot; no scratch entry'),
        ),
    ),
    (
        'end',
        (
            ('end-status', T_BACK + T_GONE + T_BACK, 'STATUS; a clean REBOOT if crash restarts > 0'),
            ('hold-off', T_ANSWER, 'hold off'),
            ('keepalive', T_KEEPALIVE, 'start scripts/device/keepalive.sh FOLDER; its first STATUS'),
        ),
    ),
)
DEFAULT_STAGES = ('read', 'protocol', 'boot', 'writes')
# Steps the device simulator does not host (--sim): SKIP with this reason.
SIM_SKIPS = {
    'keys': 'simulator: the menu screen and keys are not hosted',
    'keepalive': 'simulator: no keepalive.sh (the simulator keeps running without a host)',
}
SIM_NEED = 'NEED: start the simulator (uv run -m xyf_dev.sim), then rerun with --sim 127.0.0.1:7341,7342'
CONFIRM_ON = 'Switch off Settings > Ask before USB control on the device first'


def confirm_on(out):
    """Whether the HELLO in xyf_host's output ("connected PORT: TEXT") says confirm=1."""
    hello = re.search(r'^connected .*?: (\S+)$', out, re.M)
    return bool(hello) and P.Hello(hello.group(1)).keys.get('confirm') == '1'


def png_pixels(data):
    """xyf_host's screenshot PNG (8-bit RGB) -> rows of RGB bytes."""
    try:
        image = Image.open(io.BytesIO(data))
        image.load()
    except OSError, SyntaxError, ValueError:
        image = None
    if image is None or image.format != 'PNG' or image.mode != 'RGB':
        raise StepFail("the screenshot is not xyf_host's plain RGB PNG")
    raw, stride = image.tobytes(), 3 * image.width
    return [raw[y * stride : (y + 1) * stride] for y in range(image.height)]


def lit(rows, x, y):
    return rows[y][3 * x : 3 * x + 3] != b'\0\0\0'


def row_selected(rows, row):
    """Is home row `row` (0..4) the selected one (knob 1's outline at its left edge)?"""
    return lit(rows, SELECT_X, ROW_TOP + ROW_PITCH * row + 10)


def accent_pixels(rows, band):
    return sum(r[i : i + 3] == ACCENT for r in rows[band[0] : band[1]] for i in range(0, len(r), 3))


class StepFail(Exception):
    pass


def service_check(usb):
    """B's USB service, its result block version 4 or later (5: the build identity, 6: replies that could not get out,
    #314; a later version only uses words that were unused before, so the pass reads every one), else StepFail. A pass
    must be able to update a device running any newer build."""
    version = usb.get('version')
    if not isinstance(version, int) or version < 4 or usb.get('role') != 1:
        raise StepFail('unexpected service: version %s, role %s' % (version, usb.get('role')))


class StepSkip(Exception):
    """The step does not apply (a pre-v1 device): a SKIP row with this detail."""


class NoAnswer(Exception):
    """No XY Forever service answered HELLO (a protocol-stage port)."""


def refuse_os(argv, allow_boot=False):
    """No step may leave the device in the OS or remove XY Forever (allow_boot: scripts/device/test_entry.py's
    --boot, library.boot of its test entry)."""
    if argv[0] == 'continue' and '--dry-run' not in argv:
        raise ValueError('device_pass never boots the OS: continue needs --dry-run')
    if argv[0] == 'reboot' and 'os' in argv:
        raise ValueError('device_pass never boots the OS: reboot --to os')
    if argv[0] == 'uninstall':
        raise ValueError('device_pass never uninstalls')
    if argv[0] == 'boot' and not allow_boot:
        raise ValueError('device_pass never boots the OS: boot (library.boot)')


WRITE_AREA = '/yaffs2/xy-forever/'
CONTINUE_LINK = struct.pack('<I', 2)  # CONTINUE mode 2: not part of v1, answered `link`


class Wire:
    """Every protocol-stage request goes through call(), which refuses anything that could change
    the device: no install, uninstall, startup --prepare or dev command; FILE_WRITE only to a path
    outside the write area; CONTINUE only with mode 2; staging only as announced and never
    complete (stage.data stops one byte short, so stage.end can only discard it)."""

    def __init__(self, link, log):
        self.link, self.log = link, log
        self.announced, self.received = None, 0  # this port's staging

    def check(self, kind, payload, raw):
        name = ids.COMMANDS[kind]['name'] if kind in ids.COMMANDS else '0x%02x' % kind
        if raw or kind not in ids.COMMANDS:
            if not (raw and kind < P.REPLY and kind not in ids.COMMANDS and not payload):
                # empty: builds before 1.14 still act on 0x33 (diag.guard) and 0x60 (diag.hang) with a payload
                raise ValueError('device_pass sends a raw frame only for an unknown type, empty, not %s' % name)
        elif kind == P.PUT_DATA:
            if (
                self.announced is None
                or len(payload) < 5
                or struct.unpack_from('<I', payload)[0] + len(payload) - 4 >= self.announced
            ):
                raise ValueError('device_pass never completes a staging (stage.data)')
        elif kind == P.PUT_END:
            if self.announced is None or self.received >= self.announced:
                raise ValueError('device_pass sends stage.end only to discard its own incomplete staging')
        elif kind == P.FILE_WRITE:
            if payload.split(b'\0', 1)[0].decode('ascii', 'replace').startswith(WRITE_AREA):
                raise ValueError('device_pass never sends file.write_staged into %s' % WRITE_AREA)
        elif kind == P.CONTINUE:
            if payload != CONTINUE_LINK:
                raise ValueError('device_pass sends CONTINUE only with mode 2 (never boots the OS)')
        elif kind not in (P.HELLO, P.STATUS, P.READ_FILE, P.PUT_BEGIN):
            raise ValueError('device_pass protocol stage never sends %s' % name)
        return name

    def call(self, kind, payload=b'', timeout=None, raw=False):
        """(status, reply after the status). A missing reply or xyf_host's refusal is a StepFail."""
        name = self.check(kind, payload, raw)
        if timeout is None:
            timeout = ids.COMMANDS[kind]['timeout_ms'] / 1000.0 if kind in ids.COMMANDS else T_ANSWER
        start = time.monotonic()
        try:
            code, body = (self.link.raw if raw else self.link.call)(kind, payload, timeout)
        except host.Unsupported as error:
            raise StepFail('xyf_host refused %s: %s' % (name, error))
        except OSError as error:  # TimeoutError: no reply within timeout
            self.log.append(
                '> %s %d B: %s after %.1f ms\n' % (name, len(payload), error, (time.monotonic() - start) * 1000)
            )
            raise StepFail('%s: no reply within %g s (%s)' % (name, timeout, error))
        self.log.append(
            '> %s %d B -> %s, %d B, %.1f ms\n'
            % (name, len(payload), P.status_name(code), len(body), (time.monotonic() - start) * 1000)
        )
        if kind == P.PUT_BEGIN:
            self.announced, self.received = (struct.unpack_from('<I', payload)[0] if code == 0 else None), 0
        elif kind == P.PUT_DATA and code == 0 and len(body) >= 4:
            self.received = struct.unpack_from('<I', body)[0]
        elif kind == P.PUT_END:
            self.announced = None
        return code, body


class HostLink:
    """One open port for the protocol stage: xyf_host's Device, its checks and functions."""

    def __init__(self, dev):
        self.dev = dev

    def call(self, kind, payload, timeout):
        try:
            return self.dev.call(kind, payload, timeout)  # refuses types missing from HELLO cmds
        except TimeoutError:
            self.dev.parser.reset()  # a late reply is then dropped
            raise

    def raw(self, kind, payload, timeout):
        # The `unsupported` check must send a type the HELLO cmds bitmap does not list, which
        # host.Device.call rightly refuses. Same exchange with its bitmap check lifted for this
        # one request (Wire allows raw only for a type no command uses); xyf_host is unchanged.
        saved, self.dev.hello_info = self.dev.hello_info, None
        try:
            return self.call(kind, payload, timeout)
        finally:
            self.dev.hello_info = saved

    def close(self):
        with contextlib.suppress(OSError):
            self.dev.t.close()


class HostDevice:
    """The real device: xyf_host.main() in this process, output captured, every port closed."""

    def __init__(self):
        self.port = None

    def command(self, argv, timeout, install_timeout=None):
        out, err, opened = io.StringIO(), io.StringIO(), []
        saved = host.connect, host.INSTALL_TIMEOUT

        def connect(wait, *args, **kwargs):
            dev, port, text = saved[0](wait, *args, **kwargs)
            opened.append(dev.t)
            self.port = port
            return dev, port, text

        host.connect = connect
        host.INSTALL_TIMEOUT = install_timeout or host.INSTALL_TIMEOUT
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                code = host.main(['--timeout', '%g' % timeout] + list(argv))
        except host.device_client.PortBusy as error:  # another program holds the port: no power cycle helps
            code = PORT_BUSY
            err.write('%s\n' % error.code)
        except SystemExit as error:  # connect(): no service answered HELLO
            code = error.code if isinstance(error.code, int) else NO_ANSWER
            err.write('%s\n' % error.code)
        except Exception as error:  # no reply, port lost, refused build
            code = ERROR
            err.write('%s: %s\n' % (type(error).__name__, error))
        finally:
            host.connect, host.INSTALL_TIMEOUT = saved
            for transport in opened:
                with contextlib.suppress(OSError):
                    transport.close()
        return code or 0, out.getvalue(), err.getvalue()

    def open(self, timeout):
        """A port for the protocol stage: (link, HELLO text), via xyf_host.connect()."""
        err = io.StringIO()
        try:
            with contextlib.redirect_stderr(err):
                dev, port, text = host.connect(timeout)
        except SystemExit as error:
            raise NoAnswer('%s; %s' % (error.code, err.getvalue().strip().splitlines()[-1:]))
        dev.on_log = None
        self.port = port
        return HostLink(dev), text

    def port_gone(self, timeout):
        """True once the last port disappears (the device reset or left USB; on the simulator its
        endpoint stops listening)."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if host.device_client.SIM and not host.sim_listening(host.device_client.SIM):
                return True
            if not host.device_client.SIM and (not self.port or not os.path.exists(self.port)):
                return True
            host.pause(0.05)
        return False


def why(code, out, err):
    text = [line.strip() for line in (out + '\n' + err).replace('\r', '\n').splitlines() if line.strip()]
    if code == NO_ANSWER:
        tail = [line for line in text if 'HELLO' in line or 'not found' in line]
        return 'no answer (%s)' % (tail[-1] if tail else 'no port')[:120]
    if code == PORT_BUSY:
        return next((line for line in text if 'in use by' in line), 'the port is in use by another program')[:240]
    return ('%s (exit %d)' % (text[-1] if text else 'no output', code))[:160]


def parse_json(out):
    try:
        return json.loads(out[out.index('{') :])
    except ValueError:
        return None


def parse_info(data):
    fields = {}
    for line in data.decode('utf-8', 'replace').splitlines():
        if '=' in line and not line.lstrip().startswith('#'):
            key, value = line.split('=', 1)
            fields[key.strip()] = value.strip()
    return fields


def pass_file(name):
    lines = ['XY Forever device pass %s line %03d' % (name, i) for i in range(70)]
    return ('\n'.join(lines) + '\n').encode('ascii')[:2499] + b'\n'


class Pass:
    allow_boot = False  # refuse_os: never library.boot (test_entry.py sets it)

    def __init__(self, dev, opts, keepalive, sleep=None):
        # sleep: the host's pause on the device (on the simulator its clock moves on: xyf_host.pause)
        self.dev, self.opts, self.keepalive, self.sleep = dev, opts, keepalive, sleep or host.pause
        self.folder = None
        self.prefix = ''
        self.log = []
        self.pending = []  # (file name, text) written once the folder exists
        self.state = {}
        self.no_answer = False
        self.port_busy = None  # the host's line when another program held the port
        self.hello = None  # P.Hello of the protocol stage

    # -- helpers -----------------------------------------------------------------------------
    def host(self, argv, timeout, **limits):
        argv = [str(a) for a in argv]
        refuse_os(argv, self.allow_boot)
        start = time.monotonic()
        code, out, err = self.dev.command(argv, timeout, **limits)
        self.log.append(
            '$ uv run xyf-host --timeout %g %s\nexit %d after %.2f s\n--- stdout\n%s\n--- stderr\n%s\n'
            % (timeout, ' '.join(argv), code, time.monotonic() - start, out, err)
        )
        return code, out, err

    def busy(self, code, err):
        """A held port: what to tell the user (the host's own line), kept for the NEED line."""
        if code == PORT_BUSY:
            self.port_busy = next((line for line in err.splitlines() if 'in use by' in line), err.strip())

    def ok(self, argv, timeout=T_ANSWER, **limits):
        code, out, err = self.host(argv, timeout, **limits)
        if code:
            self.busy(code, err)
            if code == NO_ANSWER:
                self.no_answer = True
            detail = why(code, out, err)
            raise StepFail(detail if detail.startswith(argv[0]) else '%s: %s' % (argv[0], detail))
        return out

    def note(self, text):
        self.log.append('# %s\n' % text)

    def artifact(self, suffix):
        return (self.folder or Path('.')) / ('%s-%s' % (self.prefix, suffix))

    def status(self, timeout=T_ANSWER):
        decoded = parse_json(self.ok(['status'], timeout))
        usb = (decoded or {}).get('usb_service')
        if not usb:
            raise StepFail('status: no USB service block in the reply')
        return decoded, usb

    def gone(self, timeout, what):
        start = time.monotonic()
        if not self.dev.port_gone(timeout):
            raise StepFail('USB still up %g s after %s' % (timeout, what))
        return time.monotonic() - start

    def restart(self):
        self.ok(['reboot', '--yes-reboot', '--to', 'menu'])
        start = time.monotonic()
        self.gone(T_GONE, 'REBOOT')
        decoded, usb = self.status(T_BACK)
        if usb.get('crash_restarts'):
            raise StepFail('came back with crash restarts %s: a crash restart, not the REBOOT' % usb['crash_restarts'])
        return time.monotonic() - start, decoded, usb

    def read(self, path, name, *extra):
        out = self.artifact(name)
        code, text, err = self.host(['read', path, '--out', out] + list(extra), T_ANSWER)
        if code == NOT_FOUND:
            return None
        if code:
            self.busy(code, err)
            if code == NO_ANSWER:
                self.no_answer = True
            raise StepFail('read %s: %s' % (path, why(code, text, err)))
        return out.read_bytes()

    def slots(self, tag):
        found = {path: self.read(path, '-'.join(filter(None, (tag, Path(path).name)))) for path in host.SLOTS}
        best = host.current_state(found)
        if not best or not best[2].get('default'):
            raise StepFail(
                'no valid state slot with a default (%s)'
                % ', '.join(
                    '%s %s' % (Path(p).name, 'missing' if d is None else '%d B' % len(d)) for p, d in found.items()
                )
            )
        return best

    def key(self, name):
        out = self.ok(['key', name])
        if 'menu closed' in out:
            raise StepFail('key %s closed the menu: the device left home' % name)

    def shot(self, name):
        path = self.artifact(name)
        self.ok(['screenshot', '--out', path])
        data = path.read_bytes()
        if not data.startswith(b'\x89PNG'):
            raise StepFail('screenshot %s is not a PNG' % path.name)
        return data

    # -- what the menu shows (device: screenshots; simulator: its log, --sim-log) ----------------------------
    def sim_lines(self, marker):
        log = Path(self.opts.sim_log).read_text(errors='replace') if Path(self.opts.sim_log).exists() else ''
        return [line[line.find(marker) + len(marker) :] for line in log.splitlines() if marker in line]

    def to_home_top(self):
        """m1 (back: a page, or nothing on home), then knob 1 to the first row (it stops there). Never m4."""
        self.key('m1')
        for _ in range(HOME_ROWS):
            self.key('knob1-')

    def home_view(self, name):
        """m1, knob 1 to the first row (m4 is never sent here): what home shows. Device: its rows' pixels (band) and
        their orange pixels (accent: the dots, the changes count), the first row checked selected; simulator: its
        log's last home row line (label, pending); None in the simulator without --sim-log."""
        if self.opts.sim and not self.opts.sim_log:
            return None
        self.to_home_top()
        self.sleep(0.3)
        if self.opts.sim:
            lines = self.sim_lines('menu: home row: ')
            if not lines:
                raise StepFail('simulator log %s: no "menu: home row:" line' % self.opts.sim_log)
            line = re.sub(r' memory=[^;]*; note=[^;]*;', '', lines[-1])  # the Settings row, the save note
            label, _, rest = line.rpartition(' pending=')
            return dict(band=line, label=label, pending=rest.startswith('1'), right=None, shot=None)
        shot = self.shot(name)
        rows = png_pixels(shot)
        if not row_selected(rows, 0) or row_selected(rows, 1):
            raise StepFail('%s: the first row is not the selected one after m1, knob 1 back: not home' % name)
        band = b''.join(rows[HOME_BAND[0] : HOME_BAND[1]])
        return dict(band=band, accent=accent_pixels(rows, HOME_BAND), pending=None, shot=shot)

    def saved_state(self, tag):
        """What the menu compares (the saved configuration, the default, the library) and the first home row."""
        records = {
            name: self.read(config_records.ROOT + '/' + name, tag + '-' + name, '--all')
            for name in config_records.NAMES
        }
        return dict(
            records,
            default=self.slots(tag)[2]['default'],
            library=sorted(self.names(LIBRARY)),
            home=self.home_view(tag + '-home.png'),
        )

    def same_state(self, before, tag):
        after = self.saved_state(tag)
        changed = [k for k in (*config_records.NAMES, 'default', 'library') if after[k] != before[k]]
        if before['home'] is not None and after['home']['band'] != before['home']['band']:
            changed.append("home's rows (an orange mark: see %s-home.png)" % tag)
        if changed:
            raise StepFail('not as found: %s' % ', '.join(changed))
        return 'saved configuration, the default, the library%s as found' % (
            '' if before['home'] is None else " and home's rows"
        )

    # -- check and session -----------------------------------------------------------------------
    def step_check(self):
        if confirm_on(self.ok(['wait'], self.opts.wait)):  # HELLO only: nothing asks
            raise StepFail(CONFIRM_ON)
        decoded, usb = self.status(self.opts.wait)
        service_check(usb)
        self.state['check'] = usb
        return 'home answers; identity %s, crash restarts %s' % (usb.get('identity'), usb.get('crash_restarts'))

    def step_hold_on(self):
        self.ok(['hold', 'on'])
        return 'ok'

    # -- read ----------------------------------------------------------------------------------
    def step_status(self):
        decoded, usb = self.status()
        service_check(usb)
        return 'version %s, frames %s, reads %s, blocks %s' % (
            usb.get('version'),
            usb.get('frames'),
            usb.get('reads'),
            len(decoded.get('blocks', ())),
        )

    def step_read_state(self):
        path, seq, fields = self.slots(None)
        self.state['default'] = fields['default']
        return 'default %s (%s seq %d)' % (fields['default'], Path(path).name, seq)

    def read_metadata(self, folder, artifact, *extra, names=None):
        from scripts.device.device_pass_library import read_metadata

        return read_metadata(self, folder, artifact, extra, names, parse_info, StepFail)

    def step_read_info(self):
        folder = LIBRARY + '/' + self.state['default']
        info = self.read_metadata(folder, 'default')
        if not info.get('bytes', '').isdigit():
            raise StepFail('%s metadata has no image size' % folder)
        self.state['info'] = info
        return '%s: %s, %s B, crc32 %s' % (self.state['default'], info.get('name'), info['bytes'], info.get('crc32'))

    def step_ls_library(self):
        # folders known to be non-empty, so an empty listing (build 165) fails here, early.
        code, out, err = self.host(['ls', LIBRARY, '--json'], T_ANSWER)
        if code and 'does not answer' in out + err:
            raise StepSkip('the device has no file.list (before build 165)')
        names = self.names(LIBRARY)
        if self.state['default'] not in names:
            raise StepFail('ls %s: %d entries, no %s (the default)' % (LIBRARY, len(names), self.state['default']))
        top = self.names(LIBRARY.rsplit('/', 1)[0])
        if 'firmware' not in top:
            raise StepFail('ls /yaffs2/xy-forever: %d entries, no firmware' % len(top))
        return 'firmware/ lists %d entries with %s; /yaffs2/xy-forever lists %d with firmware' % (
            len(names),
            self.state['default'],
            len(top),
        )

    def step_read_ranges(self):
        path = '/yaffs2/xy-forever/firmware/%s/os.ldr' % self.state['default']
        size, crc = int(self.state['info']['bytes']), self.state['info'].get('crc32', '')
        local = STOCK_OS_LDR.read_bytes() if STOCK_OS_LDR.is_file() else b''
        same = len(local) == size and '%08x' % (zlib.crc32(local) & 0xFFFFFFFF) == crc
        got = b''
        for i in range(min(RANGES, -(-size // host.READ_RANGE))):
            offset = i * host.READ_RANGE
            data = self.read(path, 'range-%d.bin' % i, '--offset', offset)
            want = min(host.READ_RANGE, size - offset)
            if data is None or len(data) != want:
                raise StepFail('range at %d: %s B, expected %d' % (offset, 'no' if data is None else len(data), want))
            got += data
        if same and got != local[: len(got)]:
            raise StepFail('%d B differ from the local stock os.ldr' % len(got))
        return '%d B in %d ranges%s' % (
            len(got),
            -(-len(got) // host.READ_RANGE),
            ', identical to the local stock os.ldr' if same else ' (sizes only)',
        )

    def step_screenshot(self):
        self.shot('home.png')
        return 'saved %s' % self.artifact('home.png').name

    def step_peek(self):
        out = self.artifact('marker.bin')
        self.ok(['peek', '0x%08x' % MARKER, '16', '--out', out])
        magic, inverse, reason, crashes = struct.unpack('<4I', out.read_bytes())
        bits = [name for bit, name in MARKER_BITS if reason & bit]
        if magic != MARKER_MAGIC or inverse != ~MARKER_MAGIC & 0xFFFFFFFF:
            raise StepFail('no reboot marker (magic %08x)' % magic)
        if not reason & 0x100:
            raise StepFail('marker reason %#x has no held bit' % reason)
        return 'marker reason %#x (%s), crash restarts %d' % (reason, ', '.join(bits), crashes)

    # -- install -------------------------------------------------------------------------------
    def step_install(self):
        out = self.ok(['install', self.opts.install, '--yes-install'], install_timeout=T_INSTALL)
        m = re.search(r'install: (\w+), written (\d+), active partition (\d+), verified sectors (\d+)', out)
        if not m or m.group(1) != 'ok' or not int(m.group(4)):
            raise StepFail('install reply: %s' % (m.group(0) if m else 'none'))
        self.state['installed'] = self.opts.build_sha
        return 'written %s, partition %s, verified sectors %s, sha256 %s' % (
            m.group(2),
            m.group(3),
            m.group(4),
            self.opts.build_sha[:16],
        )

    def step_install_restart(self):
        back, _, usb = self.restart()
        if usb.get('put_size'):
            raise StepFail('the service still holds the staged image (put_size %s): no new boot' % usb['put_size'])
        return 'fresh boot home in %.1f s (runs the verified partition; no command reads the image)' % back

    # -- protocol ------------------------------------------------------------------------------
    @contextlib.contextmanager
    def wire(self):
        try:
            link, text = self.dev.open(T_ANSWER)
        except NoAnswer as error:
            self.no_answer = True
            raise StepFail('no answer (%s)' % str(error)[:120])
        self.note('connected: %s' % text)
        try:
            yield Wire(link, self.log), text
        finally:
            link.close()

    def v1(self):
        if self.hello is None or self.hello.pre_v1:
            raise StepSkip(PRE_V1)
        return self.hello

    def absent(self, wire, when):
        code, body = wire.call(P.READ_FILE, P.pack(READ_REQ, dict(path=REFUSED_PATH, offset=0, length=16)))
        if code == 0:
            raise StepFail('%s exists %s (%d B read)' % (REFUSED_PATH, when, len(body)))
        if code != NOT_FOUND:
            raise StepFail('read %s %s: %s, expected not_found' % (REFUSED_PATH, when, P.status_name(code)))

    def discard(self, wire):
        """stage.end on this port's incomplete staging: the device answers state and forgets it."""
        try:
            code, _ = wire.call(P.PUT_END)
        except StepFail as error:
            return str(error)
        return None if code == P.STATE else 'stage.end: %s, expected state (staging discarded)' % P.status_name(code)

    def step_hello(self):
        with self.wire() as (wire, text):
            self.hello = hello = P.Hello(text)
            proto = self.state['protocol'] = dict(hello=text, pre_v1=hello.pre_v1)
            installed = self.opts.build_image if self.state.get('installed') else None
            if hello.pre_v1:
                if installed:
                    raise StepFail('installed build %s speaks v1, but the HELLO is pre-v1: %s' % (installed, text))
                raise StepSkip('%s; HELLO %s' % (PRE_V1, text))
            if hello.major != '1':
                raise StepFail('protocol %s; this pass speaks 1.x (HELLO %s)' % (hello.proto, text))
            times = []
            for i in range(HELLO_ROUNDS):
                start = time.monotonic()
                code, body = wire.call(P.HELLO)
                times.append((time.monotonic() - start) * 1000)
                if code or body.decode('ascii', 'replace') != text:
                    raise StepFail('HELLO %d: %s, text %r differs' % (i + 1, P.status_name(code), body[:60]))
        times.sort()
        proto.update(
            proto=hello.proto,
            version=hello.keys.get('version'),
            image=hello.keys.get('image'),
            build=hello.keys.get('build'),
            mode=hello.keys.get('mode'),
            cmds=hello.keys.get('cmds'),
            read=hello.keys.get('read'),
            hello_ms=dict(median=round(times[len(times) // 2], 2), max=round(times[-1], 2), n=len(times)),
        )
        return '%s; HELLO round trip median %.1f ms, max %.1f ms; HELLO %s' % (
            hello.describe(),
            proto['hello_ms']['median'],
            proto['hello_ms']['max'],
            text,
        )

    def step_build(self):
        hello = self.v1()
        image, version, mode, cmds = (
            hello.keys.get('image'),
            hello.keys.get('version'),
            hello.keys.get('mode'),
            hello.cmds,
        )
        build = 'image %s, version %s' % (image, version)
        if not self.state.get('installed'):
            return '%s (%s), cmds %032x: recorded (no --install to compare)' % (build, mode, cmds)
        want_mode = self.opts.build_mode.split('-', 1)[-1]
        wrong = []
        if image != self.opts.build_image:
            wrong.append(
                'image=%s, expected %s: the installed build is not the one running' % (image, self.opts.build_image)
            )
        if version != self.opts.build_version:
            wrong.append('version=%s, expected %s' % (version, self.opts.build_version))
        if mode != want_mode:
            wrong.append('mode=%s, expected %s' % (mode, want_mode))
        if cmds != self.opts.build_cmds:
            wrong.append(
                'cmds %032x, expected %032x (spec bitmap for %s)' % (cmds, self.opts.build_cmds, self.opts.build_mode)
            )
        if wrong:
            raise StepFail('; '.join(wrong))
        return '%s (%s) is the installed build; cmds %032x = the spec bitmap for %s' % (
            build,
            mode,
            cmds,
            self.opts.build_mode,
        )

    def step_unsupported(self):
        hello = self.v1()
        kind = max(t for t in range(0x40, 0x60) if t not in ids.COMMANDS and not hello.cmds >> t & 1)
        with self.wire() as (wire, _):
            # raw: xyf_host refuses to send a type missing from cmds; this check must send one.
            code, _ = wire.call(kind, b'', T_ANSWER, raw=True)
        if code != ids.S_UNSUPPORTED:
            raise StepFail('unknown type 0x%02x: %s, expected unsupported' % (kind, P.status_name(code)))
        return 'type 0x%02x (no command, not in cmds): unsupported' % kind

    def step_refused(self):
        self.v1()
        with self.wire() as (wire, _):
            self.absent(wire, 'before the test')
            code, _ = wire.call(P.PUT_BEGIN, P.pack(BEGIN_REQ, dict(size=len(TINY) + 1, crc32=0, sha256=bytes(32))))
            if code:
                raise StepFail('stage.begin (%d B): %s' % (len(TINY) + 1, P.status_name(code)))
            failure = None
            try:
                code, body = wire.call(P.PUT_DATA, struct.pack('<I', 0) + TINY)
                if code:
                    raise StepFail('stage.data (%d B): %s' % (len(TINY), P.status_name(code)))
                # Incomplete staging and a token that matches nothing: even without the path
                # check the device would answer state and write nothing.
                code, body = wire.call(P.FILE_WRITE, P.pack(WRITE_REQ, dict(path=REFUSED_PATH, sha256=TOKEN)), T_ANSWER)
                written = struct.unpack_from('<I', body)[0] if len(body) >= 4 else 0
                if code != ids.S_REFUSED or written:
                    raise StepFail(
                        'file.write_staged %s: %s, written %d; expected refused, 0'
                        % (REFUSED_PATH, P.status_name(code), written)
                    )
            except StepFail as error:
                failure = error
            left = self.discard(wire)
            if failure or left:
                raise StepFail('; '.join(str(e) for e in (failure, left) if e))
            self.absent(wire, 'after the refused write')
        return 'file.write_staged %s: refused; absent before and after; %d of %d B staged, discarded (state)' % (
            REFUSED_PATH,
            len(TINY),
            len(TINY) + 1,
        )

    def step_bad_request(self):
        self.v1()
        # xyf_host has no function that sends a malformed request; Device.call sends this payload as is.
        payload = P.pack(WRITE_REQ, dict(path=REFUSED_PATH, sha256=TOKEN))[:-1]
        with self.wire() as (wire, _):
            code, _ = wire.call(P.FILE_WRITE, payload, T_ANSWER)
            if code != ids.S_BAD_REQUEST:
                raise StepFail('file.write_staged one byte short: %s, expected bad_request' % P.status_name(code))
            self.absent(wire, 'after the short request')
        return 'file.write_staged %d B (one short): bad_request; %s absent' % (len(payload), REFUSED_PATH)

    def step_continue_link(self):
        self.v1()
        with self.wire() as (wire, _):
            code, _ = wire.call(P.CONTINUE, CONTINUE_LINK)
            if code != ids.S_LINK:
                raise StepFail(
                    'CONTINUE mode 2: %s, expected link%s'
                    % (P.status_name(code), '; the menu may have closed' if code == 0 else '')
                )
            code, _ = wire.call(P.STATUS)
            if code:
                raise StepFail('STATUS after CONTINUE mode 2: %s' % P.status_name(code))
        return 'CONTINUE mode 2: link; STATUS still answers (menu kept)'

    def timed(self, send, total):
        """Calls send(done) -> bytes until total bytes or SPEED_BUDGET s: (bytes, seconds, KiB/s)."""
        done, start = 0, time.monotonic()
        while done < total and time.monotonic() - start < SPEED_BUDGET:
            done += send(done)
        seconds = time.monotonic() - start
        return done, seconds, round(done / 1024.0 / max(seconds, 1e-6), 1)

    def step_read_speed(self):
        hello = self.v1()
        if 'info' not in self.state:  # --stages without read
            self.step_read_state()
            self.step_read_info()
        path = '/yaffs2/xy-forever/firmware/%s/os.ldr' % self.state['default']
        size = int(self.state['info']['bytes'])
        limit = int(hello.keys['read']) if hello.keys.get('read', '').isdigit() else ids.MAX_READ
        if limit < 1:
            raise StepFail('HELLO read=%s: no read length allowed' % hello.keys.get('read'))
        speeds, parts = {}, []
        with self.wire() as (wire, _):
            for length in sorted({min(1024, limit), limit}):

                def read(at, length=length):
                    want = min(length, size - at)
                    code, body = wire.call(P.READ_FILE, P.pack(READ_REQ, dict(path=path, offset=at, length=length)))
                    if code or len(body) != want:
                        raise StepFail(
                            'file.read %d B at %d: %s, %d B (expected %d)'
                            % (length, at, P.status_name(code), len(body), want)
                        )
                    return want

                done, seconds, speeds[str(length)] = self.timed(read, min(SPEED_BYTES, size))
                parts.append(
                    '%d B ranges: %d KiB in %.2f s = %.1f KiB/s' % (length, done >> 10, seconds, speeds[str(length)])
                )
            if limit <= 1024:
                parts.append('read=%d: no larger range' % limit)
            parts.append(
                self.whole_read(wire, limit)
                if self.opts.big_replies
                else 'no reply above read=%d (--big-replies)' % limit
            )
        self.state['protocol']['read_kib_s'] = speeds
        return '; '.join(parts)

    def whole_read(self, wire, limit):
        """--big-replies: whole-file reads of PASS_FILE when it is above read= and at most max_data."""
        data, step = b'', min(1024, limit)
        while len(data) <= P.MAX_DATA:
            code, body = wire.call(P.READ_FILE, P.pack(READ_REQ, dict(path=PASS_FILE, offset=len(data), length=step)))
            if code == NOT_FOUND and not data:
                return 'whole-file read: not measured (%s not found)' % PASS_FILE
            if code:
                raise StepFail('read %s at %d: %s' % (PASS_FILE, len(data), P.status_name(code)))
            data += body
            if len(body) < step:
                break
        if not limit < len(data) <= P.MAX_DATA:
            return 'whole-file read: not measured (%s is %d B, not %d..%d)' % (
                PASS_FILE,
                len(data),
                limit + 1,
                P.MAX_DATA,
            )

        def whole(_):
            code, body = wire.call(P.READ_FILE, P.pack(READ_REQ, dict(path=PASS_FILE)))
            if code or body != data:
                raise StepFail(
                    'whole-file read of %d B: %s, %d B%s'
                    % (len(data), P.status_name(code), len(body), '' if code else ', differs')
                )
            return len(body)

        done, seconds, speed = self.timed(whole, 3 * len(data))
        self.state['protocol']['whole_read'] = dict(bytes=len(data), kib_s=speed)
        return 'whole-file reads of %d B (reply > read=): %d ok, %.1f KiB/s' % (len(data), done // len(data), speed)

    def step_stage_speed(self):
        self.v1()
        chunks = (host.PUT_CHUNK, BIG_CHUNK) if self.opts.big_replies else (host.PUT_CHUNK,)
        announced = SPEED_BYTES * len(chunks) + 1  # one byte more than is ever sent
        speeds, parts = {}, []
        with self.wire() as (wire, _):
            code, _ = wire.call(P.PUT_BEGIN, P.pack(BEGIN_REQ, dict(size=announced, crc32=0, sha256=bytes(32))))
            if code:
                raise StepFail('stage.begin (%d B): %s' % (announced, P.status_name(code)))
            failure, base = None, 0
            try:
                for chunk in chunks:

                    def put(done, chunk=chunk):
                        at = base + done
                        code, body = wire.call(P.PUT_DATA, struct.pack('<I', at) + filler(chunk))
                        got = struct.unpack_from('<I', body)[0] if code == 0 and len(body) >= 4 else None
                        if got != at + chunk:
                            raise StepFail(
                                'stage.data %d B at %d: %s, received %s' % (chunk, at, P.status_name(code), got)
                            )
                        return chunk

                    done, seconds, speeds[str(chunk)] = self.timed(put, SPEED_BYTES)
                    base += done
                    parts.append(
                        '%d B chunks: %d KiB in %.2f s = %.1f KiB/s' % (chunk, done >> 10, seconds, speeds[str(chunk)])
                    )
            except StepFail as error:
                failure = error
            left = self.discard(wire)
            if failure or left:
                raise StepFail('; '.join(str(e) for e in (failure, left) if e))
        if not self.opts.big_replies:
            parts.append('no %d B chunks (--big-replies)' % BIG_CHUNK)
        self.state['protocol']['stage_kib_s'] = speeds
        return '; '.join(parts + ['%d of %d B staged, discarded (state)' % (base, announced)])

    # -- boot ----------------------------------------------------------------------------------
    def step_dry_run(self):
        before, _ = self.status()
        self.ok(['continue', '--dry-run'])
        start = time.monotonic()
        self.gone(T_DRY, 'continue --dry-run')
        decoded, usb = self.status(T_BACK)
        back = time.monotonic() - start
        result = decoded.get('dry_run_file_boot')
        if not result:
            raise StepFail('no dry-run result after the restart')
        if result == before.get('dry_run_file_boot'):
            raise StepFail('dry-run result unchanged: stale block from an earlier dry run')
        if result.get('outcome') != 'file' or not result.get('committed'):
            raise StepFail(
                'dry run: outcome %s, load %s, admit %s, committed %s'
                % tuple(result.get(k) for k in ('outcome', 'load_reason', 'admit_reason', 'committed'))
            )
        if usb.get('crash_restarts'):
            raise StepFail('came back with crash restarts %s' % usb['crash_restarts'])
        return 'committed %s B, first answer %s ms, longest %s ms, home in %.1f s' % (
            result['committed'],
            result.get('first_answer_ms'),
            result.get('longest_answer_ms'),
            back,
        )

    def step_restart(self):
        return 'home in %.1f s' % self.restart()[0]

    def step_keys(self):
        # #187: knob 1 moves home's selection (firmware, content, ...); m1 is back, m4 (never sent) boots.
        self.to_home_top()
        first, second = self.shot('menu-a.png'), self.shot('menu-b.png')
        if first != second:
            raise StepFail('the screen changes by itself: key effects cannot be checked')
        self.key('knob1+')
        self.sleep(0.3)
        selected = self.shot('selected.png')
        if selected == second:
            raise StepFail('knob 1 did not change the screen')
        rows = png_pixels(selected)
        if (
            not row_selected(rows, CONTENT_HOME_ROW)
            or row_selected(rows, 0)
            or row_selected(rows, CONTENT_HOME_ROW + 1)
        ):
            raise StepFail('after knob 1 one row on, the content row is not the selected one (or another row is)')
        return 'knob 1 changed the screen: the content row selected'

    # -- writes --------------------------------------------------------------------------------
    def step_put_file(self):
        _, usb, server = self.window_status()
        self.state['window0'] = server
        data = pass_file(self.folder.name if self.folder else 'plan')
        second = data[:999] + b'\n'
        for name, remote, body in (('device-pass.txt', PASS_FILE, data), ('device-pass-2.txt', PASS_FILE2, second)):
            local = self.artifact(name)
            local.write_bytes(body)
            self.ok(['put-file', local, remote, '--yes-write'])
        self.state['pass_file'], self.state['pass_file2'] = data, second
        return '%d B to %s, %d B to %s' % (len(data), PASS_FILE, len(second), PASS_FILE2)

    def check_pass_file(self, name):
        n = 0
        for remote, key, local in ((PASS_FILE, 'pass_file', name), (PASS_FILE2, 'pass_file2', '2-' + name)):
            data = self.read(remote, local, '--all')
            if data != self.state[key]:
                raise StepFail(
                    'read-back of %s differs: %s B, expected %d'
                    % (remote, 'no' if data is None else len(data), len(self.state[key]))
                )
            n += len(data)
        return n

    def step_read_back(self):
        n = self.check_pass_file('read-back.txt')
        return '%d B in %d ranges, identical' % (n, -(-n // host.READ_RANGE))

    # B's own record of the write window (storage_server Result on B, STATUS "remote_read"):
    # b_window = op 9's answer when B closed it (1 none was open, 3 closed one, 0 failed), b_windows
    # = windows closed, b_catalogs = catalogs fetched after writes.
    def window_status(self):
        decoded, usb = self.status()
        server = (decoded or {}).get('remote_read') or {}
        if 'b_windows' not in server:
            raise StepFail('status: no file server block with the write-window fields (a build before 163?)')
        return decoded, usb, server

    def settled(self, before, what):
        """Waits SETTLE s without a write, then until B fetched the catalog; the STATUS fields."""
        self.sleep(SETTLE)
        for _ in range(int(T_WINDOW - SETTLE)):  # one STATUS a second
            _, usb, server = self.window_status()
            if server['b_catalogs'] > before['b_catalogs']:
                return usb, server
            self.sleep(1.0)
        raise StepFail(
            '%s: no catalog fetched %g s after the last write (b_window %s, b_windows %s): the write '
            'window may still be open' % (what, T_WINDOW, server.get('b_window'), server.get('b_windows'))
        )

    def step_window_closed(self):
        before = self.state['window0']
        usb, server = self.settled(before, 'window-closed')
        # The menu log (#356) writes menu.txt in a window of its own: a line it adds around the puts can
        # close one more, so the puts' window is one of those closed, not the only one.
        closed = server['b_windows'] - before['b_windows']
        if server['b_window'] != 3 or closed < 1:
            raise StepFail(
                'op 9 answered %s (3 = it closed the open window), windows closed %d (expected 1 or more: '
                "the two writes, and the menu log's own)" % (server['b_window'], closed)
            )
        self.state['window1'], self.state['crashes1'] = server, usb.get('crash_restarts')
        return "the writes' window closed by B (op 9 = 3; windows closed %d); catalog fetched (%d)" % (
            closed,
            server['b_catalogs'],
        )

    def menu_catalog(self, name):
        out = self.artifact(name)
        self.ok(['peek', '0x%08x' % census.CATALOG_ADDRESS, '2048', '--out', out])
        found = census.catalog(out.read_bytes())
        if not found:
            raise StepFail("peek: B's catalog buffer holds no valid catalog")
        return found

    def step_library_change(self):
        from scripts.device.device_pass_library import change

        return change(self, SCRATCH_INFO, SCRATCH_ID, StepFail)

    def step_prepare_alt(self):
        default = self.state['default0'] = self.slots('before')[2]['default']  # after-restart checks it
        # A listed entry with its content installed: without, startup --prepare starts a content switch; unlisted: fails.
        items = self.menu_catalog('alt-catalog.bin')['items']
        ready = [i['id'] for i in items if i['usable'] and not i['content_missing'] and i['id'] != default]
        alt = sorted(
            (i for i in ready if i == self.opts.alt_default or not self.opts.alt_default),
            key=lambda i: i not in ALT_DEFAULTS,
        )
        if not alt:
            raise StepSkip(
                'no entry but the default %s usable with its content installed%s; the menu lists: %s'
                % (
                    default,
                    ' (--alt-default %s)' % self.opts.alt_default if self.opts.alt_default else '',
                    ', '.join(
                        i['id']
                        + (' (content not installed)' if i['content_missing'] else '' if i['usable'] else ' (unusable)')
                        for i in items
                    ),
                )
            )
        self.state['saved0'] = self.saved_state('alt-before')  # as found again after prepare-back
        self.ok(['startup', alt[0], '--prepare'])
        self.state['alt'] = alt[0]
        return '%s -> %s (slots read back)' % (default, alt[0])

    def step_prepare_back(self):
        if 'alt' not in self.state:
            raise StepSkip('prepare-alt changed nothing')
        default, alt = self.state['default0'], self.state['alt']
        try:
            self.ok(['startup', default, '--prepare'])
        except StepFail as error:
            raise StepFail('%s; default may still be %s: uv run xyf-host startup %s --prepare' % (error, alt, default))
        return '%s -> %s (slots read back); %s' % (alt, default, self.same_state(self.state['saved0'], 'alt-after'))

    # The file commands (xyf_host ls / get / put / rm / mkdir).
    def ls(self, path):
        out = self.ok(['ls', path, '--json'])
        try:
            return json.loads(out[out.index('[') :])
        except ValueError:
            raise StepFail('ls %s: no JSON listing' % path)

    def names(self, path):
        """The names ls lists in path; a folder known to hold entries must not list empty."""
        return [e['name'] for e in self.ls(path)]

    def remove(self, *argv):
        """xyf_host rm ARGV: 'removed', or 'absent' (not_found)."""
        code, out, err = self.host(['rm'] + list(argv), T_ANSWER)
        if code not in (0, NOT_FOUND):
            raise StepFail('rm %s: %s' % (' '.join(argv), why(code, out, err)))
        return 'absent' if code else 'removed'

    def step_scratch_cleanup(self):
        folder = SCRATCH_INFO.rsplit('/', 1)[0]
        done = ['manifest.json %s' % self.remove(SCRATCH_INFO), 'folder %s' % self.remove('--dir', folder)]
        names = self.names(LIBRARY)
        if SCRATCH_ID in names:
            raise StepFail('firmware/ still lists %s' % SCRATCH_ID)
        default = self.state.get('default0') or self.state.get('default')
        if default and default not in names:  # no vacuous pass
            raise StepFail(
                'ls firmware/: %d entries, no %s (the default): the listing is wrong' % (len(names), default)
            )
        return '%s: %s; firmware/ lists %d entries, none %s' % (SCRATCH_ID, ', '.join(done), len(names), SCRATCH_ID)

    def step_file_commands(self):
        base, name = FILES_DIR.rsplit('/', 1)
        # Left by an interrupted pass: its two known names, then the folder (no listing needed:
        # build 165's listing was empty). not_found is fine for each.
        left = [self.remove('%s/%s' % (FILES_DIR, leaf)) for leaf in FILES_LEAVES] + [self.remove('--dir', FILES_DIR)]
        if 'firmware' not in self.names(base):  # no vacuous pass
            raise StepFail('ls %s lists no firmware: the listing is wrong' % base)
        self.ok(['mkdir', FILES_DIR])
        files = tuple(zip(FILES_LEAVES, (filler(FILES_BIG), pass_file('files'))))
        seconds = {}
        for leaf, data in files:
            local = self.artifact(leaf)
            local.write_bytes(data)
            start = time.monotonic()
            self.ok(['put', local, '%s/%s' % (FILES_DIR, leaf), '--no-verify'])
            seconds['put ' + leaf] = time.monotonic() - start
        listing = {e['name']: (e['type'], e['size']) for e in self.ls(FILES_DIR)}
        want = {leaf: ('file', len(data)) for leaf, data in files}
        if listing != want:
            raise StepFail('ls %s: %s, expected %s' % (FILES_DIR, listing, want))
        for leaf, data in files:
            local = self.artifact('got-' + leaf)
            start = time.monotonic()
            self.ok(['get', '%s/%s' % (FILES_DIR, leaf), local])
            seconds['get ' + leaf] = time.monotonic() - start
            if local.read_bytes() != data:
                raise StepFail('get %s/%s: differs from what was put' % (FILES_DIR, leaf))
        for leaf, _ in files:
            self.ok(['rm', '%s/%s' % (FILES_DIR, leaf)])
        self.ok(['rm', '--dir', FILES_DIR])
        after = self.names(base)
        if name in after or 'firmware' not in after:
            raise StepFail('ls %s after rmdir: %s' % (base, sorted(after)))
        speed = {k: round(FILES_BIG / 1024.0 / max(seconds[k + ' big.bin'], 1e-6), 1) for k in ('put', 'get')}
        self.state['file_kib_s'] = speed
        return ('leftover removed; ' if 'removed' in left else '') + (
            'mkdir; put %d B in %.1f s (%.1f KiB/s, stage + write + device CRC) and 2,500 B; ls sizes match; '
            'get both identical (%d B in %.1f s, %.1f KiB/s, checks included); rm both; rmdir; gone'
            % (FILES_BIG, seconds['put big.bin'], speed['put'], FILES_BIG, seconds['get big.bin'], speed['get'])
        )

    def step_rename(self):
        left = [
            self.remove(
                *(
                    ['--dir', '%s/%s' % (FILES_DIR, leaf[6:])]
                    if leaf.startswith('--dir ')
                    else ['%s/%s' % (FILES_DIR, leaf)]
                )
            )
            for leaf in MOVE_LEFT
        ]
        left.append(self.remove('--dir', FILES_DIR))
        data = pass_file('rename')
        local, got = self.artifact('rename.txt'), self.artifact('got-rename.txt')
        local.write_bytes(data)
        self.ok(['mkdir', FILES_DIR])
        self.ok(['mkdir', FILES_DIR + '/sub'])
        self.ok(['put', local, FILES_DIR + '/a.txt', '--no-verify'])
        seconds = []
        for source, target in (('a.txt', 'sub/b.txt'), ('sub', 'sub2')):
            start = time.monotonic()
            self.ok(['mv', '%s/%s' % (FILES_DIR, source), '%s/%s' % (FILES_DIR, target)])
            seconds.append(time.monotonic() - start)
        top = {e['name']: e['type'] for e in self.ls(FILES_DIR)}
        inner = {e['name']: (e['type'], e['size']) for e in self.ls(FILES_DIR + '/sub2')}
        if top != {'sub2': 'dir'} or inner != {'b.txt': ('file', len(data))}:
            raise StepFail(
                'after mv: ls %s %s, ls sub2 %s; expected sub2 holding b.txt (%d B)'
                % (FILES_DIR, top, inner, len(data))
            )
        self.ok(['get', FILES_DIR + '/sub2/b.txt', got])
        if got.read_bytes() != data:
            raise StepFail('get %s/sub2/b.txt: differs from what was put' % FILES_DIR)
        code, out, err = self.host(['mv', FILES_DIR + '/sub2/b.txt', FILES_DIR + '/sub2'], T_ANSWER)
        if code != STATE:
            raise StepFail('mv onto an existing name: %s, expected state' % why(code, out, err))
        self.ok(['rm', FILES_DIR + '/sub2/b.txt'])
        self.ok(['rm', '--dir', FILES_DIR + '/sub2'])
        self.ok(['rm', '--dir', FILES_DIR])
        if FILES_DIR.rsplit('/', 1)[1] in self.names(FILES_DIR.rsplit('/', 1)[0]):
            raise StepFail('ls after rm: %s still listed' % FILES_DIR)
        return ('leftover removed; ' if 'removed' in left else '') + (
            'mv a.txt sub/b.txt in %.2f s; mv sub sub2 (a folder with a file) in %.2f s; ls and get identical; '
            'mv onto an existing name: state; removed' % tuple(seconds)
        )

    def step_copy(self):
        left = [self.remove('%s/%s' % (FILES_DIR, leaf)) for leaf in COPY_LEFT]
        left.append(self.remove('--dir', FILES_DIR))
        data = (pass_file('copy') * (COPY_BYTES // 2500 + 1))[:COPY_BYTES]
        local = self.artifact('copy.bin')
        local.write_bytes(data)
        a, b = ['%s/%s' % (FILES_DIR, leaf) for leaf in COPY_LEFT]
        self.ok(['mkdir', FILES_DIR])
        self.ok(['put', local, a, '--no-verify'])
        start = time.monotonic()
        self.ok(['cp', a, b])
        seconds = time.monotonic() - start
        for path in (a, b):
            got = self.artifact('got-' + path.rsplit('/', 1)[1])
            self.ok(['get', path, got])
            if got.read_bytes() != data:
                raise StepFail('get %s: differs from what was put' % path)
        code, out, err = self.host(['cp', a, b], T_ANSWER)
        if code != STATE:
            raise StepFail('cp onto an existing name: %s, expected state' % why(code, out, err))
        self.ok(['rm', a])
        self.ok(['rm', b])
        self.ok(['rm', '--dir', FILES_DIR])
        if FILES_DIR.rsplit('/', 1)[1] in self.names(FILES_DIR.rsplit('/', 1)[0]):
            raise StepFail('ls after rm: %s still listed' % FILES_DIR)
        return ('leftover removed; ' if 'removed' in left else '') + (
            'cp %d B on the device in %.2f s (%.1f KiB/s); get both identical; cp onto an existing name: state; '
            'removed' % (COPY_BYTES, seconds, COPY_BYTES / 1024.0 / max(seconds, 1e-6))
        )

    def remove_tree(self, folder):
        for entry in self.ls(folder):
            path = '%s/%s' % (folder, entry['name'])
            if entry['type'] == 'dir':
                self.remove_tree(path)
            else:
                self.ok(['rm', path])
        self.ok(['rm', '--dir', folder])

    def step_content_scratch(self):
        base, name = CONTENT_SCRATCH.rsplit('/', 1)
        data = pass_file('content')
        local, got = self.artifact(name), self.artifact('got-' + name)
        local.write_bytes(data)
        self.ok(['put', local, CONTENT_SCRATCH, '--no-verify'])
        self.ok(['get', CONTENT_SCRATCH, got])
        if got.read_bytes() != data:
            raise StepFail('get %s: differs from what was put' % CONTENT_SCRATCH)
        self.ok(['rm', CONTENT_SCRATCH])
        if name in self.names(base):
            raise StepFail('ls %s still lists %s' % (base, name))
        return 'put %d B, get identical, rm; ls content/: gone' % len(data)

    def step_writes_restart(self):
        return 'home in %.1f s' % self.restart()[0]

    def step_after_restart(self):
        self.check_pass_file('after-restart.txt')
        default = self.slots('after')[2]['default']
        if default != self.state['default0']:
            raise StepFail('default is %s after the restart, expected %s' % (default, self.state['default0']))
        if SCRATCH_ID in [e['name'] for e in self.ls(SCRATCH_INFO.rsplit('/', 2)[0])]:
            raise StepFail('%s is back after the restart' % SCRATCH_ID)
        return 'file identical, default %s, no %s' % (default, SCRATCH_ID)

    # -- end -----------------------------------------------------------------------------------
    def step_end_status(self):
        _, usb = self.status(T_BACK)
        crashes = usb.get('crash_restarts')
        if not crashes:
            return 'home answers, crash restarts 0'
        return 'crash restarts %s cleared by a clean REBOOT (%.1f s)' % (crashes, self.restart()[0])

    def step_hold_off(self):
        self.ok(['hold', 'off'])
        return 'ok'

    def step_keepalive(self):
        pid = self.keepalive.start(self.folder)
        if pid is None:
            raise StepSkip('the enclosing device lease manages keepalive')
        self.note('keepalive.sh pid %d' % pid)
        self.state['keepalive_pid'] = pid
        reply = self.folder / 'keepalive.json'
        deadline = time.monotonic() + T_KEEPALIVE
        while time.monotonic() < deadline:
            if reply.is_file() and '"usb_service"' in reply.read_text(errors='replace'):
                return 'pid %d polls home; stop: touch FOLDER/stop-keepalive' % pid
            self.sleep(0.25)
        raise StepFail('keepalive.sh (pid %d) got no STATUS within %g s' % (pid, T_KEEPALIVE))

    # -- runner --------------------------------------------------------------------------------
    def run_step(self, index, stage, name):
        self.prefix, self.log, self.no_answer, self.port_busy = '%02d-%s' % (index, name), [], False, None
        start = time.monotonic()
        try:
            if self.opts.sim and name in SIM_SKIPS:
                raise StepSkip(SIM_SKIPS[name])
            detail, result = getattr(self, 'step_' + name.replace('-', '_'))(), 'PASS'
        except StepFail as error:
            detail, result = str(error), 'FAIL'
        except StepSkip as error:
            detail, result = str(error), 'SKIP'
        except Exception as error:  # a bug or a local file problem: still a FAIL row
            detail, result = '%s: %s' % (type(error).__name__, error), 'FAIL'
        seconds = time.monotonic() - start
        self.log.append('= %s %.2f s: %s\n' % (result, seconds, detail))
        self.pending.append((self.prefix + '.txt', ''.join(self.log)))
        self.flush()
        return dict(
            stage=stage, step=name, result=result, seconds=round(seconds, 2), detail=detail, file=self.prefix + '.txt'
        )

    def flush(self):
        if self.folder:
            for name, text in self.pending:
                (self.folder / name).write_text(text)
            self.pending = []


READ_REQ = ids.COMMANDS[P.READ_FILE]['request']
BEGIN_REQ = ids.COMMANDS[P.PUT_BEGIN]['request']
WRITE_REQ = ids.COMMANDS[P.FILE_WRITE]['request']


def filler(n):
    """Staged bytes without 0x58 ('X'), so no frame start can appear inside the data."""
    return bytes(i & 0x3F for i in range(n))


def build_identity(build_dir):
    """(image, release version, mode, cmds bitmap) the HELLO of this build must show: its manifest (image: the
    first 8 hex digits of its candidate's SHA-256), and the bitmap the spec gives for its mode (xyf_build.usb_switches,
    as --verify checks it)."""
    manifest = json.loads((Path(build_dir) / 'manifest.json').read_text())
    if manifest.get('schema') != xyf_build.MANIFEST_SCHEMA:
        raise ValueError(
            'manifest schema %r, this pass reads %d: rebuild it' % (manifest.get('schema'), xyf_build.MANIFEST_SCHEMA)
        )
    return (
        xyf_build.image_name(manifest['candidate_sha256']),
        manifest['version'],
        manifest['mode'],
        P.answered(xyf_build.usb_switches(manifest['mode'])),
    )


def selected_stages(opts):
    chosen = set(DEFAULT_STAGES if opts.stages is None else (s.strip() for s in opts.stages.split(',') if s.strip()))
    unknown = chosen - set(DEFAULT_STAGES)
    if unknown:
        raise ValueError('unknown stage(s) %s; choose from %s' % (', '.join(sorted(unknown)), ','.join(DEFAULT_STAGES)))
    if opts.install:
        chosen.add('install')
    return chosen | {'check', 'session', 'end'}


EVIDENCE = []  # this run's evidence folders: run_main writes error.txt into the last


def run_main(main):
    """A device script's __main__: SIGTERM ends the run as an error, and an error that stops the script after its
    evidence folder exists is written there too (error.txt), so no exit is silent (#50)."""
    signal.signal(signal.SIGTERM, lambda *_: sys.exit('stopped by SIGTERM'))
    try:
        return main()
    except BaseException as error:
        if EVIDENCE and not (isinstance(error, SystemExit) and isinstance(error.code, int)):
            with contextlib.suppress(OSError):
                (EVIDENCE[-1] / 'error.txt').write_text(traceback.format_exc())
        raise


def new_folder(root, kind='device-pass'):
    day = datetime.now().strftime('%Y-%m-%d')
    taken = [
        int(m.group(1))
        for p in root.glob('%s-%s-*' % (day, kind))
        if (m := re.fullmatch(r'.*-%s-(\d+)' % kind, p.name))
    ]
    folder = paths.private_output(root / ('%s-%s-%d' % (day, kind, max(taken, default=0) + 1)))
    folder.mkdir(parents=True, exist_ok=False)
    EVIDENCE.append(folder)
    return folder


def settle_folder(folder, sim, passed, keep):
    """A simulator run's evidence folder is removed when everything passed (unless keep); a
    real-device run always keeps its folder. Returns what the table's folder line shows."""
    if not sim or not passed or keep:
        return folder
    shutil.rmtree(folder)
    return '%s removed (simulator run, nothing failed; --keep keeps it)' % folder


def table(rows, folder):
    width = max(len('%s/%s' % (r['stage'], r['step'])) for r in rows)
    lines = ['%-*s  %-6s %7s  %s' % (width, 'step', 'result', 'seconds', 'detail')]
    lines += [
        '%-*s  %-6s %7.1f  %s' % (width, '%s/%s' % (r['stage'], r['step']), r['result'], r['seconds'], r['detail'])
        for r in rows
    ]
    lines.append('folder: %s' % folder)
    return '\n'.join(lines)


def print_plan(opts, chosen):
    print('Device pass plan: nothing is sent, nothing is written.')
    for stage, steps in STAGES:
        state = 'on' if stage in chosen else 'off'
        print('%s (%s)' % (stage, state))
        for name, bound, text in steps:
            bound = opts.wait if bound is None else bound
            print('  %-16s <= %5.0f s  %s' % (name, bound, text))
    if opts.install:
        print(
            'install build: %s (%s); %s'
            % (
                opts.install,
                opts.build_note,
                (
                    'its HELLO must show image=%s, version=%s, cmds %032x'
                    % (opts.build_image, opts.build_version, opts.build_cmds)
                ),
            )
        )
    if opts.big_replies and 'protocol' in chosen:
        print(
            '--big-replies: replies above HELLO read= and 4 KiB stage.data are sent (Test 038: a 4 KiB '
            'reply hung the device; a hang needs a power cycle)'
        )
    if opts.sim:
        print('simulator %s: SKIP %s' % (opts.sim, ', '.join(n for n in SIM_SKIPS)))
    print(
        'end state: home menu with USB, hold off, crash count 0, keepalive.sh polling '
        '(stop: touch FOLDER/stop-keepalive); never the OS.'
    )


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--plan', action='store_true', help='print the steps and exit; touches nothing')
    parser.add_argument('--stages', help='comma list of %s (default: all of them)' % ','.join(DEFAULT_STAGES))
    parser.add_argument('--install', metavar='BUILD_DIR', help='install this verified build (stage install)')
    parser.add_argument(
        '--big-replies',
        action='store_true',
        help='stage protocol: also whole-file reads of 1-4 KiB (replies above HELLO read=) and '
        '%d B stage.data chunks. CAN HANG THE DEVICE (Test 038: a 4 KiB reply hung it; '
        'a hang needs a power cycle, then later steps SKIP); off by default' % BIG_CHUNK,
    )
    parser.add_argument(
        '--alt-default',
        metavar='ID',
        help='entry for the startup --prepare round trip '
        '(default: another usable entry with its content installed, %s first)' % ' or '.join(ALT_DEFAULTS),
    )
    parser.add_argument(
        '--sim',
        metavar='HOST:PORT,CONTROL',
        help='run against the device simulator (xyf-host --sim); steps it does not host are SKIP',
    )
    parser.add_argument(
        '--sim-log',
        metavar='FILE',
        help="with --sim: the simulator's log (its stdout), where the "
        'menu state is read (the first home row the writes steps compare); without it those checks SKIP',
    )
    parser.add_argument(
        '--wait',
        type=float,
        default=T_ANSWER,
        help='seconds the check waits for the device (default %g; longer when started '
        'before asking the developer to power on)' % T_ANSWER,
    )
    parser.add_argument(
        '--keep',
        action='store_true',
        help='with --sim: keep the evidence folder when every step passed (removed otherwise; '
        'a real-device run always keeps it)',
    )
    return parser.parse_args(argv)


def main(argv=None, device=None, keepalive=None, sessions=None, sleep=None):
    opts = parse_args(argv)
    try:
        chosen = selected_stages(opts)
    except ValueError as error:
        print('device_pass: %s' % error, file=sys.stderr)
        return EXIT_USAGE
    opts.build_sha = opts.build_note = opts.build_image = opts.build_version = opts.build_mode = opts.build_cmds = None
    if opts.install:
        try:
            data, notes = host.load_build(opts.install)
            opts.build_image, opts.build_version, opts.build_mode, opts.build_cmds = build_identity(opts.install)
        except (ValueError, OSError, KeyError) as error:
            print('device_pass: install build refused: %s' % error, file=sys.stderr)
            return EXIT_USAGE
        opts.build_sha = hashlib.sha256(data).hexdigest()
        opts.build_note = '; '.join(notes[1:])
    if opts.sim:
        try:
            host.sim_address(opts.sim)
        except ValueError as error:
            print('device_pass: %s' % error, file=sys.stderr)
            return EXIT_USAGE
        host.device_client.SIM = opts.sim
    if opts.plan:
        print_plan(opts, chosen)
        return EXIT_PASS
    keepalive = keepalive or Keepalive()
    run = Pass(device or HostDevice(), opts, keepalive, sleep)
    stopped = [] if opts.sim else keepalive.stop_running()  # the simulator shares no port with them

    started = datetime.now(UTC)
    rows, index = [], 0
    index += 1
    check = run.run_step(index, 'check', 'check')
    if check['result'] == 'FAIL' and run.port_busy:  # another program holds the port: not a power cycle
        print('NEED: %s' % run.port_busy)
        return EXIT_NEED
    if check['result'] == 'FAIL' and run.no_answer:
        print(SIM_NEED if opts.sim else NEED)
        return EXIT_NEED
    run.folder = new_folder(Path(sessions or SESSIONS), 'sim-pass' if opts.sim else 'device-pass')
    run.flush()
    rows.append(check)
    failed = None if check['result'] == 'PASS' else 'check/check'
    for stage, steps in STAGES[1:-1]:
        for name, _, _ in steps:
            index += 1
            if stage not in chosen:
                rows.append(dict(stage=stage, step=name, result='SKIP', seconds=0.0, detail='not selected', file=None))
            elif failed:
                rows.append(
                    dict(
                        stage=stage,
                        step=name,
                        result='SKIP',
                        seconds=0.0,
                        detail='after FAIL of %s' % failed,
                        file=None,
                    )
                )
            else:
                print('[%s] %s/%s' % (time.strftime('%H:%M:%S'), stage, name), file=sys.stderr, flush=True)
                row = run.run_step(index, stage, name)
                rows.append(row)
                if row['result'] == 'FAIL':
                    failed = '%s/%s' % (stage, name)
    # End of session: always. No answer (or #65's question on): the rest is SKIP.
    lost = CONFIRM_ON if check['detail'] == CONFIRM_ON else None
    for name, _, _ in STAGES[-1][1]:
        index += 1
        if lost:
            rows.append(dict(stage='end', step=name, result='SKIP', seconds=0.0, detail=lost, file=None))
            continue
        print('[%s] end/%s' % (time.strftime('%H:%M:%S'), name), file=sys.stderr, flush=True)
        row = run.run_step(index, 'end', name)
        rows.append(row)
        if name == 'end-status' and row['result'] == 'FAIL':
            lost = run.port_busy or (
                'device not answering: if it stays so, ' + POWER_ON_WITH_PLAY
                if run.no_answer
                else 'after FAIL of end/end-status'
            )
    code = EXIT_FAIL if any(r['result'] == 'FAIL' for r in rows) else EXIT_PASS
    summary = dict(
        format='xyf-device-pass/1',
        folder=str(run.folder),
        argv=list(argv or sys.argv[1:]),
        started_utc=started.isoformat(),
        finished_utc=datetime.now(UTC).isoformat(),
        stages={stage: stage in chosen for stage, _ in STAGES},
        install_sha256=opts.build_sha,
        keepalives_stopped=stopped,
        keepalive_pid=run.state.get('keepalive_pid'),
        default_at_start=run.state.get('default'),
        protocol=run.state.get('protocol'),
        file_kib_s=run.state.get('file_kib_s'),
        steps=rows,
        exit_code=code,
        passed=sum(r['result'] == 'PASS' for r in rows),
        failed=sum(r['result'] == 'FAIL' for r in rows),
        skipped=sum(r['result'] == 'SKIP' for r in rows),
    )
    (run.folder / 'summary.json').write_text(json.dumps(summary, indent=1) + '\n')
    print(table(rows, settle_folder(run.folder, opts.sim, code == EXIT_PASS, opts.keep)))
    return code


if __name__ == '__main__':
    sys.exit(run_main(main))
