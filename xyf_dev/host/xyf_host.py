"""XY Forever host tool: talk to the XY Forever USB service (CDC serial).

Usage (macOS /dev/cu.usbmodem*):
  uv run xyf-host wait                         wait for the service, send HELLO (prints protocol and build)
  uv run xyf-host status                       protocol, version, image and decoded result blocks
  uv run xyf-host read /yaffs2/firmware.version [--out FILE]
  uv run xyf-host read /yaffs2/xy-forever/log/prod-069-b.bin --all --out FILE   (any size, 4 KiB ranges)
  uv run xyf-host install BUILD_DIR            DRY RUN: checks and prints the plan
  uv run xyf-host install BUILD_DIR --yes-install
  uv run xyf-host reboot --yes-reboot [--to service|os|menu]
  uv run xyf-host startup ID                   pick the startup firmware, as the menu's Firmware page does:
                                               saved; the next start switches to it (its content too)
  uv run xyf-host startup ID --prepare         pick it and get it ready now: its content is installed at once,
                                               still at the menu, so the next start boots straight in
  uv run xyf-host put-file LOCAL /yaffs2/xy-forever/PATH   DRY RUN: prints the plan
  uv run xyf-host put-file LOCAL /yaffs2/xy-forever/PATH --yes-write   processor a writes it
  uv run xyf-host ls /yaffs2/xy-forever [--json]   list a folder: type, size, name
  uv run xyf-host get /yaffs2/PATH LOCAL       copy a file to the computer (any size; size and ranges checked)
  uv run xyf-host put LOCAL /yaffs2/xy-forever/PATH   copy a file to the OP-XY (up to the staging limit,
                                               its SHA-256 checked, on the device from 1.32; --no-verify skips it)
  uv run xyf-host rm /yaffs2/PATH              delete a file (or an empty folder with --dir)
  uv run xyf-host mkdir /yaffs2/PATH           create a folder (its parent must exist)
  uv run xyf-host rmdir /yaffs2/PATH           remove an empty folder (as rm --dir)
  uv run xyf-host mv /yaffs2/xy-forever/a.txt /yaffs2/xy-forever/b.txt   move or rename
  uv run xyf-host cp -r /yaffs2/xy-forever/firmware/a /yaffs2/xy-forever/firmware/b   copy (-r: a folder)
  uv run xyf-host recovery [FILE] [--yes-write]   check stock recovery or supply a 1.2.1 .tfw or .ldr
  uv run xyf-host library-import FILE.tfw [--yes-write]   queue firmware for the next start
  uv run xyf-host library-add ID OS_LDR --name NAME --version VER [--content DIR]   DRY RUN: plan
  uv run xyf-host library-add ID OS_LDR --name NAME --version VER --content DIR --yes-write
                                               firmware/ID/{os.ldr,manifest.json}, from DIR (official
                                               content) content.sha256 + firmware.version (reboots between)
  uv run xyf-host library-remove ID --yes-write   remove library entry ID (library-gc: unused blobs)
  uv run xyf-host screenshot --out FILE.png    the display (read-only framebuffer view)
  uv run xyf-host packs list                   sound packs (packs install|remove ID --yes)
  uv run xyf-host content status               factory content against the private content manifests
  uv run xyf-host tfw-check /yaffs2/PATH       is a .tfw (or a cut) on the device official, and do the
                                               device's own OTP keys open it? JSON; writes nothing
  uv run xyf-host key NAME [--hold]            menu over USB: m1..m4 click1..click4 knob1-..knob4+ shift play stop
  uv run xyf-host continue                     leave the service, normal boot
  uv run xyf-host boot ID --yes-boot           boot library entry ID once (leaves XY Forever)
  uv run xyf-host continue --dry-run           the whole boot path without starting the OS, then back
  uv run xyf-host hold on|off                  stay in the service across reboots
  uv run xyf-host uninstall STOCK_OS_LDR       DRY RUN: only the exact stock 1.2.1 os.ldr
  uv run xyf-host uninstall STOCK_OS_LDR --yes-uninstall
  uv run xyf-host --sim 127.0.0.1:7341,7342 status   the device simulator instead of the USB port: its USB
                                               endpoint and control port, as it prints them
                                               (or XYF_SIM=127.0.0.1:7341,7342; same commands, same checks)

Safety (docs/SAFETY.md, binding): install refuses anything that
is not a verified XY Forever build (build manifest + verification passed,
candidate SHA match, LDR structure, cold descriptor), stages it with size, CRC
and SHA-256, and confirms the install with the same SHA-256 as a token. The
device then writes only through the stock commit-last A/B writer and reads the
partition back. Default is a dry run.

Protocol (docs/PROTOCOL.md): the HELLO reply's `cmds` lists the commands the device
answers; the tool refuses to send any other. A device without `cmds` (pre-v1, build
153 and earlier) is assumed to answer every 1.0 command.
"""

import argparse
import contextlib
import hashlib
import json
import re
import struct
import sys
import time
import zlib
from pathlib import Path

from xy_forever import depth, device_client, device_jobs, host_trust, host_write, menu_log, package_store, transport
from xy_forever import usb_proto as P
from xy_forever.device_client import (  # noqa: F401 (re-exported: scripts and tests use host.Device, host.connect, ...)
    COPY_RATE,
    INSTALL_TIMEOUT,
    PUT_CHUNK,
    READ_RANGE,
    SLOTS,
    Device,
    Unsupported,
    connect,
    current_state,
    find_port,
    log,
    open_port,
    parse_entries,
    parse_slot,
    pause,
    print_log,
    sim_listening,
)
from xy_forever.host_write import AREA_TEXT, in_write_area
from xy_forever.ldr import MAX_IMAGE, inspect_ldr  # noqa: F401
from xy_forever.transport import SerialPort, TcpPort, device_ports, sim_address  # noqa: F401
from xy_forever.xyf_entry import ID, ID_RULE
from xyf_dev.host import host_inventory, host_probe, host_read, library_add, pack_change, tfw_check_cli
from xyf_dev.host.host_install import (  # noqa: F401 (re-exported: scripts and tests use host.load_build, ...)
    DESCRIPTOR,
    IMAGE_CAPACITY,
    MIN_IMAGE,
    USB_MODES,
    load_build,
    load_stock,
)
from xyf_dev.host.host_screen import SCREEN_BYTES, SCREEN_H, SCREEN_STRIDE, SCREEN_W, screen_png  # noqa: F401

# put-file: under /yaffs2/xy-forever/, plain names only (the device re-checks).
WRITE_PATH_RE = re.compile(r'^/yaffs2/xy-forever(/[A-Za-z0-9._-]{1,64}){1,4}$')
# Key numbers (menu.hpp / key_ui.cpp): KPlay 51, KStop 52, -/+ 53/54, shift 55, track1 6.
# m1-m4 are track1-track4 (the buttons under the screen), click1-click4 the knob pushes (track5-track8), and
# knobN- / knobN+ turn knob N one row (diag.key 56..63: injected only).
KEYS = dict(
    minus=53,
    plus=54,
    play=51,
    stop=52,
    shift=55,
    **{'track%d' % (i + 1): 6 + i for i in range(8)},
    **{'m%d' % (i + 1): 6 + i for i in range(4)},
    **{'click%d' % (i + 1): 10 + i for i in range(4)},
    **{'knob%d%s' % (i + 1, d): 56 + 2 * i + (d == '+') for i in range(4) for d in '-+'},
)


TFW_CHECK_TIMEOUT = 60.0


def device_path(path):
    """An absolute device path under /yaffs2 or /fat32 (the device checks it again), or SystemExit."""
    if not any(path == root or path.startswith(root + '/') for root in ('/yaffs2', '/fat32')):
        raise SystemExit('refused: %r is not an absolute device path under /yaffs2 or /fat32' % path)
    return path


def split_path(path):
    parent, _, name = path.rstrip('/').rpartition('/')
    return parent or '/yaffs2', name


def sample_offsets(size):
    """get's second read: the first, the last and two middle READ_RANGE ranges of a file."""
    last = max(0, (size - 1) // READ_RANGE)
    return sorted({0, last, last // 3, 2 * last // 3})


def stage_progress(done, total):
    if done == total or done % 0x10000 < PUT_CHUNK:
        print('\rstaged %d/%d' % (done, total), end='', flush=True)


def progress_summary(events):
    """boot.install's progress events in one line: how many of each phase and the last of each."""
    if not events:
        return 'progress: no events'
    parts = []
    for phase, name in ((1, 'written'), (2, 'read back')):
        seen = [(done, total) for p, done, total in events if p == phase]
        if seen:
            parts.append('%s %d of %d sectors (%d events)' % (name, *seen[-1], len(seen)))
    return 'progress: ' + ', '.join(parts)


def sent_progress(done, total):
    if done == total or done % 0x10000 < PUT_CHUNK:
        print('\rsent %d/%d' % (done, total), end='\n' if done == total else '', flush=True)


def _connect(timeout, ports):
    dev, port, text = connect(timeout)
    if isinstance(getattr(dev, 't', None), TcpPort):
        ports.callback(dev.t.close)
    return dev, port, text


def put(dev, data, remote):
    """Write data to remote, streamed and renamed onto it (1.18, clients/python/src/xy_forever/host_write.py); 0 only when written and
    read back exactly."""
    return host_write.put(dev, data, remote, sent_progress)


def put_checked(dev, data, remote):
    """put's (status, hashed): hashed, its read-back gave the data's SHA-256 too (1.40, host_write.put_checked)."""
    return host_write.put_checked(dev, data, remote, sent_progress)


def main(argv=None):
    try:
        return run(argv)
    except Unsupported as error:
        print('refused: %s' % error)
        return P.ids.S_UNSUPPORTED
    except host_trust.NotAllowed as error:
        print(error)
        return error.status


@contextlib.contextmanager
def simulator_scope():
    """Restore the caller's target and clock after a nested CLI invocation, even on interruption."""
    previous = device_client.SIM
    try:
        yield
    finally:
        current, device_client.SIM = device_client.SIM, previous
        if current and current != previous:
            transport.close_sim_control(current)


def run(argv):
    with simulator_scope(), contextlib.ExitStack() as ports:
        return _run(argv, ports)


def _run(argv, ports):
    args = build_parser().parse_args(argv)
    if args.sim:
        sim_address(args.sim)
        device_client.SIM = args.sim
    try:
        return COMMANDS[args.command](args, Session(args.timeout, ports, args.command in WAIT_BUSY))
    except Stop as stop:
        return stop.code


def build_parser():
    """The command line: every subcommand, its arguments and help."""
    parser = argparse.ArgumentParser(
        prog='uv run xyf-host', description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument('--timeout', type=float, default=30.0)
    parser.add_argument(
        '--sim',
        metavar='HOST:PORT,CONTROL',
        help='talk to the device simulator (loopback TCP: its USB endpoint and control port, as it prints them) '
        'instead of the USB port; default: $XYF_SIM',
    )
    sub = parser.add_subparsers(dest='command', required=True)
    sub.add_parser('wait')
    sub.add_parser('status')
    rehearsal = sub.add_parser(
        'dev-a-rehearsal', help='RAM-only B-to-A transfer and admission (lab build: --xyf-frames); writes nothing'
    )
    rehearsal.add_argument('input', help='verified XY Forever build directory, or stock os.ldr with --uninstall')
    rehearsal.add_argument('--uninstall', action='store_true')
    rehearsal.add_argument('--deadline-ms', type=int, default=120000)
    host_read.configure(sub)
    host_probe.configure(sub)
    pack_change.configure(sub)
    inst = sub.add_parser('install')
    inst.add_argument('build')
    inst.add_argument('--yes-install', action='store_true')
    reboot = sub.add_parser('reboot')
    reboot.add_argument('--yes-reboot', action='store_true')
    reboot.add_argument(
        '--to',
        choices=('service', 'os', 'menu'),
        default='service',
        help='where the device goes (works from the service and from the menu)',
    )
    reboot.add_argument('--no-wait', action='store_true', help="end at the device's reply, before it restarts")
    bootp = sub.add_parser(
        'boot',
        help='boot library entry ID once; the startup firmware stays (leaves '
        'XY Forever: a power cycle with PLAY held comes back)',
    )
    bootp.add_argument('id')
    bootp.add_argument('--yes-boot', action='store_true')
    nextp = sub.add_parser(
        'startup',
        help="pick library entry ID as the startup firmware, as the menu's Firmware page does: saved; the next "
        'start switches to it, its content included',
    )
    nextp.add_argument('id')
    nextp.add_argument(
        '--prepare',
        action='store_true',
        help='pick it and get it ready now: its content is installed at once, still at the menu, so the next start '
        'boots straight in (mainly for device tests and replacing the firmware whose content is in place)',
    )
    putf = sub.add_parser(
        'put-file', help='write a file under /yaffs2/xy-forever/ (fresh boot; creates missing folders)'
    )
    putf.add_argument('local', type=Path)
    putf.add_argument('remote')
    putf.add_argument('--yes-write', action='store_true')
    host_inventory.configure(sub)
    getp = sub.add_parser('get', help='copy a device file to the computer (ranged reads; size and ranges checked)')
    getp.add_argument('remote')
    getp.add_argument('local', type=Path)
    putp = sub.add_parser('put', help='copy a file onto the OP-XY (streamed into tmp/, checked, renamed onto it)')
    putp.add_argument('local', type=Path)
    putp.add_argument('remote')
    putp.add_argument(
        '--no-verify',
        action='store_true',
        help="skip the stored file's SHA-256 check (hashed on the device from 1.32, else a read-back over USB; "
        'the device still compares the CRC-32 it reads back)',
    )
    rmp = sub.add_parser('rm', help='delete a device file (--dir: an empty folder)')
    rmp.add_argument('path')
    rmp.add_argument('--dir', action='store_true')
    mkd = sub.add_parser('mkdir', help='create a device folder (its parent must exist)')
    mkd.add_argument('path')
    sub.add_parser('rmdir', help='remove an empty device folder (as rm --dir)').add_argument('path')
    mvp = sub.add_parser(
        'mv',
        help='rename or move a device file or folder (both %s, on one storage; the target must not exist)' % AREA_TEXT,
    )
    mvp.add_argument('source')
    mvp.add_argument('target')
    cpp = sub.add_parser(
        'cp',
        help='copy a device file on the device (-r: a folder); the target must not exist and be %s' % AREA_TEXT,
    )
    cpp.add_argument('source')
    cpp.add_argument('target')
    cpp.add_argument('-r', dest='recursive', action='store_true', help='copy a folder and everything in it')
    shot = sub.add_parser('screenshot', help='save the display as PNG (read-only)')
    peek = sub.add_parser('peek', help='read stock DDR/L2/L1-data memory or SEC/core registers (read-only)')
    peek.add_argument('address', type=lambda s: int(s, 0))
    peek.add_argument('bytes', type=lambda s: int(s, 0))
    peek.add_argument('--out', type=Path, required=True)
    shot.add_argument('--out', type=Path, required=True)
    tfw_check_cli.configure(sub)
    library_add.configure(sub)
    sub.add_parser(
        'save-times',
        help='print the save-time log (/yaffs2/xy-forever/log/save-times.txt) as a '
        'table: one row per Save, USB build or content switch, milliseconds per part (read-only)',
    )
    mlog = sub.add_parser(
        'menu-log',
        help="the menu's log: this boot's lines from RAM (diag.menu_log; --follow: then new ones live), or "
        '--file: the lines kept on the OP-XY (%s) from earlier boots too' % menu_log.PATH,
    )
    mlog.add_argument('--follow', action='store_true', help='keep printing new lines (Ctrl-C ends)')
    mlog.add_argument('--for', dest='seconds', type=float, help='--follow for this many seconds, then end')
    mlog.add_argument('--file', action='store_true', help='print the file instead (what survives a power cycle)')
    cont = sub.add_parser('continue')
    cont.add_argument(
        '--dry-run', action='store_true', help='product build: run the whole boot path, then come back to the service'
    )
    keyp = sub.add_parser('key', help='menu over USB: press (and release) a key')
    keyp.add_argument(
        'name',
        help='m1..m4, click1..click4, knob1-..knob4+ (a turn), shift, play, stop, minus, plus, '
        'track1..track8, or a key number',
    )
    keyp.add_argument('--hold', action='store_true', help='press only (no release)')
    hold = sub.add_parser('hold', help='device stays in the service across reboots (until continue/power-off/unplug)')
    hold.add_argument('state', choices=('on', 'off'))
    uninst = sub.add_parser('uninstall')
    uninst.add_argument('stock_os_ldr')
    uninst.add_argument('--yes-uninstall', action='store_true')
    return parser


class Stop(Exception):
    """Ends a command with this exit code (the device answered a protocol this tool does not speak)."""

    def __init__(self, code):
        super().__init__(code)
        self.code = code


# The read-only and file commands send a request answered busy again until it is not (package_store.unless_busy,
# bounded), as the npm client and xyf do: busy is decided before a command runs (docs/protocol/rules.md), as while
# the OP-XY saves a startup pick at its quiet moment.
WAIT_BUSY = frozenset(
    ('status', 'read', 'ls', 'get', 'content', 'save-times', 'menu-log', 'screenshot', 'peek', 'tfw-check')
    + ('put', 'put-file', 'rm', 'mkdir', 'rmdir', 'mv', 'cp')
)


class Session:
    """A command's way to the device: it connects once its own checks pass, and reconnects after a reboot."""

    def __init__(self, timeout, ports, wait_busy=False):
        self.timeout, self.ports, self.wait_busy = timeout, ports, wait_busy

    def connect(self):
        """Connect and check HELLO's protocol: (device, hello), or Stop(2)."""
        dev, port, text = _connect(self.timeout, self.ports)
        print('connected %s: %s' % (port, text))
        hello = P.Hello(text)
        if hello.major != '1':
            print(
                'refused: the device speaks protocol %s; this tool speaks 1.x (update the XY Forever tools)'
                % hello.proto
            )
            raise Stop(2)
        if self.wait_busy:
            call = dev.call
            dev.call = lambda kind, payload=b'', timeout=5.0, **copies: package_store.unless_busy(
                dev, lambda: call(kind, payload, timeout, **copies), every=0.1
            )
        return dev, hello


def refused_deep(args):
    """depth.command_refusal (mkdir, put, put-file, mv, cp): 2 after printing why, else 0."""
    deep = depth.command_refusal(args)
    if deep:
        print(deep)
        return 2
    return 0


def dry_run(confirmed, flag, what):
    """True after printing the dry-run line when the command's --yes flag is missing."""
    if not confirmed:
        print('DRY RUN: nothing sent. Re-run with %s to %s.' % (flag, what))
    return not confirmed


# One function per subcommand: its checks and plan (before any device contact), then session.connect(), then the
# device side. Each returns the exit code.


def cmd_wait(args, session):
    _, hello = session.connect()
    print(hello.describe())
    return 0


def cmd_status(args, session):
    dev, hello = session.connect()
    print(hello.describe())
    code, body = dev.call(P.STATUS)
    print(json.dumps(decode_status(body), indent=2))
    return code


def cmd_a_rehearsal(args, session):
    from xyf_dev.host import a_rehearsal

    if not 1 <= args.deadline_ms <= 120000:
        print('refused: --deadline-ms must be 1..120000')
        return 2
    data, _ = (load_stock if args.uninstall else load_build)(args.input)
    dev, _ = session.connect()
    code, state = a_rehearsal.run(dev, data, args.uninstall, args.deadline_ms, stage_progress)
    print(json.dumps(state, indent=2))
    return code


def cmd_read(args, session):
    dev, _ = session.connect()
    return host_read.read(dev, args)


def cmd_probe(args, session):
    """inputs, frames, space."""
    dev, _ = session.connect()
    return host_probe.command(dev, args)


def cmd_packs(args, session):
    result = pack_change.plan(args)
    if result is not None:
        return result
    dev, _ = session.connect()
    return pack_change.command(dev, args)


def cmd_content(args, session):
    dev, _ = session.connect()
    return host_inventory.content_status(dev)


def written_unchecked(code, written, size):
    """The whole image written, then its check failed: no other version is left. An early refusal wrote 0."""
    return code == P.ids.S_INSTALL and written == size


def cmd_install(args, session):
    data, notes = load_build(args.build)
    print('\n'.join(notes))
    print('Plan: stage %d bytes on processor b (CRC + SHA-256), then the device validates it,' % len(data))
    print('      writes the NAND boot partition with the stock commit-last writer (88a06a7e),')
    print('      and reads the active partition back sector by sector.')
    if dry_run(args.yes_install, '--yes-install', 'install'):
        return 0
    dev, _ = session.connect()
    code = dev.stage(data, stage_progress)
    print()
    if code:
        print('stage failed: %s (nothing installed)' % P.status_name(code))
        return code
    code, written, partition, sectors = dev.install(hashlib.sha256(data).digest())
    print(
        'install: %s, written %d, active partition %d, verified sectors %d'
        % (P.status_name(code), written, partition, sectors)
    )
    print(progress_summary(dev.progress))
    if written_unchecked(code, written, len(data)):
        print("Don't restart the OP-XY. Run the install again.")
    return code


def cmd_uninstall(args, session):
    try:
        data, notes = load_stock(args.stock_os_ldr)
    except ValueError as error:
        print('refused: %s' % error)
        return 2
    print('\n'.join(notes))
    print('Plan: stage the stock 1.2.1 os.ldr on processor b, then the device checks its exact size and')
    print('      SHA-256, writes the NAND boot partition with the stock commit-last writer (88a06a7e, as')
    print('      dev-menu Track 5 does) and reads it back. Afterwards the OP-XY boots stock 1.2.1 and this')
    print('      USB service is gone; /yaffs2/xy-forever/ stays. The SPI bootloader is not touched.')
    if dry_run(args.yes_uninstall, '--yes-uninstall', 'uninstall'):
        return 0
    dev, _ = session.connect()
    code = dev.stage(data, stage_progress)
    print()
    if code:
        print('stage failed: %s (nothing written)' % P.status_name(code))
        return code
    code, written, partition, sectors = dev.uninstall(hashlib.sha256(data).digest())
    print(
        'uninstall: %s, written %d, active partition %d, verified sectors %d'
        % (P.status_name(code), written, partition, sectors)
    )
    if written_unchecked(code, written, len(data)):
        print("Don't restart the OP-XY. Run the uninstall again.")
    if code == 0:
        print('Power-cycle the OP-XY: it now boots stock 1.2.1.')
    return code


def cmd_put_file(args, session):
    deep = refused_deep(args)
    if deep:
        return deep
    if not WRITE_PATH_RE.match(args.remote) or '/../' in args.remote + '/' or '/./' in args.remote + '/':
        print('refused: remote path must be /yaffs2/xy-forever/<name>[/<name>...] ([A-Za-z0-9._-] names)')
        return 2
    data = args.local.read_bytes()
    if not data:
        print('refused: %s is empty' % args.local)
        return 2
    print(
        'Plan: stream %d bytes (CRC-32 %08x, SHA-256) into /yaffs2/xy-forever/tmp/; processor b reads them'
        % (len(data), zlib.crc32(data) & 0xFFFFFFFF)
    )
    print('      back and compares, then processor a renames the file onto %s in one step' % args.remote)
    print('      (replacing it). Missing folders are created first (mkdir).')
    if dry_run(args.yes_write, '--yes-write', 'write'):
        return 0
    dev, _ = session.connect()
    return put(dev, data, args.remote)


def cmd_files(args, session):
    """ls, get, rm, rmdir: the device path checked first."""
    device_path(args.path if args.command != 'get' else args.remote)
    dev, _ = session.connect()
    return files_command(dev, args)


def cmd_mkdir(args, session):
    device_path(args.path)
    deep = refused_deep(args)
    if deep:
        return deep
    dev, _ = session.connect()
    return files_command(dev, args)


def cmd_put(args, session):
    deep = refused_deep(args)
    if deep:
        return deep
    if not in_write_area(args.remote) or args.remote.endswith('/'):
        print('refused: put writes only files %s (file.write_staged)' % AREA_TEXT)
        return 2
    if not args.local.is_file():
        print('refused: %s is not a file' % args.local)
        return 2
    dev, _ = session.connect()
    return files_command(dev, args)


def cmd_mv(args, session):
    deep = refused_deep(args)
    if deep:
        return deep
    if not (in_write_area(args.source.rstrip('/')) and in_write_area(args.target.rstrip('/'))):
        print('refused: mv moves only %s (file.rename)' % AREA_TEXT)
        return 2
    if args.source.split('/')[1] != args.target.split('/')[1]:
        print('refused: mv moves within /yaffs2 or within /fat32, never between them (file.rename)')
        return 2
    dev, _ = session.connect()
    return files_command(dev, args)


def cmd_cp(args, session):
    deep = refused_deep(args)
    if deep:
        return deep
    source, target = device_path(args.source).rstrip('/'), args.target.rstrip('/')
    if not in_write_area(target):
        print('refused: cp writes only %s (file.copy)' % AREA_TEXT)
        return 2
    if target == source or target.startswith(source + '/'):
        print('refused: cp: the target %s is inside the source %s' % (target, source))
        return 2
    dev, _ = session.connect()
    from xyf_dev.host import filecopy

    return filecopy.copy_command(dev, args.source.rstrip('/'), args.target.rstrip('/'), args.recursive)


def cmd_tfw_check(args, session):
    dev, _ = session.connect()
    return tfw_check_cli.command(dev, args, TFW_CHECK_TIMEOUT)


def cmd_recovery(args, session):
    from xy_forever import recovery
    from xy_forever.common import Refused

    try:
        data = args.file.read_bytes() if args.file else None
        dest = recovery.source(data) if data is not None else None
        if not args.yes_write:
            if dest:
                print(f'DRY RUN: supply {dest}. Re-run with --yes-write to send.')
            else:
                print('DRY RUN: check and preserve stock recovery. Re-run with --yes-write to check.')
            return 0
        dev, _ = session.connect()
        recovery.run(dev, data)
        return 0
    except (Refused, OSError) as error:
        print(f'refused: {error}')
        return 2


def cmd_library_import(args, session):
    from xy_forever import firmware_tfw
    from xy_forever.common import Refused

    try:
        data = args.archive.read_bytes()
        entry = firmware_tfw.firmware(data)
        if not args.yes_write:
            print(f'DRY RUN: queue {entry.name} at {entry.path}. Re-run with --yes-write to send.')
            return 0
        dev, _ = session.connect()
        firmware_tfw.add_firmware(dev, data)
        return 0
    except Refused as error:
        print(f'refused: {error}')
        return 2


def cmd_library(args, session):
    """library-add, library-remove, library-gc."""
    code, files = library_add.plan(args, P.ids.MAX_FIRMWARE)
    if files is None:
        return code
    dev, _ = session.connect()
    return library_add.write(dev, args, files)


def cmd_peek(args, session):
    dev, _ = session.connect()
    data = bytearray()
    while len(data) < args.bytes:
        n = min(1024, args.bytes - len(data))
        code, body = dev.call(P.PEEK, struct.pack('<II', args.address + len(data), n))
        if code or len(body) != 4 + n:  # call() strips the status word
            print('peek: %s at 0x%08x' % (P.status_name(code), args.address + len(data)))
            return code or 1
        data += body[4:]
    args.out.write_bytes(bytes(data))
    print('peek: %d bytes from 0x%08x -> %s' % (len(data), args.address, args.out))
    return 0


def cmd_screenshot(args, session):
    dev, _ = session.connect()
    raw = bytearray()
    while len(raw) < SCREEN_BYTES:
        code, body = dev.call(P.SCREEN, struct.pack('<I', len(raw)))
        if code or len(body) < 5:
            print('screenshot: %s at offset %d' % (P.status_name(code), len(raw)))
            return code or 1
        raw += body[4:]
    args.out.write_bytes(screen_png(bytes(raw[:SCREEN_BYTES])))
    print('screenshot: framebuffer %08x -> %s' % (struct.unpack_from('<I', body)[0], args.out))
    return 0


def cmd_save_times(args, session):
    dev, _ = session.connect()
    code, body = dev.read_all(SAVE_TIMES)
    if code:
        print('read failed: %s (no Save logged yet?)' % P.status_name(code))
        return code
    print(save_times_table(body.decode('utf-8', 'replace')))
    return 0


def cmd_menu_log(args, session):
    dev, _ = session.connect()
    if args.file:
        code, body = dev.read_all(menu_log.PATH)
        print(body.decode('utf-8', 'replace').rstrip('\n') if not code else 'read failed: %s' % P.status_name(code))
        return code
    if not args.follow:
        code, _, _, lines = menu_log.live(dev)
        print('\n'.join(lines) if not code else 'diag.menu_log: %s' % P.status_name(code))
        return code
    try:
        return menu_log.follow(dev, seconds=args.seconds)
    except KeyboardInterrupt:
        return 0


def cmd_startup(args, session):
    if not ID.match(args.id):
        print('refused: ' + ID_RULE)
        return 2
    dev, _ = session.connect()
    code = dev.set_startup(args.id, prepare=args.prepare)
    if not args.prepare:
        print(
            'startup: %s%s'
            % (P.status_name(code), ' (%s starts the next time the OP-XY starts)' % args.id if code == 0 else '')
        )
        return code
    print('startup, prepared: %s' % P.status_name(code))
    if code == P.ids.S_STARTED:  # the content switch runs first, then the state
        f = device_jobs.wait(dev, 0)
        if f is None or f['phase'] != device_jobs.DONE:
            return 1
        device_jobs.served(dev)
        code = 0
    if code:
        return code
    # ok means a answered again after its write of the default (remounted read-only).
    slots = {}
    for path in SLOTS:
        rc, body = dev.read_file(path)
        slots[path] = body if rc == 0 else None
        if rc and rc != 8:  # 8 = not found (a slot may not exist yet)
            print('  read %s: %s' % (path, P.status_name(rc)))
    best = current_state(slots)
    if best and best[2].get('default') == args.id:
        print('verified: %s seq %d has default=%s' % (best[0], best[1], args.id))
        return 0
    print('NOT verified: newest valid slot %s' % (best,))
    return 1


def cmd_boot(args, session):
    if not ID.match(args.id):
        print('refused: ' + ID_RULE)
        return 2
    print('Plan: the device boots firmware/%s once: the saved pack' % args.id)
    print('      changes first, then the menu closes, USB goes away and the OS does not answer this tool (this')
    print('      waits for that). The startup firmware and the state files stay.')
    print('      Back to XY Forever: uv run xyf menu (the OS restarts into the menu), else power off, then on')
    print('      holding PLAY, release it at the logo.')
    if dry_run(args.yes_boot, '--yes-boot', 'boot'):
        return 0
    dev, _ = session.connect()
    code = dev.library_boot(args.id)
    if code == 0:  # the saved pack changes run first, in the menu: done once USB goes away
        booted, why = device_jobs.follow(dev, detail=lambda _: None)
        if not booted:
            print('boot %s: %s' % (args.id, why))
            return 1
    print(
        'boot %s: %s%s'
        % (args.id, P.status_name(code), ' (the device leaves the menu and boots it once)' if code == 0 else '')
    )
    if code == P.ids.S_NO_CONTENT:  # a boot once never switches content (docs/protocol/cmd-library.md)
        print('  its content is not installed: uv run xyf-host startup %s, then uv run xyf-host continue' % args.id)
    return code


REBOOT_GONE_S = 5.0  # USB stops about 150 ms after the reply


def cmd_reboot(args, session):
    if not args.yes_reboot:
        print('DRY RUN: would reboot both processors. Re-run with --yes-reboot.')
        return 0
    dev, _ = session.connect()
    target = {'service': 0, 'os': 1, 'menu': 2}[args.to]
    code, _ = dev.call(P.REBOOT, struct.pack('<I', target) if target else b'')
    if code or args.no_wait:
        print('reboot: %s' % P.status_name(code))
        return code
    # The reply comes before the restart: until the port has gone, it is still the old menu that answers.
    dev.t.close()
    deadline = time.monotonic() + REBOOT_GONE_S
    while find_port():
        if time.monotonic() >= deadline:
            print('reboot: accepted, but USB is still up after %g s' % REBOOT_GONE_S)
            return 1
        pause(0.05)
    if args.to != 'os':
        session.connect()
    print('reboot: ok')
    return 0


def cmd_continue(args, session):
    dev, _ = session.connect()
    # No --menu (CONTINUE modes 2/3): on boot model v3 the menu is home (docs/PROTOCOL.md).
    payload = struct.pack('<I', 1) if args.dry_run else b''
    code, _ = device_jobs.patient(dev, lambda: dev.call(P.CONTINUE, payload))  # busy while a save ends
    if code == 0 and not args.dry_run:  # the saved plan runs first, in the menu: done once USB goes away
        booted, why = device_jobs.follow(dev, detail=lambda _: None)
        if not booted:
            print('continue: %s' % why)
            return 1
    print('continue%s: %s' % (' (dry run)' if args.dry_run else '', P.status_name(code)))
    return code


def cmd_key(args, session):
    key = KEYS.get(args.name, None)
    if key is None:
        key = int(args.name) if args.name.isdigit() else None
    if key is None or not 0 <= key < 64:
        print('refused: unknown key %r' % args.name)
        return 2
    dev, _ = session.connect()
    code, _ = dev.call(P.KEY, struct.pack('<II', key, 1))
    if code == 0 and not args.hold:
        pause(0.15)
        try:
            code, _ = dev.call(P.KEY, struct.pack('<II', key, 0))
        except OSError:
            # The press ended the menu (e.g. PLAY boots an entry) and released USB first.
            print('key %s (%d): pressed; the menu closed and released USB' % (args.name, key))
            return 0
    print('key %s (%d): %s' % (args.name, key, P.status_name(code)))
    return code


def cmd_hold(args, session):
    dev, _ = session.connect()
    code, _ = dev.call(P.HOLD, struct.pack('<I', 1 if args.state == 'on' else 0))
    print('hold %s: %s' % (args.state, P.status_name(code)))
    return code


COMMANDS = {
    'wait': cmd_wait,
    'status': cmd_status,
    'dev-a-rehearsal': cmd_a_rehearsal,
    'read': cmd_read,
    'inputs': cmd_probe,
    'frames': cmd_probe,
    'space': cmd_probe,
    'packs': cmd_packs,
    'install': cmd_install,
    'reboot': cmd_reboot,
    'boot': cmd_boot,
    'startup': cmd_startup,
    'put-file': cmd_put_file,
    'ls': cmd_files,
    'content': cmd_content,
    'get': cmd_files,
    'put': cmd_put,
    'rm': cmd_files,
    'mkdir': cmd_mkdir,
    'rmdir': cmd_files,
    'mv': cmd_mv,
    'cp': cmd_cp,
    'screenshot': cmd_screenshot,
    'peek': cmd_peek,
    'tfw-check': cmd_tfw_check,
    'recovery': cmd_recovery,
    'library-import': cmd_library_import,
    'library-add': cmd_library,
    'library-remove': cmd_library,
    'library-gc': cmd_library,
    'save-times': cmd_save_times,
    'menu-log': cmd_menu_log,
    'continue': cmd_continue,
    'key': cmd_key,
    'hold': cmd_hold,
    'uninstall': cmd_uninstall,
}


def files_command(dev, args):
    """ls, get, put, rm, mkdir, mv."""
    if args.command == 'mv':
        code, error = dev.rename(args.source.rstrip('/'), args.target.rstrip('/'))
        print(
            'mv %s %s: %s%s%s'
            % (
                args.source,
                args.target,
                P.status_name(code),
                ' (error %d)' % error if error else '',
                depth.move_note(code),
            )
        )
        return code
    if args.command == 'ls':
        return host_inventory.list_directory(dev, args.path, args.json)
    if args.command in ('rm', 'mkdir', 'rmdir'):
        kind = (
            P.ids.MAKE_DIR
            if args.command == 'mkdir'
            else P.ids.REMOVE_DIR
            if args.command == 'rmdir' or args.dir
            else P.ids.DELETE_FILE
        )
        code, error = dev.change(kind, args.path)
        print('%s %s: %s%s' % (args.command, args.path, P.status_name(code), ' (error %d)' % error if error else ''))
        return code
    if args.command == 'get':
        start = time.monotonic()
        code, data = dev.read_all(args.remote, limit=1 << 40)
        if code:
            print('get %s: %s' % (args.remote, P.status_name(code)))
            return code
        seconds = time.monotonic() - start
        parent, name = split_path(args.remote)
        code, entries = dev.list_dir(parent)
        size = [s for k, s, n in entries if n == name.encode('utf-8') and k == 0]
        if code or len(size) != 1 or size[0] != len(data):
            print(
                'get %s: NOT verified: %d B read, listing says %s'
                % (args.remote, len(data), size or P.status_name(code))
            )
            return 1
        for offset in sample_offsets(len(data)):
            code, body = dev.read_file(args.remote, offset)
            if code or body != data[offset : offset + READ_RANGE]:
                print('get %s: NOT verified: the range at %d differs on a second read' % (args.remote, offset))
                return code or 1
        args.local.write_bytes(data)
        print(
            'get %s -> %s: %d B in %.2f s (%.1f KiB/s); size matches file.list, %d ranges read twice'
            % (
                args.remote,
                args.local,
                len(data),
                seconds,
                len(data) / 1024.0 / max(seconds, 1e-6),
                len(sample_offsets(len(data))),
            )
        )
        return 0
    data = args.local.read_bytes()  # put
    start = time.monotonic()
    code, hashed = put_checked(dev, data, args.remote)
    if code:
        return code
    seconds = time.monotonic() - start
    if not args.no_verify and not hashed:  # a 1.40 write's read-back hashed it already
        code, same = host_write.holds(dev, args.remote, data)
        if code:  # the check did not run: not a difference
            print(
                'put %s: written, CRC-32 read-back matched; SHA-256 not checked: %s'
                % (args.remote, P.status_name(code))
            )
            return code
        if not same:
            print('put %s: NOT verified: SHA-256 differs' % args.remote)
            return 1
    print(
        'put %s: %d B in %.2f s (%.1f KiB/s)%s'
        % (
            args.remote,
            len(data),
            seconds,
            len(data) / 1024.0 / max(seconds, 1e-6),
            '; stored SHA-256 identical' if hashed or not args.no_verify else '',
        )
    )
    return 0


SAVE_TIMES = '/yaffs2/xy-forever/log/save-times.txt'  # target/records/save_log.hpp


def save_times_table(text):
    """The save-time log as a table: one column per record (oldest first), one row per key (ms for parts);
    rows that are 0 in every record are left out."""
    records = []
    for line in text.splitlines():
        pairs = [f.split('=', 1) for f in line.split() if '=' in f]
        if pairs:
            records.append(dict(pairs))
    if not records:
        return '(no records)'
    keys = []
    for r in records:
        keys += [k for k in r if k not in keys]
    rows = [
        [k] + [r.get(k, '') for r in records]
        for k in keys
        if any(r.get(k, '0') not in ('0', '') for r in records) or k in ('kind', 'total')
    ]
    widths = [max(len(row[i]) for row in rows) for i in range(len(rows[0]))]
    return '\n'.join(
        '  '.join(c.rjust(w) if i else c.ljust(w) for i, (c, w) in enumerate(zip(row, widths))) for row in rows
    )


def decode_status(body):
    from xyf_dev.host import census, census_usb

    blocks, at = [], 0
    while at + 8 <= len(body):
        magic, size = struct.unpack_from('<II', body, at)
        blocks.append((magic, body[at + 8 : at + 8 + size]))
        at += 8 + size
    regions, dump = [], b''
    for _, data in blocks:
        regions.append(dict(address=0, bytes=len(data), offset=len(dump)))
        dump += data
    return dict(
        usb_service=census_usb.usb_menu(regions, dump),
        remote_read=census.remote_read(regions, dump),
        boot_timing=census.boot_timing(regions, dump),
        storage_start=census.storage_start(regions, dump),  # 191
        dry_run_file_boot=census.file_boot(regions, dump),
        knob_input=next((k for k in map(census.knob_summary, (d for _, d in blocks)) if k), None),
        input_events=next((k for k in map(census.input_events, (d for _, d in blocks)) if k), None),  # 288
        frame_time=next((k for k in map(census.frame_time, (d for _, d in blocks)) if k), None),
        blocks=['0x%08x:%d' % (m, len(d)) for m, d in blocks],
    )


if __name__ == '__main__':
    sys.exit(main())
