"""XY Forever host tool: talk to the XY Forever USB service (CDC serial).

Usage (macOS /dev/cu.usbmodem*):
  uv run xyf-host wait                         wait for the service, send HELLO (prints protocol and build)
  uv run xyf-host status                       protocol, version, image and decoded result blocks
  uv run xyf-host read /yaffs2/firmware.version [--out FILE]
  uv run xyf-host read /yaffs2/xy-forever/log/prod-069-b.bin --all --out FILE   (any size, 4 KiB ranges)
  uv run xyf-host install BUILD_DIR            DRY RUN: checks and prints the plan
  uv run xyf-host install BUILD_DIR --yes-install
  uv run xyf-host reboot --yes-reboot [--to service|os|menu]
  uv run xyf-host boots-next ID                pick the firmware that boots next, as the menu's knob 2 does:
                                               saved; the next start switches to it (its content too)
  uv run xyf-host set-default ID               DRY RUN: prints the plan (library.set_default itself: tests)
  uv run xyf-host set-default ID --yes-write   the default now, its content switched now; a write of its own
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
  uv run xyf-host mods push DIR [--only ID ...] [--verify]   send a package set
  uv run xyf-host mods list                    package sets and packages on the device, with sizes
  uv run xyf-host mods remove GENERATION --yes   DRY RUN without --yes
  uv run xyf-host mods set MACHINE ... [--ext ID ...]   the mods it runs (mods status: what is saved)
  uv run xyf-host mods apply --base ID --generation GEN MACHINE ... --wait   developers: build into mods-a|b
  uv run xyf-host mods dev PKG_DIR [--only ID] [--base ID]
                                               mod developers: wait for the OP-XY's menu, push the mod,
                                               build it alone on the device and boot it once (each
                                               phase timed); nothing saved changes, and the next
                                               plain start goes back to the saved setup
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

from xy_forever import (
    depth,
    device_client,
    host_inventory,
    host_probe,
    host_read,
    host_trust,
    host_write,
    library_add,
    menu_log,
    moddev,
    pack_change,
    transport,
)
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
from xy_forever.host_install import (  # noqa: F401 (re-exported: scripts and tests use host.load_build, ...)
    DESCRIPTOR,
    IMAGE_CAPACITY,
    MIN_IMAGE,
    USB_MODES,
    load_build,
    load_stock,
)
from xy_forever.host_screen import SCREEN_BYTES, SCREEN_H, SCREEN_STRIDE, SCREEN_W, screen_png  # noqa: F401
from xy_forever.host_write import AREA_TEXT, in_write_area
from xy_forever.ldr import MAX_IMAGE, inspect_ldr  # noqa: F401
from xy_forever.library_add import ID_RE
from xy_forever.transport import SerialPort, TcpPort, device_ports, sim_address  # noqa: F401

MTP_TEST_TIMEOUT = 60.0  # host bound for one MTP_TEST, plus its hold time
# Test 049 put-file: under /yaffs2/xy-forever/, plain names only (the device re-checks).
WRITE_PATH_RE = re.compile(r'^/yaffs2/xy-forever(/[A-Za-z0-9._-]{1,64}){1,4}$')
# Test 058: key numbers (xyf_menu.hpp / key_ui.cpp): KPlay 51, KStop 52, -/+ 53/54, shift 55, track1 6.
# #187: m1-m4 are track1-track4 (the buttons under the screen), click1-click4 the knob pushes (track5-track8), and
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
    """An absolute device path under /yaffs2 or (#513) /fat32 (the device checks it again), or SystemExit."""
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
    """boot.install's progress events (1.37) in one line: how many of each phase and the last of each."""
    if not events:
        return 'progress: no events (protocol before 1.37)'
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


def fresh(dev, timeout, ports):
    """REBOOT (proven path) and reconnect: a fresh boot has no storage use yet, which
    FILE_WRITE and CONTINUE need (Tests 046/049)."""
    code, _ = dev.call(P.REBOOT)
    if code:
        print('reboot: %s' % P.status_name(code))
        return None
    dev.t.close()
    pause(1.0)
    dev, port, text = _connect(timeout, ports)
    print('connected %s: %s' % (port, text))
    return dev


def put(dev, data, remote):
    """Write data to remote, streamed and renamed onto it (1.18, xy_forever/host_write.py); 0 only when written and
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
    from xy_forever import a_rehearsal

    rehearsal = sub.add_parser('dev-a-rehearsal', help='RAM-only B-to-A transfer and admission; writes nothing')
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
        help='Test 064: where the device goes (works from the service and from the menu)',
    )
    bootp = sub.add_parser(
        'boot',
        help='boot library entry ID once; the firmware that boots next stays (leaves '
        'XY Forever: a power cycle with PLAY held comes back)',
    )
    bootp.add_argument('id')
    bootp.add_argument('--yes-boot', action='store_true')
    nextp = sub.add_parser(
        'boots-next',
        help="pick library entry ID as the firmware that boots next, as the menu's knob 2 does: saved; the next "
        'start switches to it, its content included',
    )
    nextp.add_argument('id')
    setd = sub.add_parser(
        'set-default',
        help='library.set_default itself (the device pass tests it): the default written now, its content switched '
        'now; to pick what boots next use boots-next',
    )
    setd.add_argument('id')
    setd.add_argument('--yes-write', action='store_true')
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
    from xy_forever import tfw_check_cli

    tfw_check_cli.configure(sub)
    library_add.configure(sub)
    sub.add_parser(
        'save-times',
        help='print the save-time log (/yaffs2/xy-forever/log/save-times.txt) as a '
        'table: one row per Save, USB build or content switch, milliseconds per part (read-only)',
    )
    mlog = sub.add_parser(
        'menu-log',
        help="the menu's log (#356): this boot's lines from RAM (diag.menu_log; --follow: then new ones live), or "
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
    mtpt = sub.add_parser(
        'mtp-test', help="097: MTP's storage calls from b's main loop (a opens its read-write window), then home"
    )
    mtpt.add_argument('--hold-ms', type=int, default=5000)
    mtpt.add_argument('--yes-test', action='store_true')
    uninst = sub.add_parser('uninstall')
    uninst.add_argument('stock_os_ldr')
    uninst.add_argument('--yes-uninstall', action='store_true')
    from xy_forever import modsend  # mods push|list|remove (xy_forever/modsend.py)

    modsend.add_arguments(
        sub.add_parser(
            'mods', help='mod packages: push, list, remove; the saved mods: status, set; developer: apply, dev'
        )
    )
    args = parser.parse_args(argv)
    if args.sim:
        sim_address(args.sim)
        device_client.SIM = args.sim
    if args.command == 'packs':
        result = pack_change.plan(args)
        if result is not None:
            return result
    if args.command == 'mods':
        if args.mods_command == 'dev':
            return moddev.command(args, connect)
        return modsend.command(args, connect)

    if args.command == 'install':
        data, notes = load_build(args.build)
        print('\n'.join(notes))
        print('Plan: stage %d bytes on processor b (CRC + SHA-256), then the device validates it,' % len(data))
        print('      writes the NAND boot partition with the stock commit-last writer (88a06a7e),')
        print('      and reads the active partition back sector by sector.')
        if not args.yes_install:
            print('DRY RUN: nothing sent. Re-run with --yes-install to install.')
            return 0
    if args.command in ('ls', 'get', 'rm', 'mkdir', 'rmdir'):
        device_path(args.path if args.command != 'get' else args.remote)
    deep = depth.command_refusal(args)
    if deep:
        print(deep)
        return 2
    if args.command == 'mv' and not (in_write_area(args.source.rstrip('/')) and in_write_area(args.target.rstrip('/'))):
        print('refused: mv moves only %s (file.rename)' % AREA_TEXT)
        return 2
    if args.command == 'mv' and args.source.split('/')[1] != args.target.split('/')[1]:
        print('refused: mv moves within /yaffs2 or within /fat32, never between them (file.rename)')
        return 2
    if args.command == 'cp':
        source, target = device_path(args.source).rstrip('/'), args.target.rstrip('/')
        if not in_write_area(target):
            print('refused: cp writes only %s (file.copy)' % AREA_TEXT)
            return 2
        if target == source or target.startswith(source + '/'):
            print('refused: cp: the target %s is inside the source %s' % (target, source))
            return 2
    if args.command == 'put':
        if not in_write_area(args.remote) or args.remote.endswith('/'):
            print('refused: put writes only files %s (file.write_staged)' % AREA_TEXT)
            return 2
        if not args.local.is_file():
            print('refused: %s is not a file' % args.local)
            return 2
    if args.command == 'put-file':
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
        print('      (replacing it). Missing folders are created first (mkdir, Test 050).')
        if not args.yes_write:
            print('DRY RUN: nothing sent. Re-run with --yes-write to write.')
            return 0
    if args.command.startswith('library-'):
        code, files = library_add.plan(args, IMAGE_CAPACITY)
        if files is None:
            return code
    if args.command == 'boot':
        if not ID_RE.match(args.id):
            print('refused: id must be 1-31 of [a-z0-9_-]')
            return 2
        print('Plan: the device boots firmware/%s once: the saved pack' % args.id)
        print('      changes first, then the menu closes, USB goes away and the OS does not answer this tool (this')
        print('      waits for that). The default and the state files stay.')
        print('      Back to XY Forever: uv run xyf menu (the OS restarts into the menu), else power off, then on')
        print('      holding PLAY, release it at the logo.')
        if not args.yes_boot:
            print('DRY RUN: nothing sent. Re-run with --yes-boot to boot.')
            return 0
    if args.command == 'set-default':
        if not ID_RE.match(args.id):
            print('refused: id must be 1-31 of [a-z0-9_-]')
            return 2
        print('Plan: processor a writes the next A/B state slot (/yaffs2/xy-forever/state-a.json or -b.json)')
        print('      with default=%s, reads it back, then remounts read-only. Nothing else is written;' % args.id)
        print('      the entry must exist and have an os.ldr. Verified here by reading both slots back.')
        print('      An entry whose content is not installed gets it first: B rewrites /yaffs2/content/')
        print(
            "      (the catalog, the mods' files; official files, dlc/ and user/ are never touched), then the default."
        )
        if not args.yes_write:
            print('DRY RUN: nothing sent. Re-run with --yes-write to write.')
            return 0
    if args.command == 'uninstall':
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
        if not args.yes_uninstall:
            print('DRY RUN: nothing sent. Re-run with --yes-uninstall to uninstall.')
            return 0
    if args.command == 'mtp-test' and not args.yes_test:
        print("DRY RUN: would put a into MTP mode (read-write window open, reads only), run MTP's storage calls")
        print('from b, unmount and return home. A hang needs a power cycle. Re-run with --yes-test.')
        return 0
    if args.command == 'reboot' and not args.yes_reboot:
        print('DRY RUN: would reboot both processors. Re-run with --yes-reboot.')
        return 0

    if args.command == 'dev-a-rehearsal':
        data, _ = (load_stock if args.uninstall else load_build)(args.input)
        if not 1 <= args.deadline_ms <= 120000:
            raise ValueError('deadline must be 1..120000 ms')

    dev, port, text = _connect(args.timeout, ports)
    print('connected %s: %s' % (port, text))
    hello = P.Hello(text)
    if hello.major != '1':
        print(
            'refused: the device speaks protocol %s; this tool speaks 1.x (update the XY Forever tools)' % hello.proto
        )
        return 2
    if args.command in ('wait', 'status'):
        print(hello.describe())
    if args.command == 'dev-a-rehearsal':
        code, state = a_rehearsal.run(dev, data, args.uninstall, args.deadline_ms, stage_progress)
        print(json.dumps(state, indent=2))
        return code
    if args.command == 'wait':
        return 0
    if args.command == 'status':
        code, body = dev.call(P.STATUS)
        print(json.dumps(decode_status(body), indent=2))
        return code
    if args.command in ('inputs', 'frames', 'space'):
        return host_probe.command(dev, args)
    if args.command == 'menu-log':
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
    if args.command == 'save-times':
        code, body = dev.read_all(SAVE_TIMES)
        if code:
            print('read failed: %s (no Save logged yet?)' % P.status_name(code))
            return code
        print(save_times_table(body.decode('utf-8', 'replace')))
        return 0
    if args.command == 'content':
        return host_inventory.content_status(dev)
    if args.command == 'read':
        return host_read.read(dev, args)
    if args.command == 'packs':
        return pack_change.command(dev, args)
    if args.command == 'install':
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
        return code
    if args.command == 'uninstall':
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
        if code == 0:
            print('Power-cycle the OP-XY: it now boots stock 1.2.1.')
        return code
    if args.command == 'put-file':
        return put(dev, args.local.read_bytes(), args.remote)
    if args.command in ('ls', 'get', 'put', 'rm', 'mkdir', 'rmdir', 'mv'):
        return files_command(dev, hello, args)
    if args.command == 'cp':
        from xy_forever import filecopy

        return filecopy.copy_command(dev, args.source.rstrip('/'), args.target.rstrip('/'), args.recursive)
    if args.command == 'tfw-check':
        from xy_forever import tfw_check_cli

        return tfw_check_cli.command(dev, args, TFW_CHECK_TIMEOUT)
    if args.command == 'peek':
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
    if args.command == 'screenshot':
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
    if args.command.startswith('library-'):
        return library_add.write(dev, args, files, lambda d: fresh(d, args.timeout, ports), put)
    if args.command == 'set-default':
        code, sent_hash = dev.set_default(args.id)
        print('set-default sent: %s (id hash %08x)' % (P.status_name(code), sent_hash))
        if code == P.ids.S_STARTED:  # the content switch runs first, then the default
            from xy_forever import modsend

            f = modsend.wait(dev, 0)
            if f is None or f['phase'] != modsend.DONE:
                return 1
            modsend.served(dev)
            code = 0
        if code:
            return code
        # Test 048: ok means a answered again after its write (remounted read-only).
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
    if args.command == 'boots-next':
        if not ID_RE.match(args.id):
            print('refused: id must be 1-31 of [a-z0-9_-]')
            return 2
        code = dev.boots_next(args.id)
        print(
            'boots next: %s%s'
            % (P.status_name(code), ' (%s starts the next time the OP-XY starts)' % args.id if code == 0 else '')
        )
        return code
    if args.command == 'boot':
        code = dev.library_boot(args.id)
        if code == 0:  # #455: the saved pack changes run first, in the menu: done once USB goes away
            booted, why = moddev.follow(dev, detail=lambda _: None)
            if not booted:
                print('boot %s: %s' % (args.id, why))
                return 1
        print(
            'boot %s: %s%s'
            % (args.id, P.status_name(code), ' (the device leaves the menu and boots it once)' if code == 0 else '')
        )
        return code
    if args.command == 'reboot':
        target = {'service': 0, 'os': 1, 'menu': 2}[args.to]
        code, _ = dev.call(P.REBOOT, struct.pack('<I', target) if target else b'')
        print('reboot: %s' % P.status_name(code))
        return code
    if args.command == 'continue':
        # No --menu (CONTINUE modes 2/3, Test 058): on boot model v3 the menu is home (docs/PROTOCOL.md).
        payload = struct.pack('<I', 1) if args.dry_run else b''
        code, _ = dev.call(P.CONTINUE, payload)
        if code == P.STATE:
            # Test 046 (v2 service builds; boot model v3 never answers state here): a file was read
            # this boot, so a's storage cannot mount fresh for the file boot. REBOOT and continue.
            print('continue: storage was read this boot; rebooting first')
            dev = fresh(dev, args.timeout, ports)
            if dev is None:
                return 11
            code, _ = dev.call(P.CONTINUE, payload)
        print('continue%s: %s' % (' (dry run)' if args.dry_run else '', P.status_name(code)))
        return code
    if args.command == 'key':
        key = KEYS.get(args.name, None)
        if key is None:
            key = int(args.name) if args.name.isdigit() else None
        if key is None or not 0 <= key < 64:
            print('refused: unknown key %r' % args.name)
            return 2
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
    if args.command == 'hold':
        code, _ = dev.call(P.HOLD, struct.pack('<I', 1 if args.state == 'on' else 0))
        print('hold %s: %s' % (args.state, P.status_name(code)))
        return code
    if args.command == 'mtp-test':
        names = (
            'step',
            'mounted',
            'space',
            'stat',
            'dir',
            'entries',
            'closedir',
            'fd',
            'read',
            'closed',
            'wait_ms',
            'stat2',
            'space2',
            'unmounted',
            'entry_bytes',
            'reserved',
        )
        code, body = dev.call(
            P.MTP_TEST, struct.pack('<I', args.hold_ms), timeout=MTP_TEST_TIMEOUT + args.hold_ms / 1000.0
        )
        values = struct.unpack('<16I', body[:64]) if len(body) >= 64 else ()
        print(
            json.dumps(
                dict(
                    status=P.status_name(code),
                    **{n: (v if v < 0x80000000 else v - (1 << 32)) for n, v in zip(names, values)},
                ),
                indent=1,
            )
        )
        return code
    return 0


def files_command(dev, hello, args):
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
    if not args.no_verify and not hashed:  # #419: a 1.40 write's read-back hashed it already
        code, same = host_write.holds(dev, args.remote, data)
        if code:  # the check did not run: not a difference (#371)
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


SAVE_TIMES = '/yaffs2/xy-forever/log/save-times.txt'  # target/xyf_save_log.hpp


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
    from xy_forever import census, census_usb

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
        usb_service=census_usb.usb_service(regions, dump),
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
