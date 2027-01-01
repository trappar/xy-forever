// Loads the image at 0x8a000000 over the running module and starts it (hand_over.hpp). hand_over.cpp copies
// xyf_hand_over_stub to 0x8ac08000, outside the image; it runs there on its own stack, calls only
// the boot ROM, and the ROM only the stock load callback 88a3473e (not part of the image). The load is 88a3477a's, which
// jumps to the entry itself: here the instruction cache and the branch predictor are cleared between the two.
.text
.p2align 5
.global xyf_hand_over_stub
.type xyf_hand_over_stub, STT_FUNC
xyf_hand_over_stub:
    CLI R7;
    P5.H = 0x8ac0;              // record_at
    P5.L = 0xe000;
    P0.H = 0x8ac0;              // stack_end
    P0.L = 0xc000;
    SP = P0;
    FP = SP;
    SP += -16;
    [P5 + 56] = R7;             // mask
    R0 = CYCLES;
    R1 = CYCLES2;
    [P5 + 32] = R0;             // stub_low, stub_high
    [P5 + 36] = R1;
    R0 = SYSCFG;
    [P5 + 60] = R0;             // syscfg
    // The predictor cleared and off, as the stock start 11a00000 does it (anomaly 19000047).
    BITCLR(R0, 8);
    P0.H = 0x1fc0;              // BP_CFG
    P0.L = 0xa000;
    R1.H = 0x0277;
    R1.L = 0x8001;
    CSYNC;
    [P0] = R1;
    SYSCFG = R0;
    CSYNC;
    // The ROM loader's context, as 88a3477a makes it: 88a34aec..88a34d6c zero, then three words.
    P1.H = 0x88a3;
    P1.L = 0x4aec;
    P0 = 160 (X);
    R0 = 0;
1:
    [P1++] = R0;
    P0 += -1;
    CC = P0 == 0;
    IF !CC JUMP 1b;
    R1.H = 0x88a3;              // the load callback
    R1.L = 0x473e;
    P1.L = 0x4d4c;              // the auxiliary block's third word (88a34d44 + 8)
    [P1] = R1;
    P1.L = 0x4bac;              // and its copy in the context (88a34aec + 0xb8 + 8)
    [P1] = R1;
    R1.L = 0x4d5c;              // the header buffer (88a34aec + 0x7c)
    P1.L = 0x4b68;
    [P1] = R1;
    R0.H = 0x88a3;
    R0.L = 0x4aec;
    P0.H = 0x0400;              // the boot ROM's loader
    P0.L = 0x0008;
    CALL (P0);
    NOP;
    NOP;
    NOP;
    CLI R1;                     // whatever the ROM left
    P5.H = 0x8ac0;
    P5.L = 0xe000;
    [P5 + 48] = R0;             // loader
    // The module's lines out of the instruction cache: 0x8ab00000..0x8ab88000.
    SSYNC;
    P1.H = 0x8ab0;
    P1.L = 0;
    P0 = 0x4400 (X);
2:
    IFLUSH [P1];
    P1 += 32;
    P0 += -1;
    CC = P0 == 0;
    IF !CC JUMP 2b;
    SSYNC;
    CSYNC;
    // The predictor cleared again, a wait, then on as it was.
    P0.H = 0x1fc0;
    P0.L = 0xa000;
    R1.H = 0x0277;
    R1.L = 0x8001;
    [P0] = R1;
    CSYNC;
    P0 = 400 (X);
3:
    P0 += -1;
    CC = P0 == 0;
    IF !CC JUMP 3b;
    R0 = [P5 + 60];
    SYSCFG = R0;
    CSYNC;
    R0 = 0;
    LC0 = R0;
    LC1 = R0;
    L0 = R0;
    L1 = R0;
    L2 = R0;
    L3 = R0;
    P0.H = 0x2000;              // RCU0_SVECT0: the entry (anomaly 19000058: smmr.hpp)
    P0.L = 0x0020;
    NOP;
    NOP;
    NOP;
    .p2align 3
    R0 = [P0];
    NOP;
    NOP;
    NOP;
    [P5 + 52] = R0;             // entry
    R1.H = 0x11a0;
    R1.L = 0;
    R2 = 3;                     // st_jumped
    CC = R0 == R1;
    IF CC JUMP 4f;
    R2 = 5;                     // st_entry
4:
    [P5 + 4] = R2;              // state
    R0 = CYCLES;
    R1 = CYCLES2;
    [P5 + 40] = R0;             // jump_low, jump_high
    [P5 + 44] = R1;
    P1 = P5;
    P0 = 5;
5:
    FLUSH [P1];
    P1 += 32;
    P0 += -1;
    CC = P0 == 0;
    IF !CC JUMP 5b;
    SSYNC;
    R0 = 3;
    CC = R2 == R0;
    IF !CC JUMP 6f;
    R7 = [P5 + 56];
    P1.H = 0x11a0;              // entry_at
    P1.L = 0;
    STI R7;
    JUMP (P1);
6:
    IDLE;
    JUMP 6b;
.p2align 2
.size xyf_hand_over_stub, .-xyf_hand_over_stub
.global xyf_hand_over_stub_end
xyf_hand_over_stub_end:
    NOP;
    NOP;

// The copy's entry: interrupts stay as they are until the stub's CLI.
.global xyf_hand_over_enter
.type xyf_hand_over_enter, STT_FUNC
xyf_hand_over_enter:
    P0.H = 0x8ac0;              // stub_at
    P0.L = 0x8000;
    JUMP (P0);
.size xyf_hand_over_enter, .-xyf_hand_over_enter
