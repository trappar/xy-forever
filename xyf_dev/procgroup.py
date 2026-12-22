"""Child processes that never outlive what started them.

Each child runs in its own session (so its own process group), and the whole group ends with it:
run() is subprocess.run for node, pnpm and the like (on a timeout, a failure or a normal end the
group gets SIGTERM, then SIGKILL after GRACE seconds), so a test runner's children (simulators
among them) end with the command; spawn() starts one (a simulator) without forking the caller.
tie_to_parent() makes a long-running wrapper process (`uv run -m xyf_dev.sim`) end, through
SIGTERM, when the process that started it is gone, even when that one was killed outright; its own
cleanup then ends its group (kill_group).
"""

import os
import select
import signal
import subprocess
import threading
import time

from xyf_dev import instructions

GRACE = 3.0  # s between SIGTERM and SIGKILL


def popen(argv, **kwargs):
    """subprocess.Popen in a new session: the child leads its own process group."""
    return subprocess.Popen(argv, start_new_session=True, **kwargs)


class Spawned:
    """A child spawn() started: the part of subprocess.Popen its callers use (pid, stdin, returncode, poll, wait)."""

    def __init__(self, pid, stdin):
        self.pid, self.stdin, self.returncode = pid, stdin, None
        self.cpu_s, self.instructions = (
            0.0,
            None,
        )  # its whole life's, once ended (with the children it waited for; alone)

    def _reap(self, options=0):
        if os.waitid(os.P_PID, self.pid, os.WEXITED | os.WNOWAIT | options):  # ended: still there to be counted
            self.instructions = instructions.retired(self.pid)
            _, status, used = os.wait4(self.pid, 0)
            self.cpu_s = used.ru_utime + used.ru_stime
            self.returncode = os.waitstatus_to_exitcode(status)

    def poll(self):
        if self.returncode is None:
            self._reap(os.WNOHANG)
        return self.returncode

    def wait(self, timeout=None):
        """Its exit code once it ends; subprocess.TimeoutExpired past timeout s (polled, as Popen.wait polls)."""
        if timeout is None:
            if self.returncode is None:
                self._reap()
            return self.returncode
        deadline, delay = time.monotonic() + timeout, 0.0005
        while self.poll() is None:
            left = deadline - time.monotonic()
            if left <= 0:
                raise subprocess.TimeoutExpired(str(self.pid), timeout)
            time.sleep(min(delay, left))
            delay = min(delay * 2, 0.05)
        return self.returncode


def spawn(argv, stdin=None, output=None, pass_fds=()):
    """popen() for a child that needs no more than this: argv[0] an absolute path; stdin None (/dev/null) or
    subprocess.PIPE; output a file path its stdout and stderr append to (None: /dev/null); pass_fds kept open under
    their own numbers; its own session (_posix_spawn). posix_spawn, never fork: a fork of a test worker's large heap costs its parent several ms of
    system time (copied page tables, copy-on-write faults), each simulator start."""
    actions = [(os.POSIX_SPAWN_OPEN, 0, os.devnull, os.O_RDONLY, 0)] if stdin is None else []
    out = output if output is not None else os.devnull
    actions += [
        (os.POSIX_SPAWN_OPEN, 1, out, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o644),
        (os.POSIX_SPAWN_DUP2, 1, 2),
    ]
    read = write = None
    if stdin is not None:
        read, write = os.pipe()
        actions.insert(0, (os.POSIX_SPAWN_DUP2, read, 0))
    for fd in _inheritable():  # what close_fds would close; the rest are close-on-exec (PEP 446)
        if fd > 2 and fd not in pass_fds:
            actions.append((os.POSIX_SPAWN_CLOSE, fd))
    for fd in pass_fds:
        os.set_inheritable(fd, True)
    try:
        pid = _posix_spawn(argv, actions)
    except BaseException:
        if write is not None:
            os.close(write)
        raise
    finally:
        if read is not None:
            os.close(read)
        for fd in pass_fds:
            os.set_inheritable(fd, False)
    return Spawned(pid, os.fdopen(write, 'wb') if write is not None else None)


_SETSID = True  # posix_spawn's setsid: missing where Python was built without POSIX_SPAWN_SETSID (CI's Linux)


def _posix_spawn(argv, actions):
    """The child in a session of its own, as popen()'s; where posix_spawn cannot start one, a process group of its own
    in this session: what kill_group() ends. (A simulator never takes the device lease, so its session is not one.)"""
    global _SETSID
    common = dict(file_actions=actions, setsigdef=(signal.SIGPIPE, signal.SIGXFSZ))
    if _SETSID:
        try:
            return os.posix_spawn(argv[0], argv, os.environ, setsid=True, **common)
        except NotImplementedError:  # refused before anything ran
            _SETSID = False
    return os.posix_spawn(argv[0], argv, os.environ, setpgroup=0, **common)


def _inheritable():
    """This process's open descriptors a child would inherit."""
    found = []
    for name in os.listdir('/dev/fd'):
        try:
            if os.get_inheritable(int(name)):
                found.append(int(name))
        except OSError:  # the listing's own descriptor, closed by now
            pass
    return found


def _signal_group(pgid, sig):
    try:
        os.killpg(pgid, sig)
        return True
    except OSError:  # no process left in the group
        return False


def kill_group(process, grace=GRACE):
    """Ends process's whole group (it leads one: popen()): SIGTERM, SIGKILL after grace s; reaps it."""
    pgid = process.pid
    if _signal_group(pgid, signal.SIGTERM):
        deadline = time.monotonic() + grace
        while time.monotonic() < deadline:
            process.poll()  # reap the leader: a zombie still counts as a member
            if not _signal_group(pgid, 0):
                break
            time.sleep(0.05)
        else:
            _signal_group(pgid, signal.SIGKILL)
    try:
        process.wait(timeout=grace)
    except subprocess.TimeoutExpired:
        pass


def _drain(process):
    """The rest of the output of an ended group (a process outside it may still hold a pipe)."""
    try:
        return process.communicate(timeout=GRACE)
    except subprocess.TimeoutExpired:
        return None, None


def run(argv, timeout=None, input=None, capture_output=False, **kwargs):
    """subprocess.run(argv, ...) in its own process group, which ends with it however the call ends,
    and as soon as the command itself ends (what it left running would hold its output pipes open). A
    timeout raises subprocess.TimeoutExpired, as subprocess.run does, with what output came."""
    if capture_output:
        kwargs['stdout'] = kwargs['stderr'] = subprocess.PIPE
    if input is not None:
        kwargs['stdin'] = subprocess.PIPE
    process = popen(argv, **kwargs)
    threading.Thread(target=lambda: (process.wait(), kill_group(process)), name='group-end', daemon=True).start()
    try:
        out, err = process.communicate(input, timeout=timeout)
    except subprocess.TimeoutExpired:
        kill_group(process)
        raise subprocess.TimeoutExpired(argv, timeout, *_drain(process)) from None
    finally:
        kill_group(process)  # anything the command left running in its group
    return subprocess.CompletedProcess(argv, process.returncode, out, err)


def run_printing(argv, silent, **kwargs):
    """run() for a command judged by its progress, not its time: (exit status, its stdout and stderr as text), or the
    status None once it printed nothing for silent s (its group ended). However long it takes, it goes on while it
    prints."""
    process = popen(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **kwargs)
    threading.Thread(target=lambda: (process.wait(), kill_group(process)), name='group-end', daemon=True).start()
    out, status = [], None
    try:
        with process.stdout as pipe:
            while select.select([pipe], [], [], silent)[0]:
                data = os.read(pipe.fileno(), 65536)
                if not data:
                    status = process.wait()
                    break
                out.append(data)
    finally:
        kill_group(process)
    return status, b''.join(out).decode(errors='replace')


def _when_parent_gone(act, poll):
    """A daemon thread calls act() once this process's parent is gone (it is re-parented)."""
    parent = os.getppid()

    def watch():
        while os.getppid() == parent:
            time.sleep(poll)
        act()

    threading.Thread(target=watch, name='parent-watch', daemon=True).start()


def end_group_with_parent(poll=0.5):
    """For a group leader (started by popen()): SIGKILL its whole group, this process included, once its parent
    is gone (a test runner interrupted or killed: its workers end with it)."""
    _when_parent_gone(lambda: os.killpg(os.getpgid(0), signal.SIGKILL), poll)


def tie_to_parent(poll=0.5):
    """For a process's __main__: SIGTERM and SIGHUP raise SystemExit (so finally blocks run, once), and this
    process gets SIGTERM once its parent is gone."""

    def ending(sig, frame):
        for s in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
            signal.signal(s, signal.SIG_IGN)  # the cleanup runs once, uninterrupted
        raise SystemExit(128 + sig)

    for s in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(s, ending)
    _when_parent_gone(lambda: os.kill(os.getpid(), signal.SIGTERM), poll)
