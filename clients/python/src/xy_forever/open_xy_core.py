"""Open-XY's core as a file of its own, /yaffs2/open-xy/core.xymod: one package of kind `core` beside modules/ and
settings.json, made for one firmware number (its manifest's `firmware`). The os.ldr of such a build only starts it: with
no core, or one for another number, it stops at its boot screen. Open-XY owns the format (its docs/core.md). The same
rules as clients/ts/src/open-xy-core.ts (open-xy-core.spec.ts)."""

from dataclasses import dataclass

from . import device_jobs, host_write, open_xy_mods
from .common import Refused

PATH = open_xy_mods.ROOT + '/core.xymod'
KIND = 'core'
MAX_FIRMWARE_NUMBER = 65535  # what manifest.json's `core` holds


@dataclass(frozen=True)
class Core:
    data: bytes
    version: str
    firmware: int  # the firmware number it was made for


def firmware_number(value):
    """value (from JSON) as a firmware number, or None."""
    return value if type(value) is int and 1 <= value <= MAX_FIRMWARE_NUMBER else None


def read(data):
    """The Core in data, a whole .xymod package; Refused when it is not one."""
    manifest, why = open_xy_mods.read_package(data)
    if why:
        raise Refused(why)
    if manifest.get('kind') != KIND:
        raise Refused("it is a mod, not Open-XY's core")
    number = firmware_number(manifest.get('firmware'))
    if manifest.get('id') != KIND or number is None:
        raise Refused('it is damaged (unreadable manifest)')
    version = manifest.get('version')
    return Core(data, version if isinstance(version, str) else '', number)


def refusal(core, numbers):
    """Why core can't go on an OP-XY whose library has Open-XYs of these firmware numbers, or None."""
    if core.firmware in numbers:
        return None
    if not numbers:
        return 'no Open-XY in your library uses a core of its own: add the whole Open-XY .zip'
    held = ' and '.join(str(n) for n in sorted(set(numbers)))
    return 'it is for Open-XY firmware %d and yours is firmware %s: add the whole Open-XY .zip' % (core.firmware, held)


def send(dev, core):
    """Writes the core unless the OP-XY holds it already: whole under another name, then renamed over the old one in one
    step (host_write.py), so a cut leaves the old core or the new one. (ok, line)."""
    code, held = open_xy_mods.file_sizes(dev, open_xy_mods.ROOT)
    if code:
        return False, 'open-xy could not be read (%s)' % device_jobs.plain(code)
    line = 'core %s' % core.version if core.version else 'the core'
    if held.get(b'core.xymod') == len(core.data) and host_write.holds(dev, PATH, core.data) == (0, True):
        return True, '%s is there already' % line
    code = host_write.put(dev, core.data, PATH, say=lambda _: None)
    if code:
        return False, 'core.xymod could not be written (%s)' % device_jobs.plain(code)
    return True, '%s sent' % line


def add(dev, core, entries, out=print, detail=lambda line: None):
    """`xyf add core.xymod`: entries is the library ([(id, fields)]). The exit code."""
    why = refusal(core, [fields['core'] for _, fields in entries if 'core' in fields])
    if why:
        raise Refused(why)
    phases = device_jobs.Phases(out, 'xyf add', detail)
    try:
        return 0 if phases.run('core', lambda: send(dev, core)) else 1
    finally:
        phases.total()
