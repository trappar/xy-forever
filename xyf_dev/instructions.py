"""Instructions retired by process trees on macOS, for the TypeScript test budgets (clients/ts/test/cpu.ts).

CPU time is no measure of a test's work on a busy Mac: there the same work runs on slower cores and in contended
caches, and a test's processes took 2.4x the CPU time beside a CPU hog on every core for about the same instruction
count (within 5%). The kernel counts each process's instructions (proc_pid_rusage, RUSAGE_INFO_V4); this reads them.

`python -m xyf_dev.instructions`: for each line of root pids on stdin, one line per process of those trees (the roots
and their descendants, never this process), "PID INSTRUCTIONS", then an empty line. Ends at the end of stdin.
"""

import ctypes
import os
import sys

RUSAGE_INFO_V4 = 4
FIELDS_BEFORE = 29  # rusage_info_v4: uuid, then 29 uint64 fields before ri_instructions (<sys/resource.h>)


class RusageInfoV4(ctypes.Structure):
    _fields_ = [
        ('uuid', ctypes.c_uint8 * 16),
        ('before', ctypes.c_uint64 * FIELDS_BEFORE),
        ('instructions', ctypes.c_uint64),
        ('after', ctypes.c_uint64 * 5),  # ri_cycles to ri_runnable_time
    ]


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
