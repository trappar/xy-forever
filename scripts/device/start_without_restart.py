#!/usr/bin/env python3
"""The start of an installed version without a restart (docs/architecture/boot/hand-over.md), on the OP-XY as its owner
gets it: `install`, then the host's `reboot`. RISKY STEP (device:risky; the developer at the device). One part per run:

  updates   --build and --other installed over each other --runs times (10) in one power-on. Each time the other version
            has to answer, its menu log has to say "started without a restart", the serial number has to be the same and MTP
            has to list as many entries as before. Say beforehand: watch the screen, its picture has to stay until the next.
  os        one such start, then OP-XY 1.2.1 by its name and version (never the saved default) and the menu again over USB MIDI.
  failures  --build is the failure test build (`uv run -m xyf_dev.build.container run xyf-build --xyf-hand-over-faults --out
            build/hand-over-faults`): each step made to fail once (hand_over.hpp Fault), and each time the version installed
            has to come up through the normal restart, its log naming the reason. Then one start with nothing failing.

Every part notes which build is on the OP-XY and that --builds has it, verified; stops at the first failure; and puts that
build back. --restore does only that. The installs write the boot partition as any install; nothing else is written but the
menu's log. Each line goes to --out with its time. If the menu does not come back: one NEED line, exit 3; after the power
cycle run the same command with --restore.

  uv run scripts/device/start_without_restart.py updates --build build/product --other build/hand-over-faults \\
      --builds FOLDER --out results.txt
  uv run scripts/device/start_without_restart.py failures --sim HOST:PORT,CONTROL --build build/hand-over-faults --out FILE
Exit codes: 0 passed and put back, 1 failed (put back), 2 bad arguments, 3 NEED, 4 stopped for the time (put back).
"""

import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path
from types import SimpleNamespace

import device_pass as dp

from xy_forever import midi_menu, mtp_read, open_xy_zip
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xyf_dev.build import xyf_build
from xyf_dev.host import xyf_host as host

T_FAULT = 0x66  # diag.hand_over_fault (usb_menu_entry.hpp)
FAULTS_MODE = xyf_build.HAND_OVER_FAULTS_MODE
OS = ('OP-XY', '1.2.1')  # its library entry's name and version
OS_NAME = ' '.join(OS)
STARTED, RESTARTED = 'started without a restart', 'restarted after the install, reason %02d'  # the menu log
LIMIT = 10.0  # each wait for USB
T_IDLE = 40.0  # until the menu has finished its start-up work and takes the command
T_ITSELF = 30.0  # the menu after a failure
T_OS = 60.0  # the OS's start, its MIDI port, and the way back
RESERVE = 60.0  # kept for putting the found build back
# hand_over.hpp: (Fault, Reason, what fails). First those where USB has stopped and both processors have to restart, A first.
FAULTS = (
    (8, 13, 'A refuses the image, USB already stopped'),
    (11, 13, 'B: the image it received'),
    (12, 13, 'B: its copy of the image'),
    (9, 13, 'A is silent, USB already stopped'),
    (13, 14, "the new version: USB's timer"),
    (14, 16, 'the new version: storage'),
    (1, 3, "A: storage's unmount"),
    (2, 2, 'A: the stock heap'),
    (3, 5, 'A: no active boot partition'),
    (4, 6, "A: the partition's header"),
    (5, 9, "A: the image's CRC"),
    (6, 10, "A: the image's shape or level"),
    (7, 11, 'A: back to the user area'),
    (10, 2, 'B: the stock heap'),
)


class Failed(Exception):
    pass


def usb_serial():
    """The serial number of the OP-XY on USB, or None. Reads macOS's registry; sends nothing."""
    out = subprocess.run(['ioreg', '-p', 'IOUSB', '-l', '-w0'], capture_output=True, text=True).stdout
    for block in out.split('+-o ')[1:]:
        if re.search(r'"idVendor" = %d\b' % mtp_read.OP_XY_VID, block):
            serial = re.search(r'"(?:kUSBSerialNumberString|USB Serial Number)" = "([^"]*)"', block)
            return serial and serial.group(1)
    return None


def how(log):
    """How this start came, by its menu log: STARTED, a 'restarted after the install, reason NN', or ''."""
    found = re.findall(r'(%s|%s)' % (STARTED, RESTARTED.replace('%02d', r'\d\d')), log)
    return found[-1] if found else ''


def dropped(dev):
    try:
        dev.t.read(0)
    except OSError:
        return True
    return False


class Test:
    def __init__(self, opts):
        self.opts, self.start, self.sim = opts, time.monotonic(), bool(opts.sim)
        self.entries = self.serial = None
        self.tools = dp.Pass(
            dp.HostDevice(), SimpleNamespace(sim=opts.sim, install=None, build_sha=None), dp.Keepalive()
        )

    def say(self, text):
        line = '%s %7.2f s  %s' % (datetime.now().strftime('%H:%M:%S.%f')[:12], time.monotonic() - self.start, text)
        print(line, flush=True)
        with open(self.opts.out, 'a') as f:
            f.write(line + '\n')

    def connect(self, limit, what):
        try:
            dev, _, text = host.connect(limit, log=lambda line: None)
        except SystemExit as error:
            raise Failed('%s: no HELLO within %g s (%s)' % (what, limit, str(error)[:80])) from None
        dev.on_log = None
        return dev, P.Hello(text)

    def until(self, look, limit, what):
        began = time.monotonic()
        while time.monotonic() - began < limit:
            found = look()
            if found:
                return found, time.monotonic() - began
            host.pause(0.05)
        raise Failed('%s: not within %g s' % (what, limit))

    def install(self, build, expected, what):
        """build installed and the restart asked for; its menu has to answer and its log to say `expected` (None: any)."""
        self.tools.opts.install = str(build)
        self.tools.opts.build_sha = hashlib.sha256((Path(build) / 'candidate.ldr').read_bytes()).hexdigest()
        try:
            self.tools.step_install()
            back = self.restart()
        except dp.StepFail as error:
            raise Failed('%s: %s' % (what, error)) from None
        image = dp.build_identity(build)[0]
        dev, hello = self.connect(LIMIT, what)
        try:
            log = dev.menu_log()[5]
        finally:
            dev.t.close()
        came = how(log)
        self.say('%s: image %s answers after %.1f s; its log: %s' % (what, image, back, came or 'a restart'))
        if hello.keys.get('image') != image:
            raise Failed('image %s answers, not %s' % (hello.keys.get('image'), image))
        if expected is not None and came != expected:
            raise Failed('the log says "%s", not "%s"' % (came, expected))

    def restart(self):
        """The restart a host asks for after an install: the seconds until the menu answered again."""
        if not self.sim:
            return self.tools.restart()[0]
        dev, _ = self.connect(LIMIT, 'the restart')  # the simulator is back before a look at its port sees it gone
        began = time.monotonic()
        try:
            if dev.call(P.REBOOT, struct.pack('<I', 2))[0] != ids.S_OK:
                raise Failed('the restart was refused')
            self.until(lambda: dropped(dev), LIMIT, 'the disconnect')
        finally:
            dev.t.close()
        self.connect(LIMIT, 'the menu')[0].t.close()
        return time.monotonic() - began

    def found(self):
        """The verified folder of the build on the OP-XY; after a failed run the one noted then."""
        note = Path(str(self.opts.out) + '.found.json')
        dev, hello = self.connect(LIMIT, 'the OP-XY')
        dev.t.close()
        if hello.keys.get('confirm') == '1':
            raise Failed(dp.CONFIRM_ON)
        image = hello.keys.get('image')
        self.say('found: image %s, mode %s' % (image, hello.keys.get('mode')))
        if self.sim:
            return None
        if note.exists():
            image = json.loads(note.read_text())['image']
            self.say('the build to put back, from a run before: %s' % image)
        folder = Path(self.opts.builds) / str(image)
        host.load_build(str(folder))  # verified, or ValueError: nothing is changed without the way back
        note.write_text(json.dumps({'image': image}) + '\n')
        return folder

    def whole(self):
        """The same serial number, and as many MTP entries as before."""
        if self.sim:
            return 'the simulator has no MTP interface'
        serial, _ = self.until(usb_serial, LIMIT, 'the serial number')
        host.pause(0.3)
        try:
            transport = mtp_read.open_op_xy(int(LIMIT * 1000))
            session = mtp_read.Session(transport)
            try:
                session.open()
                names = [len(session.children(s, mtp_read.ROOT)) for s in session.storages()]
            finally:
                session.close()
                transport.close()
        except (mtp_read.MtpError, OSError) as error:
            raise Failed('MTP listing: %s' % error) from None
        if not names or (self.entries and (serial, names) != (self.serial, self.entries)):
            raise Failed(
                'serial number %s and MTP entries %s, before %s and %s' % (serial, names, self.serial, self.entries)
            )
        self.serial, self.entries = serial, names
        return 'MTP lists %s entries in its roots, the serial number is the same' % ' and '.join(map(str, names))

    def timely(self, needed):
        if self.opts.seconds - (time.monotonic() - self.start) < RESERVE + needed:
            raise TimeoutError

    # -- the parts -----------------------------------------------------------------------------------
    def updates(self):
        builds = (self.opts.build, self.opts.other)
        self.install(builds[0], None, 'the first build')
        self.say('before: %s' % self.whole())
        for i in range(self.opts.runs):
            self.timely(15)
            self.install(builds[(i + 1) % 2], STARTED, 'update %d of %d' % (i + 1, self.opts.runs))
            self.say('    %s' % self.whole())

    def os(self):
        self.install(self.opts.build, None, 'the first build')
        self.install(self.opts.build, STARTED, 'the update')
        dev, _ = self.connect(LIMIT, 'before the OS')
        try:
            entries = open_xy_zip.library_entries(dev)
            named = [i for i, fields in entries if (fields.get('name'), fields.get('version')) == OS]
            if len(named) != 1:
                raise Failed('%d entries are named %s: no OS was started' % (len(named), OS_NAME))
            code = dev.library_boot(named[0])
        finally:
            dev.t.close()
        if code != ids.S_OK:
            raise Failed('%s was not started: %s' % (OS_NAME, P.status_name(code)))
        self.say('%s: the menu starts it' % OS_NAME)
        if self.sim:
            self.until(lambda: not host.find_port(), T_OS, 'the OS')  # the simulator stops there
            return
        _, took = self.until(midi_menu.os_port, T_OS, "the OS's MIDI port")
        self.say('%s: its MIDI port after %.1f s' % (OS_NAME, took))
        host.pause(3.0)
        self.until(lambda: midi_menu.request(self.say, last=False), T_OS, 'the OS takes the request for the menu')
        self.until(lambda: usb_serial() and host.find_port(), T_OS, 'the menu on USB')
        dev, _ = self.connect(LIMIT, 'after the OS')
        dev.t.close()
        self.say('the menu answers again; %s' % self.whole())

    def failures(self):
        self.install(self.opts.build, None, 'the failure test build')
        for fault, reason, what in FAULTS:
            self.timely(25)
            self.fault(fault)
            self.install(self.opts.build, RESTARTED % reason, what)
        self.install(self.opts.build, STARTED, 'nothing fails')
        self.say('after: %s' % self.whole())

    def fault(self, which):
        """The step that fails at the next start; asked again while the menu is busy (its work after a start)."""
        dev, _ = self.connect(LIMIT, 'before the fault')
        began = time.monotonic()
        try:
            while True:
                code, _ = dp.HostLink(dev).raw(T_FAULT, bytes([which]), 5.0)
                if code != ids.S_BUSY or time.monotonic() - began > T_IDLE:
                    break
                host.pause(0.25)
        finally:
            dev.t.close()
        if code != ids.S_OK:
            raise Failed('diag.hand_over_fault %d: %s' % (which, P.status_name(code)))


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('part', choices=('updates', 'os', 'failures'))
    parser.add_argument('--build', metavar='DIR', required=True, help='the verified build')
    parser.add_argument('--other', metavar='DIR', help='updates: the second, different one')
    parser.add_argument('--builds', metavar='DIR', help='the folder with the found build, as <image>/')
    parser.add_argument('--out', metavar='FILE', required=True, help='the results, a line each, appended')
    parser.add_argument('--runs', type=int, default=10, help='updates: how many (default 10)')
    parser.add_argument(
        '--seconds', type=float, default=480.0, help='no new step that could end after this (default 480)'
    )
    parser.add_argument('--restore', action='store_true', help='only put the found build back')
    parser.add_argument('--sim', metavar='HOST:PORT,CONTROL', help='the simulator (no MTP, nothing put back)')
    return parser.parse_args(argv)


def checked(opts):
    """Bad arguments: ValueError, before anything is sent."""
    if not opts.sim and not opts.builds:
        raise ValueError('--builds is needed: where the build on the OP-XY is')
    modes = {}
    for build in filter(None, (opts.build, opts.other)):
        host.load_build(build)
        modes[build] = dp.build_identity(build)
    if opts.part == 'updates' and (not opts.other or modes[opts.build][0] == modes[opts.other][0]):
        raise ValueError('updates needs --other, a different build')
    if opts.part == 'failures' and modes[opts.build][2] != FAULTS_MODE:
        raise ValueError('failures needs a %s build' % FAULTS_MODE)
    if opts.sim:
        host.sim_address(opts.sim)


def main(argv=None):
    opts = parse_args(argv)
    try:
        checked(opts)
    except (ValueError, OSError, KeyError) as error:
        print('start_without_restart: %s' % error, file=sys.stderr)
        return dp.EXIT_USAGE
    host.device_client.SIM = opts.sim or None
    test = Test(opts)
    test.say('--- %s' % ('put the found build back' if opts.restore else opts.part))
    if not opts.sim:
        test.tools.keepalive.stop_running()
    try:
        found = test.found()
    except (Failed, ValueError, OSError) as error:
        test.say('STOP, nothing was changed: %s' % error)
        return dp.EXIT_NEED
    code = dp.EXIT_PASS
    try:
        if not opts.restore:
            {'updates': test.updates, 'os': test.os, 'failures': test.failures}[opts.part]()
    except TimeoutError:
        test.say('STOP for the time')
        code = 4
    except Exception as error:
        test.say('FAIL: %s' % (error if isinstance(error, Failed) else repr(error)))
        code = dp.EXIT_FAIL
        try:
            test.connect(T_ITSELF, 'after the failure')[0].t.close()
        except Failed as gone:
            test.say('NEED: %s. Note the screen, power off and on, and run the same command with --restore' % gone)
            return dp.EXIT_NEED
    if found:
        try:
            test.install(found, None, 'the found build, put back')
        except Exception as error:
            test.say('NEED: the found build is not back: %s. Run the same command with --restore' % error)
            return dp.EXIT_NEED
        Path(str(opts.out) + '.found.json').unlink(missing_ok=True)
    test.say({0: 'PASS', 1: 'FAIL', 4: 'NOT FINISHED'}[code])
    return code


if __name__ == '__main__':
    sys.exit(dp.run_main(main))
