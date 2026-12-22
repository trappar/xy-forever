"""Instructions retired on macOS, for the test budgets: of process trees (clients/ts/test/cpu.ts) and of one process,
running or ended and not yet reaped (retired(): tests/conftest.py, xyf_dev/procgroup.py), and of every command this
process runs through subprocess (count_commands(): tests/conftest.py).

CPU time is no measure of a test's work on a busy Mac: there the same work runs on slower cores and in contended
caches, and a test's processes took 2.4x the CPU time beside a CPU hog on every core for about the same instruction
count (within 5%). The kernel counts each process's instructions (proc_pid_rusage, RUSAGE_INFO_V4); this reads them.

`python -m xyf_dev.instructions`: for each line of root pids on stdin, one line per process of those trees (the roots
and their descendants, never this process), "PID INSTRUCTIONS", then an empty line. Ends at the end of stdin.
"""

import ctypes
import os
import subprocess
import sys

RUSAGE_INFO_V4 = 4
FIELDS_BEFORE = 29  # rusage_info_v4: uuid, then 29 uint64 fields before ri_instructions (<sys/resource.h>)


class Timebase(ctypes.Structure):
    _fields_ = [('numer', ctypes.c_uint32), ('denom', ctypes.c_uint32)]


class RusageInfoV4(ctypes.Structure):
    _fields_ = [
        ('uuid', ctypes.c_uint8 * 16),
        ('before', ctypes.c_uint64 * FIELDS_BEFORE),
        ('instructions', ctypes.c_uint64),
        ('after', ctypes.c_uint64 * 5),  # ri_cycles to ri_runnable_time
    ]


_libproc, _tick_s = None, 0.0


def retired(pid):
    """The instructions process pid has retired (every thread, user and kernel): running, or ended and not yet reaped
    (its whole life). None where the kernel does not count them (not macOS), or no such process."""
    used = usage(pid)
    return used and used[0]


def usage(pid):
    """(retired(pid), its own CPU seconds, its children's not in them), or None as retired()."""
    global _libproc, _tick_s
    if sys.platform != 'darwin':
        return None
    if _libproc is None:
        _libproc, base = ctypes.CDLL('/usr/lib/libproc.dylib'), Timebase()
        _libproc.mach_timebase_info(ctypes.byref(base))
        _tick_s = base.numer / base.denom / 1e9
    info = RusageInfoV4()
    if _libproc.proc_pid_rusage(pid, RUSAGE_INFO_V4, ctypes.byref(info)):
        return None
    return info.instructions, (info.before[0] + info.before[1]) * _tick_s  # ri_user_time, ri_system_time


COMMANDS = {'instructions': 0, 'cpu_s': 0.0}  # the ended commands' own so far, once count_commands() ran


def count_commands():
    """From now on every subprocess.Popen of this process adds what it used to COMMANDS, read once it has ended and
    before it is reaped. What a command started itself is not in it: the kernel keeps no such count."""
    poll, wait = subprocess.Popen._internal_poll, subprocess.Popen._try_wait

    def running(child, options):  # and counts it once it is not: then, and only then, it may be reaped
        if child.returncode is None and not getattr(child, '_xyf_counted', False):
            try:
                if not os.waitid(os.P_PID, child.pid, os.WEXITED | os.WNOWAIT | options):
                    return True
            except ChildProcessError:
                return False
            child._xyf_counted, used = True, usage(child.pid)
            if used:
                COMMANDS['instructions'] += used[0]
                COMMANDS['cpu_s'] += used[1]
        return False

    def _internal_poll(self, *args, **kwargs):
        return None if running(self, os.WNOHANG) else poll(self, *args, **kwargs)

    def _try_wait(self, wait_flags):
        return (0, 0) if running(self, wait_flags) else wait(self, wait_flags)  # as waitpid says it

    subprocess.Popen._internal_poll, subprocess.Popen._try_wait = _internal_poll, _try_wait


def main():
    lib = ctypes.CDLL('/usr/lib/libproc.dylib')
    kids = (ctypes.c_int * 4096)()
    info = RusageInfoV4()
    me = os.getpid()
    for line in sys.stdin:
        todo = [int(pid) for pid in line.split()]
        out = []
        while todo:
            pid = todo.pop()
            if lib.proc_pid_rusage(pid, RUSAGE_INFO_V4, ctypes.byref(info)) == 0:
                out.append('%d %d\n' % (pid, info.instructions))
            count = lib.proc_listchildpids(pid, kids, ctypes.sizeof(kids))
            todo.extend(kid for kid in kids[: max(0, count)] if kid != me)
        sys.stdout.write(''.join(out) + '\n')
        sys.stdout.flush()


if __name__ == '__main__':
    main()
