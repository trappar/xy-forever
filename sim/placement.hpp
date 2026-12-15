#ifndef XYF_SIM_PLACEMENT_HPP
#define XYF_SIM_PLACEMENT_HPP
#if defined(__linux__)
#include <sched.h>

namespace xyf_sim {
// xdist names its workers gw0, gw1, ... . Spread workers over the caller's actual
// CPUs (which can be sparse). Boards launched together by one worker share its CPU.
inline bool worker_cpu(cpu_set_t& mask, const char* worker) {
    const int count = CPU_COUNT(&mask);
    if (count < 2 || !worker || worker[0] != 'g' || worker[1] != 'w' || !worker[2]) return false;
    int index = 0;
    for (const char* digit = worker + 2; *digit; ++digit) {
        if (*digit < '0' || *digit > '9') return false;
        index = (index * 10 + (*digit - '0')) % count;
    }
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (!CPU_ISSET(cpu, &mask) || index-- != 0) continue;
        CPU_ZERO(&mask);
        CPU_SET(cpu, &mask);
        return true;
    }
    return false;
}
}
#endif
#endif
