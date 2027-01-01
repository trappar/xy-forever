"""The mods of an Open-XY ZIP tried once (`xyf dev ZIP`), kept apart from the ones on the OP-XY. They go to a folder of
their own, which XY Forever swaps with open-xy/ for that one start and back at the next, whatever ended the test
(docs/architecture/boot/dev-mods.md). It stays on the OP-XY, so the next run sends only what changed. The one file written
in open-xy/ is state.json, where the build's mods get the numbers its projects use."""

import json

from . import device_jobs, host_write, open_xy_mods
from . import usb_proto as P
from .common import Refused
from .transport import unless_busy

SINCE = (1, 59)  # the protocol whose menu.converge mode 2 swaps the folders
TEST, OWN = '/yaffs2/xy-forever/open-xy-test', '/yaffs2/xy-forever/open-xy-own'
MODULES, LOGS, SETTINGS = TEST + '/modules', TEST + '/logs', TEST + '/settings.json'
WHOLE = open_xy_mods.UNLIMITED  # the owner's settings are only read here, however many mods are on in them
UNFINISHED = ('starting.json', 'starting-gui.json')  # of LOGS: a last test's starts, which would keep the mods off


def apart(dev):
    """Whether this OP-XY swaps the folders."""
    return tuple(int(part) for part in dev.hello_info.proto.split('.')[:2]) >= SINCE


def settings(dev, mods, interface):
    """settings.json for the test: the OP-XY's options, and the build's mods alone, all on. Refused when it is too much
    for an Open-XY that offers interface, or while the last test's set is still in open-xy/ (the menu could not swap it
    back)."""
    code, _ = unless_busy(dev, lambda: dev.list_dir(OWN))
    if code != P.ids.S_NOT_FOUND:
        raise Refused("the last test's mods are still in place: restart the OP-XY into its menu, then try again")
    _, base, _ = open_xy_mods._contract(dev, open_xy_mods.SETTINGS, open_xy_mods._settings_whole)
    value = json.loads(open_xy_mods.merge_settings(base, (), WHOLE) or open_xy_mods.older_settings(base, (), WHOLE))
    value['modules'] = {i: entry for i, entry in value['modules'].items() if i in mods}
    return open_xy_mods.merge_settings(json.dumps(value).encode(), mods, interface)


def _clear(dev, mods):
    """Deletes what the last test left that this one must not find: mods it doesn't have, crash records, unfinished
    starts. (ok, line)."""
    keep = {MODULES: {i + '.xymod' for i in mods}, TEST: {'settings.json'}}
    for folder in (MODULES, LOGS, TEST):
        code, entries = unless_busy(dev, lambda folder=folder: dev.list_dir(folder))
        if code and code != P.ids.S_NOT_FOUND:
            return False, "the last test's mods could not be read (%s)" % device_jobs.plain(code)
        for kind, _, raw in [] if code else entries:
            name = raw.decode('utf-8', 'replace')
            if kind or (name not in UNFINISHED if folder == LOGS else name in keep[folder]):
                continue
            path = '%s/%s' % (folder, name)
            code, _ = unless_busy(dev, lambda path=path: dev.change(P.ids.DELETE_FILE, path))
            if code and code != P.ids.S_NOT_FOUND:
                return False, '%s could not be deleted (%s)' % (path.removeprefix('/yaffs2/'), device_jobs.plain(code))
    return True, ''


def turn_on(dev, mods, numbers, data):
    """Once the packages are there: the mods' numbers, then data (settings()). (ok, line)."""
    ok, line = open_xy_mods.keep_numbers(dev, numbers)
    if ok:
        ok, line = _clear(dev, mods)
    if not ok:
        return ok, line
    if open_xy_mods._read(dev, SETTINGS) != data:
        code = host_write.put(dev, data, SETTINGS, say=lambda _: None)
        if code:
            return False, 'the mod settings could not be written (%s)' % device_jobs.plain(code)
    return True, 'mods for this test: %d; those on the OP-XY stay as they are' % len(mods)
