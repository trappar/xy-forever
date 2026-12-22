// The hot loop of the DEFLATE decoder for the Blackfin (native/inflate.cpp, which has the portable one and the rest):
// whole symbols while the input buffer holds a symbol's worst case and the window has room.
//   void xyf_inflate_run(Run* r)      inflate.cpp's Run, words in this order:
//     0 value  4 count  8 history  12 in (halfword aligned)  16 in_last  20 out  24 end  28 window  32 literals
//     36 distances  40 next (out): 0 the input is low, 1 the block's end, 2 a symbol for the careful decoder, nothing
//     of it taken: one the tables leave out or that is an error, or one that meets the window's or the member's end.
// So every error is found and named by the careful decoder alone.
// A pointer register written from a data register stalls a use of it in the next four cycles: the literal loop stores
// one literal while it waits for the next one's table entry.
// R7: the next input bits, R6: how many; R2: the input's next halfword, P5 past it. R3: 16. R4: the literal root
// table's mask, R5: the first entry that is no root literal. P4: out, P3: literals, P2: distances, FP: r.
// The frame: 0 R7, 4 R6 and 8 P5 before a match's symbol, 12 its length.

// GCC's workaround for the BF707's speculative loads is not applied to a file in assembly: a load in the shadow of a
// conditional branch (the instructions after it, or at its target when it is predicted taken) may start even when the
// branch goes the other way. So each one here must read mapped memory whatever the branch does, never a register of
// the system (a read there can have an effect).
.macro REFILL                                       // 16 bits or more
    CC = R6 < R3 (IU);
    IF !CC JUMP .Lfull\@ (BP);
    R1 = LSHIFT R2 BY R6.L || R2 = W[P5++] (Z);
    R7 = R7 | R1;
    R6 += 16;
.Lfull\@:
.endm
.macro TAKE n                                       // that many bits taken
    R7 >>= \n;
    R6 = R6 - \n;
.endm
// R0: a root entry that is a link: its second table's entry, the bits after the root's root bits; jumps if none.
.macro SECOND table, root, none
    R1 = 7 (X);
    R1 = R0 & R1;
    R0 <<= 17;
    CC = R0 == 0;
    IF CC JUMP \none;
    R0 >>= 20;
    BITSET(R1, 11);                                 // EXTRACT's field: R1 bits from bit 8 (or 10)
.if \root == 10
    BITSET(R1, 9);
.endif
    R1 = EXTRACT(R7, R1.L) (Z);
    R0 = R0 + R1;
    P1 = R0;
    P1 = \table + (P1 << 1);
    R0 = W[P1] (Z);
    CC = BITTST(R0, 15);
    IF CC JUMP \none;
.endm

.section .rodata.inflate, "a"
.align 4
distances:                                          // a distance code's first distance | its extra bits << 16
    .long 0x00001, 0x00002, 0x00003, 0x00004, 0x10005, 0x10007, 0x20009, 0x2000d, 0x30011, 0x30019
    .long 0x40021, 0x40031, 0x50041, 0x50061, 0x60081, 0x600c1, 0x70101, 0x70181, 0x80201, 0x80301
    .long 0x90401, 0x90601, 0xa0801, 0xa0c01, 0xb1001, 0xb1801, 0xc2001, 0xc3001, 0xd4001, 0xd6001
lengths:                                            // a length code's first length | its extra bits << 12
    .short 0x0003, 0x0004, 0x0005, 0x0006, 0x0007, 0x0008, 0x0009, 0x000a, 0x100b, 0x100d
    .short 0x100f, 0x1011, 0x2013, 0x2017, 0x201b, 0x201f, 0x3023, 0x302b, 0x3033, 0x303b
    .short 0x4043, 0x4053, 0x4063, 0x4073, 0x5083, 0x50a3, 0x50c3, 0x50e3, 0x0102

.section .text.inflate, "ax"
.align 8
.global _xyf_inflate_run
.type _xyf_inflate_run, STT_FUNC
_xyf_inflate_run:
    [--SP] = (R7:4, P5:3);
    LINK 16;
    FP = R0;
    P0 = R0;
    R7 = [P0];
    R6 = [P0 + 4];
    P5 = [P0 + 12];
    P4 = [P0 + 20];
    P3 = [P0 + 32];
    P2 = [P0 + 36];
    R2 = W[P5++] (Z);
    R3 = 16 (X);
    R4 = 0x3ff (X);
    R5 = 0x1000 (X);

    // The literals that surely fit: one takes a halfword of input at most.
.Lnext:
    REFILL
    R0 = R7 & R4;
    P1 = R0;
    R0 = [FP + 16];
    R1 = P5;
    R0 = R0 - R1;
    R0 += 2;                                        // P5 is a halfword ahead
    P1 = P3 + (P1 << 1);
    CC = R0 < 0;
    IF CC JUMP .Llow;
    R0 >>= 1;
    R0 += 1;
    R1 = P4;
    P0 = R0;
    R0 = [FP + 24];
    R0 = R0 - R1;
    CC = R0 == 0;
    IF CC JUMP .Lcareful;
    R1 = P0;
    R1 = MIN(R0, R1);
    P0 = R1;
    R0 = W[P1] (Z);
    CC = R0 < R5 (IU);
    IF !CC JUMP .Lsymbol;
    LSETUP(.Lliteral, .Lliteral_end) LC0 = P0;
.Lliteral:                                          // R0: a root literal's entry
    R1 = 15 (X);
    R1 = R0 & R1;
    TAKE R1
    REFILL
    R1 = R7 & R4;
    P1 = R1;
    R0 >>= 4;
    B[P4++] = R0;
    P1 = P3 + (P1 << 1);
    R0 = W[P1] (Z);
    CC = R0 < R5 (IU);
    IF !CC JUMP .Lsymbol;
.Lliteral_end:
    NOP;
    JUMP .Lnext;

.Lsymbol:                                           // R0: any other entry, nothing of it taken
    CC = BITTST(R0, 15);
    IF !CC JUMP .Llength;
    SECOND P3, 10, .Lcareful
    CC = R0 < R5 (IU);
    IF !CC JUMP .Llength;
    R1 = P4;
    P0 = [FP + 24];
    CC = P4 == P0;
    IF CC JUMP .Lcareful;
    R1 = 15 (X);
    R1 = R0 & R1;
    TAKE R1
    R0 >>= 4;
    B[P4++] = R0;
    JUMP .Lnext;

.Llength:
    [SP] = R7;
    [SP + 4] = R6;
    [SP + 8] = P5;
    R1 = 15 (X);
    R1 = R0 & R1;
    TAKE R1
    R0 >>= 4;
    R1 = 256 (X);
    R0 = R0 - R1;
    CC = R0 == 0;
    IF CC JUMP .Lend;
    R0 += -1;
    P1 = R0;
    REFILL
    R1 = 28 (X);
    CC = R0 <= R1 (IU);
    IF !CC JUMP .Lback;
    P0.H = lengths;
    P0.L = lengths;
    P1 = P0 + (P1 << 1);
    R0 = W[P1] (Z);
    R1 = R0 >> 12;
    R0 <<= 23;
    R0 >>= 23;
    R3 = EXTRACT(R7, R1.L) (Z);
    R0 = R0 + R3;
    R3 = 16 (X);
    TAKE R1
    [SP + 12] = R0;
    REFILL
    R0 = R7.B (Z);
    P1 = R0;
    P0.H = distances;
    P0.L = distances;
    P1 = P2 + (P1 << 1);
    R0 = W[P1] (Z);
    CC = BITTST(R0, 15);
    IF !CC JUMP .Ldistance;
    SECOND P2, 8, .Lback
.Ldistance:
    R1 = 15 (X);
    R1 = R0 & R1;
    TAKE R1
    R0 >>= 4;
    P1 = R0;
    REFILL
    R1 = 29 (X);
    CC = R0 <= R1 (IU);
    IF !CC JUMP .Lback;
    P1 = P0 + (P1 << 2);
    R0 = [P1];
    R1 = R0 >> 16;
    R0 = R0.L (Z);
    R3 = EXTRACT(R7, R1.L) (Z);
    R0 = R0 + R3;                                   // the distance
    TAKE R1
    R3 = [SP + 12];
    P0 = R3;
    R1 = P4;
    P1 = [FP + 24];
    P1 -= P4;
    CC = P0 <= P1 (IU);
    IF !CC JUMP .Lback;
    P1 = [FP + 28];
    R3 = P1;
    R3 = R1 - R3;                                   // window[0] to out
    CC = R0 <= R3 (IU);
    R1 = R1 - R0;                                   // the match's bytes
    IF !CC JUMP .Lwrapped;
.Lcopy:
    P1 = R1;
    R3 = 16 (X);
    LSETUP(.Lbyte, .Lbyte_end) LC0 = P0;
.Lbyte:
    R0 = B[P1++] (Z);
.Lbyte_end:
    B[P4++] = R0;
    JUMP .Lnext;

.Lwrapped:                                          // they start before window[0]: at the window's end, 32 KB on
    R3 = R0 - R3;                                   // the bytes before its end
    P1 = R3;
    CC = P0 <= P1 (IU);
    IF !CC JUMP .Lback;
    R3 = [FP + 8];                                  // no further back than the output's start
    P1 = [FP + 28];
    P1 -= P4;
    R0 = -R0;
    R0 = R0 + R3;
    R3 = P1;
    R0 = R0 - R3;
    CC = R0 < 0;
    IF CC JUMP .Lback;
    R0 = 0x4000 (X);
    R0 <<= 1;
    R1 = R1 + R0;
    JUMP .Lcopy;

.Lback:
    R7 = [SP];
    R6 = [SP + 4];
    P5 = [SP + 8];
.Lcareful:
    R0 = 2 (X);
    JUMP .Lout;
.Lend:
    R0 = 1 (X);
    JUMP .Lout;
.Llow:
    R0 = 0 (X);
.Lout:
    P0 = FP;
    P5 += -2;
    [P0] = R7;
    [P0 + 4] = R6;
    [P0 + 12] = P5;
    [P0 + 20] = P4;
    [P0 + 40] = R0;
    P4 = SP;
    P4 += 16;
    FP = P4;                                        // LINK's, for UNLINK
    UNLINK;
    (R7:4, P5:3) = [SP++];
    RTS;
.size _xyf_inflate_run, .-_xyf_inflate_run
