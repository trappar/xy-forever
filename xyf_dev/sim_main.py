"""uv run -m xyf_dev.sim: the device simulator in the foreground, for a host tool or the web app
(xyf_dev/sim.py has the simulator itself)."""

import subprocess
import sys
from pathlib import Path

from xyf_dev import paths, procgroup
from xyf_dev.sim import (
    DEFAULT_CONTROL_PORT,
    DEFAULT_PORT,
    STATE,
    Simulator,
    available,
    build,
    otp_fields,
    seed,
)
from xyf_dev.sim_fresh import seed_fresh


def main(argv=None):
    import argparse

    parser = argparse.ArgumentParser(description='Run the XY Forever device simulator in the foreground.')
    parser.add_argument(
        '--port',
        type=int,
        default=DEFAULT_PORT,
        help='USB endpoint port (default %(default)s); 0: a free port, named once USB comes on',
    )
    parser.add_argument(
        '--control',
        type=int,
        help='control port (default %d; with --port 0: a free port, printed)' % DEFAULT_CONTROL_PORT,
    )
    parser.add_argument(
        '--state',
        type=Path,
        default=STATE,
        help='folder for yaffs2/ (seeded when missing) and bootpart.bin (default %(default)s)',
    )
    parser.add_argument('--plain', action='store_true', help='power on without PLAY (boots the default: no USB)')
    parser.add_argument('--version', help="hello version= (default: this checkout's release version)")
    parser.add_argument(
        '--crash-trigger',
        action='store_true',
        help='the crash trigger test build: diag.crash halts B (no fault, no screen)',
    )
    parser.add_argument(
        '--hand-over-faults',
        action='store_true',
        help='the failure test build of the start without a restart: diag.hand_over_fault',
    )
    parser.add_argument(
        '--uninstall-rehearsal',
        action='store_true',
        help='the uninstall rehearsal build: the uninstall skips the stock boot write, then opens the menu',
    )
    parser.add_argument(
        '--ask', action='store_true', help='Ask before USB control as settings.json says (default: it reads Off)'
    )
    parser.add_argument(
        '--fresh',
        choices=('stock', 'missing', 'wrong'),
        help='seed a missing yaffs2/ just after Track 5 (sim_fresh.py)',
    )
    parser.add_argument(
        '--no-otp',
        action='store_true',
        help="processor B's OTP answers nothing (default: the private keys, when present)",
    )
    parser.add_argument('--otp', type=Path, help="processor B's OTP fields from this file (a test's own keys)")
    parser.add_argument(
        '--idle-still',
        action='store_true',
        help='tests only (clients/ts/test/simulators.ts): idle device time stands still until the control port moves '
        "it. Without it, idle device time follows the clock on the wall, so the device's own timers (a deferred save, "
        "a keepalive) fire at a person's pace, as a web page or a script on the endpoint needs (host/sim/clock.cpp)",
    )
    args = parser.parse_args(argv)
    why = available()
    if why:
        print('simulator unavailable: %s' % why, file=sys.stderr)
        return 2
    state = paths.private_output(args.state)
    root = state / 'yaffs2'
    if not root.exists():
        seed_fresh(root, args.fresh) if args.fresh else seed(root)
    out = build(
        version=args.version,
        mode='xyf-crash-trigger'
        if args.crash_trigger
        else 'xyf-hand-over-faults'
        if args.hand_over_faults
        else 'xyf-uninstall-rehearsal'
        if args.uninstall_rehearsal
        else 'xyf-product',
    )
    otp = args.otp.read_bytes() if args.otp else None if args.no_otp else otp_fields()
    print(
        'OTP: %s' % (args.otp or 'the private keys' if otp else 'answers nothing (tfw.check: reason no_otp)'),
        file=sys.stderr,
    )
    sim = Simulator(
        root,
        state / 'bootpart.bin',
        port=args.port,
        binary=out,
        play=not args.plain,
        otp=otp,
        ask=args.ask,
        deadline_s=None,
        control_port=(0 if args.port == 0 else DEFAULT_CONTROL_PORT) if args.control is None else args.control,
    )
    listener = sim.listen_control()
    # A launcher reads the control port here (clients/ts/test/simulators.ts); with --port 0, the endpoint's port in B's
    # "USB on: listening on 127.0.0.1:PORT" line.
    endpoint = '127.0.0.1:%d' % sim.port if sim.port else '(port 0: B names it when USB comes on)'
    print(
        'simulator: USB endpoint %s, control 127.0.0.1:%d (uv run xyf-host --sim 127.0.0.1:%s,%d status), storage %s;'
        ' Ctrl-C stops it' % (endpoint, sim.control_port, sim.port or 'PORT', sim.control_port, root),
        file=sys.stderr,
        flush=True,
    )
    # Its own process group (the board and both processors), ended with this process however it ends:
    # Ctrl-C, SIGTERM or SIGHUP, or (tie_to_parent) the process that started this one gone.
    argv = sim.argv(listener.fileno()) + ([] if args.idle_still else ['--idle-wall'])
    process = procgroup.popen(argv, stdin=subprocess.PIPE if otp else None, pass_fds=(listener.fileno(),))
    listener.close()
    try:
        if otp:
            process.stdin.write(otp)
            process.stdin.close()
        return process.wait()
    except KeyboardInterrupt:
        return 0
    finally:
        procgroup.kill_group(process)
