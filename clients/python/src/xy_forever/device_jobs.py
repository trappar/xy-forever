"""The device's jobs and its converge sequence over USB: job.status (a content switch, a pack import, a boot plan's
steps), job.cancel and menu.converge, with the waits and plain words the host tools share (xyf-host startup and
boot, xyf add, xyf dev, the device scripts)."""

import hashlib
import struct
import time

from . import transport
from . import usb_proto as P
from .startup_ready import wait_startup_ready

# -- jobs (job.status, job.cancel) ----------------------------------------------------------------------
PHASES = ('idle', 'inputs', 'link', 'patch', 'content', 'write', 'verify', 'finish', 'done', 'failed', 'cancelled')
ERRORS = (
    'none',
    'argument',
    'path',
    'region',
    'open',
    'read',
    'truncated',
    'size',
    'list',
    'unlisted',
    'sha256',
    'info',
    'base',
    'linker',
    'patch',
    'content',
    'write',
    'rename',
    'verify',
    'cancelled',
    'image',
    'link',
    'catalog',
)
DONE, FAILED, CANCELLED = 8, 9, 10
TMP = '/yaffs2/xy-forever/tmp'
STALL = 90.0  # wait gives up when the job's step count has not moved for this long
SERVED = 60.0  # served then waits this long at most for file commands to be served again
# 193 (device, build 192 after an OS crash: the first job.status went unanswered): B answers job.status
# between its requests to A, and one request may take up to write_patience_ms (60 s, the default's write;
# a file request's bound is change_ms, 45 s). wait asks again after a timeout until no answer came this long.
QUIET = 65.0


def job_status(dev, job=0):
    """(status, {field: value} with detail as text, or None)."""
    code, body = dev.call(
        P.ids.JOB_STATUS, struct.pack('<I', job), timeout=P.ids.COMMANDS[P.ids.JOB_STATUS]['timeout_ms'] / 1000.0
    )
    _, fields = P.decode_reply(P.ids.JOB_STATUS, struct.pack('<I', code) + body)
    if fields is not None:
        fields['detail'] = bytes(fields['detail']).split(b'\0', 1)[0].decode('ascii', 'replace')
        # 1.35: the boot plan's step of steps and its label (absent from older devices: no plan)
        fields.setdefault('plan_step', 0)
        fields.setdefault('plan_steps', 0)
        fields['plan_label'] = bytes(fields.get('plan_label') or b'').split(b'\0', 1)[0].decode('utf-8', 'replace')
    return code, fields


def describe(f):
    error = ERRORS[f['error']] if f['error'] < len(ERRORS) else str(f['error'])
    plan = '[%d/%d %s] ' % (f['plan_step'], f['plan_steps'], f['plan_label']) if f.get('plan_steps') else ''
    return plan + '%s %d%s%s, %.1f s, %d steps%s%s' % (
        PHASES[f['phase']] if f['phase'] < len(PHASES) else f['phase'],
        f['done'],
        '/%d' % f['total'] if f['total'] else '',
        (' (%s %d %s)' % (error, f['code'], f['detail'])) if f['error'] else '',
        f['elapsed_ms'] / 1000.0,
        f['steps'],
        ', longest pass %d ms' % f['longest_ms'],
        ', leftovers may remain' if f['debris'] else '',
    )


def wait(dev, job, out=print, poll=0.5, sleep=None, clock=time.monotonic):
    """Polls job.status until the job is final; prints each change of phase. The final fields, or None
    when the job vanished (not_found) or stalled STALL seconds. A job.status without an answer is asked
    again until none came for QUIET seconds (then TimeoutError). sleep: the pause between polls (default: the
    device's own, transport.pause)."""
    sleep = sleep or (lambda s: transport.pause(dev.t, s))
    shown, steps, moved = None, -1, clock()
    answered, silent = clock(), False
    while True:
        try:
            code, f = job_status(dev, job)
        except TimeoutError:  # 193: B inside one long request to A: ask again
            if clock() - answered > QUIET:
                raise
            if not silent:
                out('job %d: no answer yet (storage is busy); asking again for up to %d s' % (job, QUIET))
            silent = True
            continue
        answered, silent = clock(), False
        if code:
            out('job %d: %s' % (job, P.status_name(code)))
            return None
        if f['steps'] != steps:
            steps, moved = f['steps'], clock()
        if f['phase'] != shown or f['phase'] in (DONE, FAILED, CANCELLED):
            shown = f['phase']
            out('job %d: %s' % (job, describe(f)))
        if f['phase'] in (DONE, FAILED, CANCELLED):
            return f
        if clock() - moved > STALL:
            out('job %d: no progress for %d s (steps %d); stopped waiting' % (job, STALL, steps))
            return None
        sleep(poll)


def served(dev, out=print, poll=0.25, sleep=None, clock=time.monotonic):
    """When a job ends, B closes A's write window (op 9; yaffs's checkpoint took up to about 17 s on
    the device) while USB keeps answering; file commands answer busy until it is closed. Lists tmp/ until
    the answer is not busy: that status (0 or not_found: served), or None after SERVED seconds."""
    sleep = sleep or (lambda s: transport.pause(dev.t, s))
    start = clock()
    while True:
        code = dev.list_page(TMP)[0]
        if code != P.ids.S_BUSY:
            if clock() - start >= 1.0:
                out('storage window closed %.1f s after the job ended' % (clock() - start))
            return code
        if clock() - start > SERVED:
            out('file commands still busy %d s after the job ended' % SERVED)
            return None
        sleep(poll)


# -- the converge sequence (menu.converge) --------------------------------------------------------------
CONVERGE = P.ids.COMMANDS[P.ids.MENU_CONVERGE]
REPORT, SAVED, ONCE, IMPORT = 0, 1, 2, 4  # menu.converge modes
ENDED, BOOTING = 2, 3  # its states (0 idle, 1 running)
POWER = 'power the OP-XY off, then on holding PLAY (let go at the logo)'  # said once when it is not at the menu
READY_S = 120.0  # how long to wait for its storage (the start's recovery scan; a full yaffs scan can take tens of s)
BUSY_S = 60.0  # a request answered busy is sent again this long (A's write window closing after a write)
PLAIN = {  # the device's refusals, in plain words
    'busy': 'the OP-XY is busy (a content change or a saved change runs, or its menu asks to repair content):'
    ' try again when its menu is idle',
    'link': 'XY Forever has lost its storage link: turn the OP-XY off and on again',
    'not_found': 'the entry is not in the library',
    'state': 'the entry is incomplete (no os.ldr) or marked for deletion',
    'unsupported': 'this XY Forever is too old for this: update it',
    'declined': 'the OP-XY did not allow this computer (Ask before USB control)',
}


def plain(code):
    name = P.status_name(code)
    return PLAIN.get(name, name)


def converge_request(mode, entry='', *, token=b''):
    """Mode 3 confirms the request and the most recently closed package session together."""
    body = struct.pack('<II', 1, mode) + entry.encode('ascii') + b'\0'
    return body + hashlib.sha256(body + token).digest()


def converge(dev, mode, entry='', *, token=b''):
    """(status, {version, state, job, reason} or None) of one menu.converge."""
    code, body = dev.call(
        P.ids.MENU_CONVERGE, converge_request(mode, entry, token=token), timeout=CONVERGE['timeout_ms'] / 1000.0
    )
    _, fields = P.decode_reply(P.ids.MENU_CONVERGE, struct.pack('<I', code) + body)
    return code, fields


def patient(dev, request, timeout=BUSY_S, clock=time.monotonic):
    """request() -> (status, ...), sent again while the device answers busy (paused between), for timeout at most."""
    start = clock()
    while True:
        answer = request()
        if answer[0] != P.ids.S_BUSY or clock() - start > timeout:
            return answer
        transport.pause(dev.t, 0.25)


class Booting(Exception):
    """The menu is starting a boot (m4: its plan, then the OS) and answers only what follows one."""


def ready(dev, text, timeout=READY_S):
    """Waits until the menu's start-up storage work is done (storage.space answers ok, not busy); Booting when the menu
    is starting a boot."""

    def probe(remaining):
        code = dev.call(P.ids.STORAGE_SPACE, struct.pack('<I', 1), timeout=min(remaining, 15.0))[0]
        if code == P.ids.S_BOOTING:
            raise Booting()
        if code == P.ids.S_BUSY:
            transport.pause(dev.t, 0.25)
        return code

    wait_startup_ready(text, probe, timeout)


def follow(dev, detail=print, poll=0.25, sleep=None):
    """Follows the boot once (menu.converge mode 0; job.status of its content switch) until USB goes away: (True, '').
    The menu staying: (False, why in plain words)."""
    sleep = sleep or (lambda s: transport.pause(dev.t, s))
    shown = None
    while True:
        try:
            code, f = converge(dev, REPORT)
            if code in (P.ids.S_BUSY, P.ids.S_BOOTING):  # a running boot refuses an untrusted host (Confirm on)
                sleep(poll)
                continue
            if code:
                return False, plain(code)
            if f['state'] == ENDED:
                return False, 'the OP-XY stayed in its menu: %s' % (f['reason'] or 'no reason given')
            if f['state'] == BOOTING:
                return True, ''
            if f['job']:
                code, j = job_status(dev, f['job'])
                if not code and j['phase'] != shown:
                    shown = j['phase']
                    detail('job %d (content): %s' % (f['job'], describe(j)))
        except (OSError, TimeoutError):  # USB went away: the menu closed to start it
            return True, ''
        sleep(poll)


class Phases:
    """A command's steps: each step's outcome as one line under the command's name (name: what came of it); its
    timing, and the total, in the details (--verbose)."""

    def __init__(self, out, name, detail=lambda line: None):
        self.out, self.name, self.detail, self.start = out, name, detail, time.monotonic()

    def run(self, step, fn):
        """fn() -> (value, note): prints the note (if any) and the step's time, returns the value."""
        t = time.monotonic()
        value, note = fn()
        self.detail('[%s] %.2f s' % (step, time.monotonic() - t))
        if note:
            self.out('%s: %s' % (self.name, note))
        return value

    def total(self):
        self.detail('total %.2f s' % (time.monotonic() - self.start))
