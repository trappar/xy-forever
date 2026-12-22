"""Preserve stock recovery sources on the OP-XY without changing the installed firmware or startup."""

import struct

from . import dev_entry, device_jobs, host_write, package_store
from . import usb_proto as P
from .common import Refused, sha256_hex

# Exact bytes of the original opxy_firmware_1_2_1.tfw. The outer version is only a preview.
ARCHIVE_SHA256 = '23ef2b1ddd4e6aa1d7926d79f4c0b6df2583575959109d6f1293b5f92f787fbb'
# OS 1.2.1's content.sha256 with every factory file as shipped (target/menu/usb_menu.hpp official_list_sha256).
LIST_SHA256 = '93cca07027e1f619fb00ed96475fd62b5ec0903663e4ae2c1b8c4a7e6cb548ff'
ARCHIVE = package_store.ROOT + '/inbox/recovery-121.tfw'
BACKUP = package_store.ROOT + '/recovery/backup.ldr'
OS = package_store.ROOT + '/recovery/os.ldr'


def supported(dev):
    peer = getattr(dev, 'hello_info', None)
    return peer is not None and not peer.pre_v1 and peer.answers(P.ids.RECOVERY)


def source(data):
    """The destination of an exact local original. Reject a bad file before connecting or writing."""
    digest = sha256_hex(data)
    if digest == ARCHIVE_SHA256:
        return ARCHIVE
    if digest == dev_entry.STOCK_SHA256:
        return BACKUP
    raise Refused('choose the original OP-XY 1.2.1 .tfw or a verified OS 1.2.1 .ldr backup. Nothing was sent.')


def _request(dev, mode):
    code, raw = package_store.unless_busy(dev, lambda: dev.call(P.ids.RECOVERY, struct.pack('<I', mode)))
    package_store.check(code, 'boot.recovery')
    _, fields = P.decode_reply(P.ids.RECOVERY, bytes(4) + raw)
    return fields


def check(dev, detail=print):
    """Start a fresh check and return the independently verified OS and factory content results."""
    if not supported(dev):
        raise Refused('update XY Forever to check stock recovery')
    result = _request(dev, 1)
    if result['job']:
        final = device_jobs.wait(dev, result['job'], out=detail)
        if not final or final['phase'] != device_jobs.DONE:
            raise Refused('the OP-XY could not finish checking recovery. Check again.')
        result = _request(dev, 0)
    if not result['checked']:
        raise Refused('stock recovery check unfinished. Check again.')
    return bool(result['os']), bool(result['content'])


def run(dev, data=None, out=print, detail=print):
    """Supply only the missing source. An archive is processed separately at the next boot."""
    if not supported(dev):
        raise Refused('update XY Forever to check stock recovery')
    if data is not None:
        path = source(data)
        with package_store.Session(dev, sweep=False):
            code, _ = host_write.put_checked(dev, data, path, say=detail)
            package_store.check(code, 'upload ' + path)
        if path == ARCHIVE:
            out('Recovery file queued. Restart the OP-XY to unpack it, then check again.')
            return
    os, content = check(dev, detail)
    out('OS 1.2.1: %s. Factory files: %s.' % ('verified' if os else 'missing', 'verified' if content else 'incomplete'))
    if not os or not content:
        out('You can continue. Uninstall cannot fully restore stock operation. Supply the original 1.2.1 .tfw.')
