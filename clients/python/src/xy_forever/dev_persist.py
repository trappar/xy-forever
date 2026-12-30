"""xyf dev --persist. A verified package in a spare slot, then a device-owned save and readback.

The menu saves the base and installs its content through its own journal; a user image (not an Open-XY build:
dev_entry.entry_kind) boots as given, so its save leaves the content as it is. The host never writes a state slot,
configuration, settings or content directory. A lost connection before confirmation is an error, even after commit.
"""

import ctypes
import hashlib
import plistlib
import subprocess
import sys
import time
from pathlib import Path
from xml.parsers.expat import ExpatError

from . import dev_entry, device_client, device_jobs, native_json, no_device, package_records, package_store
from . import usb_proto as P
from .common import sha256_hex
from .device_client import SLOTS, current_state
from .xyf_entry import read_files_sha256

SAVE = 3  # menu.converge mode 3
BUILDS = ('xyf-keep-a', 'xyf-keep-b', 'xyf-keep-c')
ROOT = package_store.ROOT
CONFIG = ROOT + '/config.json'
SETTINGS = ROOT + '/settings.json'
MARK = ROOT + '/converged.json'


def windows_units(ids):
    # Count physical devices, not the CDC, MTP or audio interfaces (&MI_*) of a composite.
    return sum(item.upper().startswith(('USB\\VID_2367&PID_0021\\', 'USB\\VID_2367&PID_8021\\')) for item in ids)


def mac_units(data):
    # The IOUSB plane lists physical devices, including those below hubs, without their separate interfaces.
    root = plistlib.loads(data)  # ioreg -a: one dict at the root (the plane), or a list of them
    pending = [root] if isinstance(root, dict) else list(root)
    count = 0
    while pending:
        node = pending.pop()
        if node.get('idVendor') == P.ids.TRANSPORT['usb_vendor_id'][0] and node.get('idProduct') in (0x0021, 0x8021):
            count += 1
        pending.extend(node.get('IORegistryEntryChildren', []))
    return count


def single_usb_unit():
    """Another OP-XY in the OS may have no serial port. See docs/hardware/usb-identity.md."""
    no_device.refuse('OP-XY device inventory')
    if sys.platform == 'win32':
        # Config Manager's present USB devices. No MIDI backend required for manual menu access.
        ids = ctypes.create_unicode_buffer(65536)
        flags = 0x001 | 0x100  # CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT
        if ctypes.WinDLL('cfgmgr32').CM_Get_Device_ID_ListW('USB', ids, len(ids), flags):
            return False
        return windows_units(ids[:].rstrip('\0').split('\0')) == 1
    if sys.platform == 'darwin':
        # As in scripts/device/usb_timeline.py, count USB devices independently of user-editable MIDI names.
        try:
            result = subprocess.run(['/usr/sbin/ioreg', '-p', 'IOUSB', '-l', '-a'], capture_output=True, timeout=2)
            return result.returncode == 0 and mac_units(result.stdout) == 1
        except (subprocess.TimeoutExpired, plistlib.InvalidFileException, ExpatError, ValueError):
            return False
    if sys.platform.startswith('linux'):
        units = 0
        for path in Path('/sys/bus/usb/devices').iterdir():
            if ':' not in path.name and (path / 'idVendor').read_text().strip() == '2367':
                units += (path / 'idProduct').read_text().strip() in ('0021', '8021')
        return units == 1
    return False


def check_target(port):
    if device_client.SIM:
        return
    try:
        if device_client.device_ports() == [port] and single_usb_unit():
            return
    except OSError as error:
        raise dev_entry.Refused('could not check for other OP-XY devices (%s)' % error) from None
    raise dev_entry.Refused('connect only the intended OP-XY before using --persist')


def default(session):
    state = current_state({path: session.read(path, optional=True) for path in SLOTS})
    if not state or not state[2].get('default'):
        raise dev_entry.Refused('no valid startup firmware. Finish setup first')
    return state[2]['default']


def spare(session):
    """Rotate A, B, C. The saved and installed entries are protected even during a one-shot trial. (active, slot, the
    content state record as found: a user image's save leaves it unchanged)."""
    active = default(session)
    config = session.read(CONFIG, optional=True)
    if config is None:
        config = session.read(CONFIG + '.old', optional=True)
    if config is not None:
        desired = native_json.config_read(config)['desired']
        if desired['base'] != active or desired.get('deleted'):
            raise dev_entry.Refused('apply or undo pending firmware and pack changes before --persist')
    mark_data = session.read(MARK, optional=True)
    if config is not None or mark_data is not None:
        mark = native_json.parse(mark_data, native_json.CONVERGED_SCHEMA) if mark_data is not None else {}
        if mark.get('inputs') != sha256_hex(config or b'') or mark.get('default') != active:
            raise dev_entry.Refused('boot the saved setup to apply pending changes before --persist')
    for path in (ROOT + '/job.json', ROOT + '/job.json.old', dev_entry.CONTENT_STATE + '.old'):
        if session.read(path, optional=True) is not None:
            raise dev_entry.Refused('finish the interrupted content change before --persist')
    state = session.read(dev_entry.CONTENT_STATE, optional=True)
    head = native_json.content_state_head(state) if state is not None else {'state': 'official'}
    if not head or head.get('state') not in ('installed', 'official'):
        raise dev_entry.Refused('content needs repair before --persist')
    slot = BUILDS[(BUILDS.index(active) + 1) % len(BUILDS)] if active in BUILDS else BUILDS[0]
    if head.get('entry') == slot:
        raise dev_entry.Refused('the spare build is in use. Boot the saved firmware first')
    entries = session.entries(package_store.LIBRARY)
    matches = [(kind, raw) for kind, _, raw in entries if raw.lower() == slot.encode()]
    if matches and matches != [(1, slot.encode())]:
        raise dev_entry.Refused('the spare library name is already in use')
    if matches:
        # Never reuse an unrelated library entry just because its directory has the same name.
        record = session.read(package_store.LIBRARY + '/' + slot + '/' + package_records.NATIVE)
        if package_records.parse(record).get('source') != 'xyf-persist':
            raise dev_entry.Refused('%s is already used by another firmware' % slot)
    elif sum(kind == 1 for kind, _, _ in entries) >= dev_entry.LIBRARY_MAX:
        raise dev_entry.Refused('the firmware library is full')
    name = dev_entry.slot_name(slot)
    for kind, _, raw in entries:  # names are unique, case aside, as the website keeps them (firmware.ts)
        if kind != 1 or raw.lower() == slot.encode():
            continue
        record = session.read(
            package_store.LIBRARY + '/' + raw.decode('utf-8', 'replace') + '/' + package_records.NATIVE, optional=True
        )
        try:
            other = package_records.parse(record).get('name', '') if record is not None else ''
        except ValueError:
            continue
        if other.lower() == name.lower():
            raise dev_entry.Refused('another firmware is named %s: rename or delete it before --persist' % other)
    return active, slot, state


def check(dev):
    """Refuses, before anything is written, what stage() would refuse."""
    package_store.library(dev)  # an entry that is away is put back first
    with package_store.Session(dev, sweep=False) as session:
        spare(session)


def stage(dev, image, content, kind, name=None):
    """Keep the current selection intact. Fully stage and verify every file, even on a repeated push."""
    with package_store.Session(dev) as session:
        active, slot, state = spare(session)
        files = dev_entry.entry_files(image, content, kind, slot=slot, name=name)
        session.replace(package_store.LIBRARY + '/' + slot, files)
    return (slot, session.token, state), '%s staged and verified. Previous firmware: %s' % (slot, active)


ALWAYS = (
    'xyf dev: menu at power-on is "always", so the menu opens at power-on and m4 boots the saved build; '
    'set it to "play held" (Settings, start-up) to start the build without the menu'
)


def menu_always(dev):
    """Whether Menu at power-on is Always. A save never changes it. Between renames the .old record holds it."""
    for path in (SETTINGS, SETTINGS + '.old'):
        code, data = dev.read_file(path)
        if code == P.ids.S_NOT_FOUND:
            continue
        return not code and native_json.parse(data, native_json.SETTINGS_SCHEMA).get('power_on') == 'always'
    return False


def save(dev, slot, token, detail):
    code, _ = package_store.unless_busy(dev, lambda: device_jobs.converge(dev, SAVE, slot, token=token))
    if code:
        return False, 'refused: ' + device_jobs.plain(code)
    last = None
    deadline = time.monotonic() + 600
    for _ in range(2400):  # bound both elapsed time and polls (including simulated device time)
        if time.monotonic() >= deadline:
            break
        code, report = device_jobs.converge(dev, device_jobs.REPORT)
        if not code:
            if report['state'] == device_jobs.ENDED:
                return False, report['reason'] or 'the startup change failed'
            if report['state'] == 0:
                return True, 'startup change finished'
            if report['state'] == device_jobs.BOOTING:
                return False, 'unexpected boot before verification'
            if report['job'] != last:
                last = report['job']
                detail('saving startup firmware (job %d)' % last)
        elif code != P.ids.S_BUSY:
            return False, device_jobs.plain(code)
        device_jobs.transport.pause(dev.t, 0.25)
    return False, 'save unconfirmed. Inspect Firmware before retrying'


def verify(dev, slot, image, content, kind, state):
    """The default alone is insufficient. A cold start checks the configuration and its fingerprint too. state: the
    content state record before the save, which a user image's save leaves as it is."""
    with package_store.Session(dev, sweep=False) as session:
        config = session.read(CONFIG)
        base = native_json.config_read(config)['desired']['base']
        mark = native_json.parse(session.read(MARK), native_json.CONVERGED_SCHEMA)
        if (
            base != slot
            or default(session) != slot
            or mark.get('default') != slot
            or mark.get('inputs') != sha256_hex(config)
        ):
            return False, 'the saved setup and startup firmware do not match the uploaded build'
        # The catalog is hashed live below. The installed record lists every other asset, in order.
        assets = [(name, sha256_hex(content[name])) for name in sorted(content) if name != 'op1_factory.json']
        if kind == dev_entry.KIND_CUSTOM:
            expected = state
        elif content:
            expected = native_json.content_state('installed', slot, assets)
        else:
            expected = native_json.content_state('official')
        if (
            session.read(dev_entry.CONTENT_STATE, optional=True) != expected
            or session.read(dev_entry.CONTENT_STATE + '.old', optional=True) is not None
        ):
            return False, 'installed content does not match the saved build'
        folder = package_store.LIBRARY + '/' + slot + '/'
        manifest = session.read(folder + package_records.NATIVE)
        fields = package_records.parse(manifest)
        if (
            fields.get('source') != 'xyf-persist'
            or fields.get('sha256') != sha256_hex(image)
            or fields.get('kind') != kind
        ):
            return False, 'the saved firmware manifest changed'
        listed = {path: sha for sha, path in read_files_sha256(session.read(folder + 'files.sha256'))}
        if listed.get(package_records.NATIVE) != sha256_hex(manifest):
            return False, 'the saved manifest failed readback'
        want = {'os.ldr': image, **{'content/' + name: data for name, data in content.items()}}
        if set(listed) != set(want) | {package_records.NATIVE}:
            return False, 'the published file list changed'
        for path, data in want.items():
            location = '/yaffs2/' if path.startswith('content/') else folder
            digest = hashlib.sha256(data).digest()
            if listed[path] != digest.hex() or session.sha256(location + path, len(data)) != digest:
                return False, 'readback differs: ' + path
    if kind == dev_entry.KIND_CUSTOM:
        return True, '%s selected for startup: it %s' % (slot, dev_entry.AS_GIVEN)
    return True, '%s selected for startup with verified content' % slot


def boot(dev, always):
    code, _ = package_store.unless_busy(dev, lambda: dev.call(P.CONTINUE))  # busy while a save ends
    if code:
        return False, device_jobs.plain(code)
    booted, why = device_jobs.follow(dev, detail=lambda _: None)  # the saved plan runs first, as m4's
    if not booted:
        return False, why
    return True, 'boot requested' if always else 'boot requested; hold PLAY at power-on to switch firmware'


def run(dev, image, content, kind, out=print, detail=lambda line: None, name=None):
    phases = device_jobs.Phases(out, 'xyf dev', detail)
    try:
        slot, token, state = phases.run('push', lambda: stage(dev, image, content, kind, name))
        saved = phases.run('save', lambda: save(dev, slot, token, detail))
        if not (saved and phases.run('verify', lambda: verify(dev, slot, image, content, kind, state))):
            return 1
        always = menu_always(dev)
        if not phases.run('boot', lambda: boot(dev, always)):
            return 1
        if always:
            out(ALWAYS)
        return 0
    except (OSError, ValueError) as error:
        out('xyf dev: startup not confirmed (%s); check Firmware before trying again' % error)
        return 1
    finally:
        phases.total()
