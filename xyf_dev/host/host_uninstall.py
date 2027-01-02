"""xyf-host uninstall: the OP-XY's own uninstall over USB, as its Device page and the website start it. The OP-XY says
what it can restore (boot.restore_status), the caller confirms that target, and that answer's token starts the job
(boot.uninstall_start), which checks every file before it changes anything, followed in job.status until it ends."""

import struct
import time

from xy_forever import device_jobs, package_store, transport
from xy_forever import usb_proto as P
from xy_forever.common import Refused

STOCK = 1  # boot.restore_status target: OP-XY 1.2.1 (2 the previous OS, 3 upgrade/'s)
WRITER_S = 900.0  # the boot partition's writer can hold a job.status this long (as the website waits)
KEPT = 'Stays: projects, samples and presets on the user drive, your own settings (user/) and active sound packs.'


def _status(dev, mode):
    code, raw = dev.call(P.ids.RESTORE_STATUS, struct.pack('<I', mode))
    _, fields = P.decode_reply(P.ids.RESTORE_STATUS, struct.pack('<I', code) + raw)
    if fields:
        fields['label'] = bytes(fields['label']).split(b'\0', 1)[0].decode('utf-8', 'replace')
    return code, fields


def check(dev):
    """What the uninstall can restore, by the files' names and sizes (older versions: the whole check): its fields;
    Refused with the OP-XY's own reason."""
    code, started = package_store.unless_busy(dev, lambda: _status(dev, 2))
    if code == P.ids.S_BAD_REQUEST:
        code, started = package_store.unless_busy(dev, lambda: _status(dev, 1))
    package_store.check(code, 'boot.restore_status')
    while True:
        code, found = _status(dev, 0)
        if code != P.ids.S_BUSY:
            package_store.check(code, 'boot.restore_status')
            if not found['job']:
                break
        transport.pause(dev.t, 0.25)
    if not found['checked']:
        code, job = device_jobs.job_status(dev, started['job'])
        raise Refused('the check did not finish: %s' % (P.status_name(code) if code else job['detail']))
    return found


def plan(found):
    """What the uninstall does with this check's result, in lines."""
    if found['target'] != STOCK:
        why = '1.2.1 factory files are missing' if found['os'] else 'no verified OS 1.2.1'
        return [
            'Restores: %s (%s), not stock 1.2.1.' % (found['label'], why),
            'Removes: XY Forever and everything it stored. Open-XY mod files and the dev menu setting stay.',
            KEPT,
        ]
    if not found['content']:
        return [
            'Restores: %s, without a verified factory set: edited factory files may remain.' % found['label'],
            'Removes: XY Forever and everything it stored, Open-XY mod files and their settings.',
            KEPT + ' The dev menu setting stays too.',
        ]
    return [
        'Restores: %s and all its factory files.' % found['label'],
        'Removes: XY Forever and everything it stored, Open-XY mod files and their settings, extra files in the',
        '         factory folders, os.ldr and previous-os.ldr on the system drive, the dev menu setting.',
        KEPT,
    ]


def follow(dev, job, out):
    """The job until it ends: its last fields, or None when USB went away first."""
    start, shown = time.monotonic(), None
    while True:
        try:
            code, f = device_jobs.job_status(dev, job, timeout=WRITER_S)
        except OSError, TimeoutError:
            return None
        package_store.check(code, 'job.status')
        if f['detail'] != shown:
            shown = f['detail']
            out('%6.1f s  %s' % (time.monotonic() - start, shown))
        if f['phase'] in (device_jobs.DONE, device_jobs.FAILED, device_jobs.CANCELLED):
            return f
        transport.pause(dev.t, 0.4)


def run(dev, confirmed, out=print):
    """The exit code."""
    out('Checking what the OP-XY can restore...')
    found = check(dev)
    if not found['target']:
        out('refused: %s' % ('its factory files are missing' if found['os'] else 'no OS to restore'))
        out('Supply the original 1.2.1 .tfw first: xyf-host recovery FILE --yes-write')
        return 1
    for line in plan(found):
        out(line)
    if not confirmed:
        out('DRY RUN: nothing changed. Re-run with --yes-uninstall to uninstall.')
        return 0
    code, raw = package_store.unless_busy(
        dev, lambda: dev.call(P.ids.UNINSTALL_START, struct.pack('<II', 1, found['token']))
    )
    if code == P.ids.S_REFUSED:
        # Its check still holds: then not the check but the Bluetooth chip is why.
        code, now = package_store.unless_busy(dev, lambda: _status(dev, 0))
        if not code and now['checked'] and now['token'] == found['token']:
            out(
                'refused: uninstall needs Bluetooth 1.0.1. On the OP-XY, open Device, then uninstall: it installs it first.'
            )
            return 1
        code = P.ids.S_REFUSED
    package_store.check(code, 'boot.uninstall_start')
    end = follow(dev, struct.unpack_from('<I', raw)[0], out)
    if end is None:
        out('USB went away before the uninstall said it was done: check the OP-XY screen.')
        return 1
    if end['phase'] != device_jobs.DONE:
        out('uninstall failed: %s (%s)' % (end['detail'], P.status_name(end['code'])))
        if end['code'] == P.ids.S_UNINSTALL_AGAIN:
            out("Don't restart the OP-XY. Run the uninstall again.")
        return end['code'] or 1
    out('Uninstalled. The OP-XY restarts into %s.' % found['label'])
    return 0
