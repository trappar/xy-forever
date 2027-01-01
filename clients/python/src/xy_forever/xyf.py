"""xyf: the Open-XY developer's commands, published on PyPI as `xy-forever` (its page: clients/python/README.md).

  xyf recovery [FILE]          check stock recovery or supply the original 1.2.1 .tfw or stock OS .ldr
  xyf stock-os [OUT]           the stock OS 1.2.1 os.ldr from the OP-XY's own library, for `sdk.py build --stock-os`
  xyf add FILE.tfw [--startup]  add an OP-XY firmware (unpacked at once, else at the next start), optionally as startup
  xyf add ZIP [--name NAME]    import an Open-XY builder .zip (from open-xy.com) into the OP-XY's firmware library,
                               with automatic content management when switching to or from it (--replace ID to update;
                               a build that loads mods updates the one there)
  xyf dev BUILD                a full firmware image (Open-XY's `sdk.py build --out BUILD`, an Open-XY .zip, or any
                               other): checked as the device checks library images, pushed as library entry xyf-dev
                               with its content (if any: Open-XY builds only; any other image boots as given), booted
                               once (dev_entry.py)
  xyf dev --persist BUILD      save the image and its content as the startup firmware, verify it, then boot
  xyf dev --watch FOLDER       boot the newest arrival once, or save it as the startup firmware with --persist
  xyf logs [--out DIR] [--all] the OS's logs and XY Forever's reports that are new, copied to DIR; the tail of the
                               OS's newest log (its last OS start), and whether that start was the last xyf dev boot;
                               the tail of the XY Forever menu's log (what it showed and did)
  xyf menu                     back to the XY Forever menu: the OS's own restart over USB MIDI after a dev boot
                               (midi_menu.py), else the power-cycle line
  xyf settings [set NAME VALUE] the OP-XY's settings, or one changed at once
  xyf --version                this package's version and the protocol it needs

Every command that talks to the OP-XY waits for its XY Forever menu (saying once how to get there; dev and menu first
ask the OS to restart into it over USB MIDI, midi_menu.py), then checks the
protocol its HELLO names against the one xyf needs (OLDEST_PROTOCOL): a mismatch stops with one line naming both and the
update. Exit codes: 0 done (dev: the build booted), 1 failed, 2 refused, 130 stopped (Ctrl-C).
"""

import argparse
import json
import os
import re
import sys
import time
from pathlib import Path

from xy_forever import menu_log
from xy_forever import usb_proto as P
from xy_forever.common import Refused

from .common import sha256_hex

MAJOR = 1  # every later 1.x answers what an earlier one did
SITE = 'https://xy-forever.trappar.com'
UPDATE_FIRMWARE = (
    'Update XY Forever at %s (Connect device, then Update on the Device page)' % SITE
)  # ASCII: a Windows pipe is cp1252
UPDATE_XYF = 'Update xyf: pip install -U xy-forever (or uvx xy-forever@latest)'
DONE = 'verification.json'  # `sdk.py build` writes it last, once the build passed its checks
POLL_S = 0.5  # --watch: how often it looks for a new build
OS_LOGS = '/yaffs2/logs'  # the OS's logs: one file per OS start (stock 1.2.1 logs to a file by default)
REPORTS = '/yaffs2/xy-forever/log'  # XY Forever's reports of the last boot
LOG_FOLDERS = (OS_LOGS, REPORTS)
# The OS names each log by its clock when it opens it, after storage mounts (the stock open at 8c0ce68c), and _N, the
# first free number for that second (0..99): two starts in one clock second still order by N.
OS_LOG_NAME = re.compile(r'log_(\d{4})-(\d\d)-(\d\d)_(\d\d)\.(\d\d)\.(\d\d)_(\d+)\.txt')
TAIL = 40  # lines of the OS's newest log printed (--all: every line)
DEV_RECORD = 'last-dev.json'  # this computer's record of the last xyf dev boot: the OS's logs before it
LOG_LIMIT = 1 << 20  # bytes read of one log file
SHOWN = 4096  # bytes of a text log printed inline
SEEN = 'seen.json'  # in the --out folder: {device path: SHA-256} of what was copied before
STOPPED = 130


class Incompatible(Exception):
    """The OP-XY speaks a protocol this xyf does not: the message names both and the update."""


def version():
    """The installed version; an editable install (a checkout: its version is the floor, version.py) is marked."""
    try:
        from importlib.metadata import distribution

        dist = distribution('xy-forever')
        editable = json.loads(dist.read_text('direct_url.json') or '{}').get('dir_info', {}).get('editable')
        return '%s (checkout)' % dist.version if editable else dist.version
    except Exception:
        return '?'


def speaks():
    return '%d.%d or a later %d.x' % (*P.OLDEST_PROTOCOL, MAJOR)


def protocol_problem(text, tool='xyf'):
    """None when the protocol the HELLO text names is P.OLDEST_PROTOCOL or a later 1.x, else the line."""
    hello = P.Hello(text)
    if not hello.outdated and hello.major == str(MAJOR):
        return None
    line = 'the OP-XY speaks XY Forever protocol %s; %s needs %s. ' % (hello.proto, tool, speaks())
    return line + (UPDATE_FIRMWARE if hello.outdated else UPDATE_XYF)


def checked_connect(timeout, log=None, waiting=None):
    """device_client.connect, then the protocol check: (device, port, HELLO text) or Incompatible (port closed)."""
    from xy_forever import device_client

    dev, port, text = device_client.connect(timeout, log=log or (lambda line: None), waiting=waiting)
    problem = protocol_problem(text)
    if problem:
        dev.t.close()
        raise Incompatible(problem)
    return dev, port, text


class GaveUp(Exception):
    """The OS was asked to restart into the menu, and it is plain that the menu is not coming: the message says why."""


# After the restart request (the device: the OS's MIDI port went 1.3 s after it, the menu answered 3.4 s after it, an
# OS's port came back 4.5 s into its start): bounds, not paces.
GONE_S = 10.0  # the OS's port still there this long after the request: the OS did not restart
MENU_S = 60.0  # the port went, and neither the menu nor an OS this long after the request
GREET_PATIENCE_S = 20.0  # the OS's port there this long with no answer to the greet: the reboot goes alone
PORT_S = 15.0  # no OS port this long from the first look: the power line (an OS starting, or the OP-XY off)
BOOTING = '%s: the OP-XY is booting its startup firmware: waiting for its OS'  # the menu's m4 started it


def session(name, args, work, out=print, connect=None, menu=None, os_port=None):
    """Connects (when the OP-XY is not at its menu: menu(detail, last) -> True once it asked the OS to restart into it,
    else the power line, once), waits for the menu's storage (the wait's time in the details), then work(dev, detail) ->
    the exit code. A boot the menu runs (m4) is followed until USB goes, then the connect starts again. os_port()
    (True: an OP-XY MIDI port, the OS runs; None: cannot tell) follows the restart: the OS back, or no restart, gives up
    with the power line. Every way out ends in one line."""
    from xy_forever import dev_persist, device_client, device_jobs, host_trust, midi_menu
    from xy_forever.startup_ready import StartupNotReady

    waited, told = [], []
    seen, sent, gone = [], [], []  # when the OS's port was first seen; when the request went; the port went after it
    looking = []  # the looking line said
    detail = (lambda line: out('  ' + line)) if getattr(args, 'verbose', False) else (lambda line: None)

    def outcome():
        """After the request: False while the menu may still come; GaveUp once it plainly will not."""
        present, after = os_port(), time.monotonic() - sent[0]
        if present is None:
            return True  # cannot tell: --wait bounds it
        if present and gone:
            raise GaveUp('the OP-XY restarted into its OS, not the XY Forever menu')
        gone.extend([] if present or gone else [1])
        if not gone and after >= GONE_S:
            raise GaveUp('the OS did not restart within %g s of the request' % GONE_S)
        if after >= MENU_S:
            raise GaveUp('the XY Forever menu did not answer within %g s of the restart' % MENU_S)
        return False

    def waiting():
        """Called on each look while the menu is not there; True once nothing is left to try or follow. The OS may still
        be starting (right after xyf dev): its MIDI port, or its answer to the greet, comes late, so the request is tried
        again on each look, until the port has been there GREET_PATIENCE_S or --wait is nearly out: then the
        reboot goes alone (the menu opens on its own after xyf dev)."""
        now = time.monotonic()
        waited or waited.append(now)
        if sent:
            return outcome()
        if not menu:
            out('%s: %s' % (name, device_jobs.POWER))
            return True
        # A silent CDC menu and another running OS must not lead to rebooting the other OP-XY.
        can_restart = True
        if getattr(args, 'persist', False):
            try:
                can_restart = (
                    not device_client.SIM and not device_client.device_ports() and dev_persist.single_usb_unit()
                )
            except OSError:
                can_restart = False
        present = os_port() if can_restart and os_port else None  # None: cannot tell (then --wait bounds it)
        if present and not seen:
            seen.append(now)
        last = start + args.wait - now <= midi_menu.GREET_ANSWER_S + 1 or bool(
            seen and now - seen[0] >= GREET_PATIENCE_S
        )
        if can_restart and present is not False and menu(detail, last):
            out('%s: %s' % (name, midi_menu.SENT))
            if not os_port:
                return True
            sent.append(time.monotonic())
            out('%s: waiting for the XY Forever menu' % name)
            return False
        # The OS's port there (its answer comes later), or not yet (an OS starting: its port came 4.5 s into the
        # start on the device): no power line yet, one line saying what it looks for.
        quiet = GREET_PATIENCE_S + midi_menu.GREET_ANSWER_S + 1  # the last try's answer (Windows: never alone)
        if (present and now - seen[0] < quiet) or (present is False and not seen and now - waited[0] < PORT_S):
            if not looking:
                looking.append(1)
                out("%s: looking for the OP-XY's OS on USB MIDI" % name)
            return False
        if not told:
            told.append(1)  # the power line, once
            out('%s: %s' % (name, device_jobs.POWER))
        return False

    from xy_forever.device_client import PortBusy

    def connected():
        """(device, port, HELLO text) once the menu answers, else the exit code (its line said)."""
        try:
            dev, port, text = connect(args.wait, log=detail, waiting=waiting)
        except Incompatible as error:
            out('%s: %s' % (name, error))
            return 2
        except GaveUp as error:
            out('%s: %s; %s' % (name, error, device_jobs.POWER))
            return 1
        except PortBusy as error:  # another program holds the port: no power cycle helps
            out('%s: %s' % (name, error.code))
            return 1
        except SystemExit as error:  # device_client.connect: no XY Forever menu within --wait
            if waited:
                out(
                    '%s: the XY Forever menu did not answer within %g s (--wait): power the OP-XY on holding PLAY, '
                    'then run it again' % (name, args.wait)
                )
            else:
                out('%s: %s' % (name, error.code))
            return 1
        except KeyboardInterrupt:
            out('%s: stopped' % name)
            return STOPPED
        detail('connected %s: %s' % (port, text))
        return dev, port, text

    start = time.monotonic()
    reached = connected()
    if not isinstance(reached, tuple):
        return reached
    dev, port, text = reached
    lost = []  # the connection closed before the menu was ready
    stayed = []  # a boot followed that left the menu running (it failed, or was stopped)
    try:
        while True:
            if getattr(args, 'persist', False):
                dev_persist.check_target(port)
            try:
                device_jobs.ready(dev)
                break
            except device_jobs.Booting:  # a boot runs: followed, then the menu reached from its OS as usual
                if stayed:  # the boot said it ended, and the menu still says it boots: its line was the last
                    return 1
                out(BOOTING % name)
                booted, why = device_jobs.follow(dev, detail)
                if not booted:
                    out('%s: %s' % (name, why))
                    stayed.append(1)
                    continue
            except TimeoutError:
                raise
            except OSError:  # USB closed under the check, as when a boot starts its OS: reached again, once
                if lost:
                    raise
                lost.append(1)
            dev.t.close()
            for kept in (waited, told, seen, sent, gone, looking):
                kept.clear()
            start = time.monotonic()
            reached = connected()
            if not isinstance(reached, tuple):
                return reached
            dev, port, text = reached
        if waited:
            detail('[wait] %.2f s' % (time.monotonic() - start))
        return work(dev, detail)
    except Refused as error:
        out('%s: refused: %s' % (name, error))
        return 2
    except StartupNotReady as error:
        out('%s: %s' % (name, error))
        return 1
    except (host_trust.NotAllowed, device_client.Unsupported) as error:  # serial off, Don't allow, an older menu
        out('%s: %s' % (name, error))
        return 2
    except (OSError, TimeoutError) as error:
        out('%s: connection lost (%s); run it again' % (name, error))
        return 1
    except KeyboardInterrupt:
        out('%s: stopped' % name)
        return STOPPED
    finally:
        try:
            dev.t.close()
        except OSError:
            pass


# -- xyf stock-os ---------------------------------------------------------------------------------------
def private_root():
    """Open-XY's folder for private files (its tooling/device.py private_root): firmware stays outside checkouts."""
    if sys.platform == 'darwin':
        return Path.home() / 'Library/Application Support/OPXY-SDK/private'
    return Path(os.environ.get('LOCALAPPDATA') or Path.home() / '.local/share') / 'OPXY-SDK/private'


def state_root():
    """Where xyf keeps what it remembers between commands on this computer (the last xyf dev boot)."""
    if sys.platform == 'darwin':
        return Path.home() / 'Library/Application Support/xy-forever'
    return Path(os.environ.get('LOCALAPPDATA') or Path.home() / '.local/share') / 'xy-forever'


def default_stock():
    """Where `xyf stock-os` writes the stock os.ldr and `xyf dev` reads it: Open-XY's stock-1.2.1/os.ldr."""
    return private_root() / 'stock-1.2.1' / 'os.ldr'


def stock_target(out):
    target = Path(out) if out else default_stock()
    return target / 'os.ldr' if target.is_dir() else target


def stock_os(args, out=print, connect=None):
    """Copies the library entry whose os.ldr is stock OS 1.2.1 (by SHA-256) to the target, checked; never prints it."""
    from xy_forever import dev_entry, recovery

    name, target = 'xyf stock-os', stock_target(args.out)
    try:
        dev_entry.read_stock(target)
        out('%s: %s is stock OS 1.2.1 already' % (name, target))
        return 0
    except Refused:
        pass

    def work(dev, detail):
        start = time.monotonic()
        entry = 'recovery'
        code, data = dev.read_all(recovery.OS, limit=dev_entry.STOCK_BYTES) if recovery.supported(dev) else (1, b'')
        if code or sha256_hex(data) != dev_entry.STOCK_SHA256:
            entry = dev_entry.stock_entries(dev)[0]
            code, data = dev.read_all(
                '%s/%s/os.ldr' % (dev_entry.package_store.LIBRARY, entry), limit=dev_entry.STOCK_BYTES
            )
        if code or len(data) != dev_entry.STOCK_BYTES or sha256_hex(data) != dev_entry.STOCK_SHA256:
            out('%s: failed: %s/os.ldr did not read back as stock OS 1.2.1; run it again' % (name, entry))
            return 1
        target.parent.mkdir(parents=True, exist_ok=True)
        part = target.with_name(target.name + '.part')
        part.write_bytes(data)
        os.replace(part, target)
        out(
            '%s: %s (%d bytes, SHA-256 checked, from library entry %s) in %.2f s'
            % (name, target, len(data), entry, time.monotonic() - start)
        )
        return 0

    return session(name, args, work, out, connect or checked_connect)


def stock_recovery(args, out=print, connect=None):
    from xy_forever import recovery

    try:
        data = args.file.read_bytes() if args.file else None
        if data is not None:
            recovery.source(data)
    except (Refused, OSError) as error:
        out(f'xyf recovery: refused: {error}')
        return 2

    def work(dev, detail):
        recovery.run(dev, data, out, detail)
        return 0

    return session('xyf recovery', args, work, out, connect or checked_connect)


# -- xyf add --------------------------------------------------------------------------------------------
def add_firmware_zip(args, out=print, connect=None, menu=None, os_port=None):
    """Queue firmware .tfw or import an Open-XY builder .zip (add or --replace)."""
    from xy_forever import firmware_tfw, open_xy_zip, package_store

    tfw = args.archive.suffix.lower() == '.tfw'
    startup = getattr(args, 'startup', False)
    if tfw and (args.replace or args.name is not None):
        out('xyf add: refused: a firmware .tfw has a fixed name and cannot replace another firmware')
        return 2
    if startup and not tfw:
        out('xyf add: refused: --startup is for a firmware .tfw')
        return 2

    if args.replace and args.name is not None:
        out('xyf add: refused: give --name or --replace, not both')
        return 2
    if args.name is not None:
        why = open_xy_zip.name_refusal(args.name)
        if why:
            out('xyf add: refused: %s' % why)
            return 2
    try:
        if tfw:
            data = args.archive.read_bytes()
            firmware_tfw.firmware(data)
        else:
            bundle = open_xy_zip.parse_zip(args.archive)
    except (Refused, OSError) as error:
        out('xyf add: refused: %s' % error)
        return 2

    def work(dev, detail):
        if tfw:

            def progress(done, total):
                if done == total or done % (1 << 20) == 0:
                    detail(f'Sent {done} of {total} bytes')

            try:
                firmware_tfw.add_firmware(dev, data, startup=startup, out=out, progress=progress)
            except package_store.StoreError as error:
                out(f'xyf add: {error}')
                return 1
            return 0
        return open_xy_zip.add_bundle(dev, bundle, name=args.name, replace=args.replace, out=out, detail=detail)

    request = menu or midi_request
    return session('xyf add', args, work, out, connect or checked_connect, request, follows(request, os_port))


# -- xyf dev --------------------------------------------------------------------------------------------
def bad_name(args, out):
    """True, its line said, when --name can't be a firmware's name (the rule of xyf add)."""
    from xy_forever import open_xy_zip

    name = getattr(args, 'name', None)
    why = None if name is None else open_xy_zip.name_refusal(name)
    if why:
        out('xyf dev: refused: %s' % why)
    return bool(why)


def check_name_free(dev, name):
    """Refused when another firmware has name, case aside. xyf dev's own entries don't count: one build is often tried
    once and saved, and the saves take turns in three entries."""
    from xy_forever import dev_entry, dev_persist, open_xy_zip

    own = (dev_entry.ENTRY, *dev_persist.BUILDS)
    for entry_id, fields in open_xy_zip.library_entries(dev):
        if entry_id not in own and fields.get('name', '').lower() == name.lower():
            raise Refused('your OP-XY has a firmware named %s already: give another --name' % fields['name'])


def dev_build(args, folder, out=print, connect=None, menu=None, os_port=None):
    """Check one build (folder, os.ldr, or Open-XY .zip), then try it once or save it as the startup firmware."""
    from xy_forever import dev_entry, dev_mods, dev_persist, device_jobs, open_xy_mods, open_xy_zip

    persist = getattr(args, 'persist', False)
    watch = getattr(args, 'watch', False)
    mods, numbers, loader, interface = {}, {}, None, ''
    name = getattr(args, 'name', None)
    if bad_name(args, out):
        return 2
    try:
        if not watch and open_xy_zip.is_zip_path(folder):
            bundle = open_xy_zip.parse_zip(folder)
            image, content, kind = bundle.os_ldr, bundle.content, dev_entry.KIND_OPEN_XY
            mods, numbers, loader, interface = bundle.mods, bundle.numbers, bundle.loader, bundle.interface
        else:
            image, content = dev_entry.read_build(folder, persist=persist, watch=watch)
            dev_entry.check_image(image)
            kind = dev_entry.entry_kind(
                image, content, args.stock_os or default_stock(), args.sdk or Path.cwd(), folder
            )
        if persist and content and 'op1_factory.json' not in content:
            raise Refused('a persistent build with content requires content/op1_factory.json')
        files = dev_entry.entry_files(image, content, kind, loader=loader, name=name)
    except (Refused, OSError) as error:
        out('xyf dev: refused: %s' % error)
        return 2
    if kind == dev_entry.KIND_CUSTOM:
        out('xyf dev: not an Open-XY build on 1.2.1 as far as xyf can tell: it %s' % dev_entry.AS_GIVEN)

    def work(dev, detail):
        if name is not None:
            check_name_free(dev, name)
        before = os_log_names(dev)
        first = not persist and dev_entry.preflight(dev, kind=kind)
        # The mods before the build, which boots as soon as it is on the OP-XY
        steps = ()
        if loader and not persist and dev_mods.apart(dev):
            data = dev_mods.settings(dev, mods, interface)
            steps = (
                lambda: open_xy_mods.send(dev, mods, dev_mods.MODULES),
                lambda: dev_mods.turn_on(dev, mods, numbers, data),
            )
        elif mods:
            if not persist:
                out('xyf dev: the mods in this ZIP stay on after the test. %s' % UPDATE_FIRMWARE)
            offers = interface if persist else ''  # else the Open-XY there reads the settings after the test
            open_xy_mods.check(dev, mods, offers)
            if persist:
                dev_persist.check(dev)
            steps = (lambda: open_xy_mods.send(dev, mods), lambda: open_xy_mods.enable(dev, mods, numbers, offers))
        phases = device_jobs.Phases(out, 'xyf dev', detail)
        if not all(phases.run('mods', step) for step in steps):
            return 1
        if persist:
            code = dev_persist.run(dev, image, content, kind, out, detail, name)
        else:
            code = dev_entry.run(dev, files, out, detail, content_first=first)
        if code == 0:
            remember_dev(folder, before)
        return code

    request = menu or midi_request
    return session(
        'xyf dev',
        args,
        work,
        out,
        connect or checked_connect,
        request,
        follows(request, os_port),
    )


def builds(folder):
    """{build folder: when `sdk.py build` finished it} for folder and the folders in it."""
    found = {}
    for candidate in [folder, *sorted(p for p in folder.iterdir() if p.is_dir())]:
        image, done = candidate / 'candidate' / 'os.ldr', candidate / DONE
        try:
            if image.is_file() and done.is_file():
                stamp = done.stat()
                found[candidate] = (stamp.st_mtime_ns, stamp.st_size, image.stat().st_mtime_ns)
        except FileNotFoundError:
            continue  # replaced between listing and stat
    return found


def midi_request(log, last=True):
    from xy_forever import midi_menu

    return midi_menu.request(log, last=last)


def midi_os_port():
    from xy_forever import midi_menu

    return midi_menu.os_port()


def follows(request, os_port):
    """The OS's MIDI port follows the real request; a request a test stands in has none unless it gives one."""
    return os_port or (midi_os_port if request is midi_request else None)


def menu(args, out=print, connect=None, request=midi_request, os_port=None):
    """xyf menu: at the XY Forever menu already, or brought there (the OS's restart over USB MIDI, else the power
    line), then one line."""

    def work(dev, detail):
        out('xyf menu: the XY Forever menu answers')
        return 0

    return session('xyf menu', args, work, out, connect or checked_connect, request, follows(request, os_port))


def watch(args, out=print, sleep=time.sleep, run=dev_build):
    """run for each build that appears or is rebuilt in args.folder after it starts (the newest, when several did),
    until Ctrl-C."""
    folder = Path(args.folder)
    if not folder.is_dir():
        out('xyf dev: refused: %s is not a folder' % folder)
        return 2
    if bad_name(args, out):
        return 2
    action = 'becomes the startup firmware' if getattr(args, 'persist', False) else 'boots once'
    out('xyf dev: watching %s; when builds arrive, the newest %s (Ctrl-C stops)' % (folder, action))
    try:
        seen = builds(folder)
        while True:
            now = builds(folder)
            new = [build for build, stamp in now.items() if seen.get(build) != stamp]
            seen = now
            if new:
                build = max(new, key=lambda b: now[b])
                out('xyf dev: new build %s' % build)
                if run(args, build, out) == STOPPED:
                    return STOPPED
            sleep(POLL_S)
    except KeyboardInterrupt:
        out('xyf dev: stopped')
        return STOPPED


def dev(args, out=print):
    return watch(args, out) if args.watch else dev_build(args, args.folder, out)


# -- xyf logs -------------------------------------------------------------------------------------------
def device_files(dev, folder, depth=2):
    """[(path, size)] of the files under folder (missing: none), depth folders deep at most."""
    code, entries = dev.list_dir(folder)
    if code:
        return []
    found = []
    for kind, size, raw in entries:
        path = '%s/%s' % (folder, raw.decode('utf-8', 'replace'))
        if kind == 0:  # a file (1 a folder, 2 anything else)
            found.append((path, size))
        elif kind == 1 and depth > 1:
            found += device_files(dev, path, depth - 1)
    return found


def as_text(data):
    """data as text when it reads as text (UTF-8, no control characters but tabs and line ends), else None."""
    try:
        text = data.decode('utf-8')
    except UnicodeDecodeError:
        return None
    return text if all(c.isprintable() or c in '\t\r\n' for c in text) else None


def show(out, data, local):
    """A text log inline (indented, its first SHOWN bytes), else nothing."""
    text = as_text(data[:SHOWN]) if data else None
    if text is None:
        return
    lines = text.rstrip('\n').splitlines()
    for line in lines:
        out('  ' + line)
    if len(data) > SHOWN:
        out('  ... (the rest is in %s)' % local)


def os_log_order(path):
    """The order the OS's logs were started in, by name: its clock fields, then _N (a name it did not make: first)."""
    found = OS_LOG_NAME.fullmatch(path.rsplit('/', 1)[-1])
    return (1, tuple(int(field) for field in found.groups()), '') if found else (0, (), path)


def os_log_names(dev):
    """The names of the OS's logs on the OP-XY now."""
    return sorted(path.rsplit('/', 1)[-1] for path, _ in device_files(dev, OS_LOGS, depth=1))


def remember_dev(folder, before):
    """Notes on this computer that a build in folder booted, and which of the OS's logs existed before it."""
    record = {'build': str(Path(folder).resolve()), 'booted': time.strftime('%Y-%m-%d %H:%M:%S'), 'logs': before}
    try:
        state_root().mkdir(parents=True, exist_ok=True)
        (state_root() / DEV_RECORD).write_text(json.dumps(record, indent=1) + '\n')
    except OSError:  # xyf logs then names the newest log without saying whether it is the dev boot's
        pass


def last_dev():
    """The record of the last xyf dev boot on this computer, or None."""
    try:
        record = json.loads((state_root() / DEV_RECORD).read_text())
        return record if isinstance(record.get('logs'), list) else None
    except (OSError, ValueError, AttributeError):
        return None


def copy_new(dev, folder, out=print):
    """Copies each log file whose bytes are not the ones copied before into folder: ([device path], {device path:
    (local path, bytes)} of every file read)."""
    from xy_forever import device_jobs

    record = folder / SEEN
    try:
        seen = json.loads(record.read_text())
    except (OSError, ValueError):
        seen = {}
    files = [f for root in LOG_FOLDERS for f in device_files(dev, root)]
    new, read = [], {}
    for path, size in files:
        code, data = dev.read_all(path, limit=LOG_LIMIT)
        whole = not code
        if code and not (P.status_name(code) == 'too_large' and data):
            out('%s: not read (%s)' % (path, device_jobs.plain(code)))
            continue
        local = folder / path[len('/yaffs2/') :]
        read[path] = (local, data)
        digest = sha256_hex(data)
        if seen.get(path) == digest:
            continue
        local.parent.mkdir(parents=True, exist_ok=True)
        local.write_bytes(data)
        seen[path] = digest
        new.append(path)
        out('%s (%d bytes%s): %s' % (path, size, '' if whole else ', the first %d' % len(data), local))
        if not path.startswith(OS_LOGS + '/') and path != menu_log.PATH:  # those two: their tails, below
            show(out, data, local)
    folder.mkdir(parents=True, exist_ok=True)
    record.write_text(json.dumps(seen, indent=1, sort_keys=True) + '\n')
    out('xyf logs: copied %d new of %d files on the OP-XY' % (len(new), len(files)))
    return new, read


def newest_os_log(read, out=print, every=False, dev_run=None):
    """The OS's newest log (its last start; dev_run: the last xyf dev boot's record) named, and its last TAIL lines
    (every: all) printed: its device path, or None."""
    logs = sorted((p for p in read if p.startswith(OS_LOGS + '/')), key=os_log_order)
    if not logs:
        out('No OS log on the OP-XY (%s): the OS writes one each start, once storage mounts.' % OS_LOGS)
        return None
    newest = logs[-1]
    local, data = read[newest]
    if dev_run is None:
        whose = 'its last start; no xyf dev boot noted on this computer'
    else:
        before = set(dev_run['logs'])
        after = [p for p in logs if p.rsplit('/', 1)[-1] not in before]
        build = Path(dev_run.get('build', '?'))
        name = build.name if build.suffix != '.ldr' else '%s/%s' % (build.parent.name, build.name)
        when = 'the xyf dev boot of %s at %s' % (name, dev_run.get('booted', '?'))
        if not after:
            out(
                "No OS log since %s: that build did not reach the OS's log (it opens after storage mounts). The "
                'newest is from an earlier start: %s' % (when, newest)
            )
            return newest
        if after[0] == newest:
            whose = 'every line is from %s' % when
        else:
            whose = 'a later start than %s, whose log is %s (copied: %s)' % (when, after[0], read[after[0]][0])
    text = (as_text(data) or data.decode('utf-8', 'replace')).rstrip('\n').splitlines()
    shown = text if every else text[-TAIL:]
    if len(shown) == len(text):
        part = 'all %d lines' % len(text)
    else:
        part = 'its last %d of %d lines (--all: every line; the whole file: %s)' % (len(shown), len(text), local)
    out("%s, the OS's newest log (%s): %s" % (newest, whose, part))
    for line in shown:
        out('  ' + line)
    return newest


def menu_tail(dev, read, out=print, every=False):
    """The XY Forever menu's log: the last TAIL lines kept on the OP-XY (every: all), then this boot's lines
    not written there yet, from RAM."""
    _, data = read.get(menu_log.PATH, (None, b''))
    kept = data.decode('utf-8', 'replace').rstrip('\n').splitlines()
    shown = kept if every else kept[-TAIL:]
    if kept:
        out(
            "%s, the XY Forever menu's log: %s"
            % (
                menu_log.PATH,
                'all %d lines' % len(kept)
                if len(shown) == len(kept)
                else 'its last %d of %d lines' % (len(shown), len(kept)),
            )
        )
    else:
        out('No XY Forever menu log on the OP-XY yet (%s).' % menu_log.PATH)
    for line in shown:
        out('  ' + line)
    code, *_, durable, _ = dev.menu_log(0)
    code, _, _, lines = menu_log.live(dev, durable) if not code else (code, 0, 0, [])
    if lines:
        out('Not written to the OP-XY yet (this boot, from RAM):')
    for line in lines:
        out('  ' + line)


def logs(args, out=print, connect=None):
    def work(dev, detail):
        _, read = copy_new(dev, Path(args.out), out)
        newest_os_log(read, out, getattr(args, 'all', False), last_dev())
        menu_tail(dev, read, out, getattr(args, 'all', False))
        return 0

    return session('xyf logs', args, work, out, connect or checked_connect)


# -- xyf settings ---------------------------------------------------------------------------------------
def settings(args, out=print, connect=None):
    """Lists the OP-XY's settings, or sets one (args.change: set NAME VALUE), as its Settings pages do. USB mode MTP
    turns serial off, so it needs --yes."""
    from xy_forever import device_settings as ds

    name = 'xyf settings'
    change = list(args.change)
    if change and change[0] == 'set':
        change = change[1:]
    if change and len(change) != 2:
        out(
            '%s: refused: give a setting and its value: xyf settings set NAME VALUE (xyf settings -h lists them)' % name
        )
        return 2
    if change:
        try:
            s = ds.setting(change[0])
            index = ds.value_index(s, change[1])
        except ds.Refused as error:
            out('%s: refused: %s' % (name, error))
            return 2
        if (s['name'], s['values'][index]['word']) == ds.MTP_ONLY and not args.yes:
            out('%s: refused: %s Add --yes to do it.' % (name, ds.SERIAL_OFF_WARNING))
            return 2

    def work(dev, detail):
        if change:
            try:
                ds.change(dev, s['name'], s['values'][index]['word'])
            except ds.Refused as error:
                out('%s: refused: %s' % (name, error))
                return 2
            v = s['values'][index]
            out('%s: %s is now %s%s' % (name, s['label'], v['label'], ': ' + v['doc'] if v['doc'] else ''))
            if (s['name'], v['word']) == ds.MTP_ONLY:
                out('%s: %s' % (name, ds.SERIAL_OFF_WARNING))
            return 0
        code, fields = ds.read(dev)
        if code:
            out('%s: failed: the OP-XY answered %s' % (name, P.status_name(code)))
            return 1
        for line in ds.lines(fields):
            out(line)
        return 0

    return session(name, args, work, out, connect or checked_connect)


# -- xyf old-mods ---------------------------------------------------------------------------------------
def old_mods(args, out=print, connect=None):
    """Finds the mod files an older Open-XY install left in content/; --remove deletes them."""
    from xy_forever import old_mods as om

    name = 'xyf old-mods'

    def work(dev, detail):
        try:
            old, folders, changed = (om.remove if args.remove else om.find)(dev, om.published())
        except Refused as error:
            out('%s: failed: %s' % (name, error))
            return 1
        for path in old or folders:
            detail('content/' + path)
        if not old and not folders:
            out('%s: no unused files from an older Open-XY' % name)
        elif args.remove:
            out('%s: removed %s' % (name, om.counted(old, folders)))
        else:
            out(
                '%s: an older Open-XY left %s that nothing uses. --remove deletes them.'
                % (name, om.counted(old, folders))
            )
        if changed:
            out('%s: %d changed file%s stay%s' % (name, changed, *(('', 's') if changed == 1 else ('s', ''))))
        return 0

    return session(name, args, work, out, connect or checked_connect)


# -- the command line ---------------------------------------------------------------------------------
def parser():
    p = argparse.ArgumentParser(
        prog='xyf',
        description='Try a build once or save it as the startup firmware with dev --persist.',
        epilog='Each command that talks to the OP-XY waits for the XY Forever menu; when the OP-XY is off or running '
        'its OS it says once: "Power the OP-XY off, then on holding PLAY (let go at the logo)" (dev and menu first ask '
        'its OS over USB MIDI to restart into the menu, on macOS or Windows with python-rtmidi). Exit codes: 0 done '
        '(dev: the build booted), 1 failed, 2 refused, 130 stopped. More: https://pypi.org/project/xy-forever/',
    )
    p.add_argument(
        '--version',
        action='version',
        version='xyf %s (XY Forever protocol %s)' % (version(), speaks()),
    )
    sub = p.add_subparsers(dest='command', required=True, metavar='COMMAND')
    r = sub.add_parser('recovery', help='check and preserve stock OS 1.2.1 and its factory files')
    r.add_argument('file', nargs='?', type=Path, help='original 1.2.1 .tfw or verified OS-only .ldr backup')
    s = sub.add_parser(
        'stock-os',
        help="copy the stock OS 1.2.1 os.ldr from the OP-XY's library, for sdk.py build --stock-os",
        description="Copy the stock OS 1.2.1 os.ldr from the OP-XY's own library (the entry whose SHA-256 is OS "
        "1.2.1's), checked, to OUT (default: %s, where xyf dev looks for it)." % default_stock(),
    )
    s.add_argument('out', nargs='?', type=Path, help='the file or folder to write it to')
    a = sub.add_parser(
        'add',
        help='add a firmware .tfw or Open-XY .zip to the firmware library',
        description='Add an OP-XY firmware .tfw (unpacked at once, else at the next start) or an Open-XY builder .zip. XY Forever '
        'manages its content automatically when you switch to or from it.',
    )
    a.add_argument('archive', type=Path, help='an OP-XY firmware .tfw or Open-XY .zip')
    a.add_argument('--startup', action='store_true', help='also pick this .tfw as the startup firmware')
    a.add_argument('--name', help='display name for a new firmware (default: Open-XY)')
    a.add_argument(
        '--replace',
        metavar='ID',
        help='replace an existing added firmware entry in place (keeps the name you gave it; re-switches content if active)',
    )
    d = sub.add_parser(
        'dev',
        help='boot a build once, or save it with --persist',
        description='Upload the firmware and content from sdk.py build or an Open-XY .zip. By default the next plain '
        'start returns to the saved setup. With --persist the build stays selected in Firmware until you change it.',
    )
    d.add_argument(
        'folder',
        type=Path,
        help='the build folder (sdk.py build --out BUILD), an Open-XY .zip, or an os.ldr; with --watch, the folder '
        'new builds appear in',
    )
    d.add_argument(
        '--persist',
        action='store_true',
        help='save this build and its content as the startup firmware without changing when the menu opens',
    )
    d.add_argument(
        '--name',
        help='the name the build has in the menu (default: Development build (xyf), with --persist Development A, B '
        'or C). Each push writes the name anew: give it again to keep it',
    )
    d.add_argument(
        '--watch',
        action='store_true',
        help='watch FOLDER until Ctrl-C. When builds arrive, boot the newest and, with --persist, save it for startup',
    )
    d.add_argument(
        '--sdk', type=Path, metavar='DIR', help='your Open-XY checkout, for its profile (default: the current folder)'
    )
    d.add_argument(
        '--stock-os', type=Path, metavar='FILE', help='the stock OS 1.2.1 os.ldr (default: where stock-os writes it)'
    )
    lg = sub.add_parser(
        'logs',
        help="copy the OS's logs and XY Forever's reports, and print the tails of the OS's newest log and the menu's log",
        description="Copy the OS's logs (%s, one per OS start) and XY Forever's reports of the last boot (%s) that "
        "are new since the last run into --out, then print the last %d lines of the OS's newest log (its last start) "
        'and say whether that start was the last xyf dev boot on this computer. After xyf menu, that log ends with '
        '"[close log file]" (the OS\'s own restart; "got request to reboot..." just before it only sometimes).'
        % (OS_LOGS, REPORTS, TAIL),
    )
    lg.add_argument('--out', type=Path, default=Path('xyf-logs'), help='where they go (default: ./xyf-logs)')
    lg.add_argument('--all', action='store_true', help="print every line of the OS's newest log, not only its tail")
    m = sub.add_parser(
        'menu',
        help='back to the XY Forever menu with no hands, after xyf dev booted a build',
        description='Ask the running OS to restart into XY Forever over USB MIDI on macOS or Windows '
        '(python-rtmidi required on Windows). With no matching port or OS response, follow the power-on '
        'instructions. Use --verbose to see the reason.',
    )
    from xy_forever import device_settings

    st = sub.add_parser(
        'settings',
        help="list the OP-XY's settings, or change one as its Settings pages do",
        description="With no arguments, list the OP-XY's settings and what each value does. With set NAME VALUE, "
        'change one: in effect at once, and saved by the OP-XY a moment later. NAME and VALUE as below (or as the '
        "OP-XY's Settings pages name them).",
        epilog=device_settings.help_text(),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    st.add_argument('change', nargs='*', metavar='set NAME VALUE', help='the setting to change and its new value')
    st.add_argument(
        '--yes', action='store_true', help='needed for usb mtp_only, which turns serial off (no tool reaches the OP-XY)'
    )
    o = sub.add_parser(
        'old-mods',
        help='find the mod files an older Open-XY install left on the OP-XY, or remove them',
        description='Find the files older Open-XY installs copied into content/ that no firmware in the library uses. '
        'Only files exactly as Open-XY published them count: changed ones stay. --verbose names each file.',
    )
    o.add_argument('--remove', action='store_true', help='delete them, and the folders left empty')
    for command in (s, a, d, lg, m, st, r, o):
        command.add_argument(
            '--wait', type=float, default=600.0, metavar='S', help='seconds to wait for the OP-XY (default 600)'
        )
        command.add_argument('--verbose', action='store_true', help='also the connection and each step')
    return p


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):  # a path the console's code page lacks: replaced, never a traceback
        if hasattr(stream, 'reconfigure'):  # each line as it is said, also into a pipe (an agent's, a log's)
            stream.reconfigure(errors='replace', line_buffering=True)
    args = parser().parse_args(argv)
    commands = {'stock-os': stock_os, 'add': add_firmware_zip, 'dev': dev, 'logs': logs, 'menu': menu}
    commands |= {'settings': settings, 'recovery': stock_recovery, 'old-mods': old_mods}
    return commands[args.command](args)


if __name__ == '__main__':
    sys.exit(main())
