// cold.cpp's ranges: what a cold LDR may load into (allowed) and never into (protected_ranges). Included
// inside a namespace with xyf_core::Range in scope: by cold.cpp, the simulator (host/sim/devices.cpp) and
// host/tools/tfw_extract.cpp, so all three hold the same ranges.
const Range allowed[] = {{0x08000000u, 0x08040000u}, {0x11800000u, 0x11c00000u}, {0x80000000u, 0x90000000u}};
const Range protected_ranges[] = {
    {0x0803e0c0u, 0x0803e142u}, // stock L1-copy routine, including tail
    {0x11803000u, 0x11804000u}, // incoming call stack
    {0x8803d000u, 0x8803d02au}, // stock FLUSH/FLUSHINV routine
    {0x88a346a6u, 0x88a3481cu}, // stock RAM source callback + ROM wrapper
    {0x88a34aecu, 0x88a34d6cu}, // stock ROM context/configuration/auxiliary
    {0x8a000000u, 0x8a800000u}, // ROM stream source
    {0x8ab00000u, XYF_STACK_END}, // module + stack ABOVE retained heap0 end
    {0x8b000000u, 0x8b800000u}  // embedded source before relocation
};
