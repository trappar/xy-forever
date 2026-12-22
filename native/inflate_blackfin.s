// The hot loop of the DEFLATE decoder for the Blackfin (native/inflate.cpp, which has the portable one and the rest):
// whole symbols while the input buffer holds a group's worst case and the window has room.
//   void xyf_inflate_run(Run* r)      inflate.cpp's Run, words in this order:
//     0 value  4 count  8 history  12 in  16 in_last  20 out  24 end  28 window  32 literals  36 distances
//     40 next (out): 0 the input is low, 1 the block's end, 2 a symbol for the careful decoder, nothing of it taken: one
//     the tables leave out or that is an error, or one that meets the window's or the member's end.
// So every error is found and named by the careful decoder alone.
// A refill takes no branch (whether one is needed is a coin toss, and a wrong guess costs 4 to 8 cycles): the next
// four bytes, at any address (half a cycle more when it is no multiple of 4), go in above the bits there are, and in moves by the
// whole bytes that fitted. The bits it reads twice are the same bits. After it R7 holds 24 or more, enough for two
// root literals.
// A pointer register written from a data register stalls a use of it in the next four cycles: a literal is stored
// while the next one's table entry is looked up.
// R7: the next input bits; R6: how many, in its low six bits (what is above them is of no use to anybody). R2: the
// four bytes at P5, the input. R3: EXTRACT's field for the bytes a refill took, R4: the literal root table's mask,
// R5: the first entry that is no root literal. P4: out, P3: literals, P2: the last out with room for two literals,
// FP: in_last. LC0 only sends the literal loop round.
// The frame: 0 R7, 4 R6 and 8 P5 before a match's symbol, 12 r, 16 end, 20 window, 24 distances, 28 P2.

// GCC's workaround for the BF707's speculative loads is not applied to a file in assembly: a load in the shadow of a
// conditional branch (the instructions after it, or at its target when it is predicted taken) may start even when the
// branch goes the other way. So each one here must read mapped memory whatever the branch does, never a register of
// the system (a read there can have an effect).

.set LITERALS, 0x4000                               // 256 << 6: an entry below it is a root literal
.macro COUNT                                        // R1: the whole bytes the 32 bits have room for; R6: 24 or more
    R1 = ~R6;                                       // 31 - count, in the low five bits
    R1 = EXTRACT(R1, R3.L) (Z);
    BITSET(R6, 3);
    BITSET(R6, 4);
.endm
.macro REFILL                                       // R1 and P0, which the caller adds to P5
    R1 = [P5];
    R1 = LSHIFT R1 BY R6.L;
    R7 = R7 | R1;
    COUNT
    P0 = R1;
.endm
.macro DROP entry                                   // an entry's code taken: its low six bits are minus its length
    R7 = LSHIFT R7 BY \entry\().L;
    R6 = R6 + \entry;
.endm
.macro TAKE n                                       // that many bits taken
    R7 >>= \n;
    R6 = R6 - \n;
.endm
// entry: a root entry that is a link: its second table's entry, by the bits after the root's; jumps if none.
.macro SECOND entry, table, root, none
    R2 = 7 (X);
    R2 = \entry & R2;
    \entry <<= 17;
    CC = \entry == 0;
    IF CC JUMP \none;
    \entry >>= 20;
    BITSET(R2, 11);                                 // EXTRACT's field: R2 bits from bit 8 (or 10)
.if \root == 10
    BITSET(R2, 9);
.endif
    R2 = EXTRACT(R7, R2.L) (Z);
    \entry = \entry + R2;
    P1 = \entry;
    P1 = \table + (P1 << 1);
    \entry = W[P1] (Z);
    CC = BITTST(\entry, 15);
    IF CC JUMP \none;
.endm

.section .rodata.inflate, "a"
.align 4
distances:                                          // a distance code's first distance | its extra bits << 16; 0: none
    .long 0x00001, 0x00002, 0x00003, 0x00004, 0x10005, 0x10007, 0x20009, 0x2000d, 0x30011, 0x30019
    .long 0x40021, 0x40031, 0x50041, 0x50061, 0x60081, 0x600c1, 0x70101, 0x70181, 0x80201, 0x80301
    .long 0x90401, 0x90601, 0xa0801, 0xa0c01, 0xb1001, 0xb1801, 0xc2001, 0xc3001, 0xd4001, 0xd6001
    .long 0, 0
lengths:                                            // from symbol 256: a length code's first length | its extra bits
    .short 0                                        // << 12; 0: the block's end, and what is no code
    .short 0x0003, 0x0004, 0x0005, 0x0006, 0x0007, 0x0008, 0x0009, 0x000a, 0x100b, 0x100d
    .short 0x100f, 0x1011, 0x2013, 0x2017, 0x201b, 0x201f, 0x3023, 0x302b, 0x3033, 0x303b
    .short 0x4043, 0x4053, 0x4063, 0x4073, 0x5083, 0x50a3, 0x50c3, 0x50e3, 0x0102, 0, 0

.section .text.inflate, "ax"
.align 8
.global _xyf_inflate_run
.type _xyf_inflate_run, STT_FUNC
_xyf_inflate_run:
    [--SP] = (R7:4, P5:3);
    [--SP] = FP;
    SP += -32;
    P0 = R0;
    [SP + 12] = R0;
    R7 = [P0];
    R6 = [P0 + 4];
    P5 = [P0 + 12];
    FP = [P0 + 16];
    P4 = [P0 + 20];
    P2 = [P0 + 24];
    [SP + 16] = P2;
    P2 += -2;
    [SP + 28] = P2;
    R0 = [P0 + 28];
    [SP + 20] = R0;
    P3 = [P0 + 32];
    R0 = [P0 + 36];
    [SP + 24] = R0;
    R3 = 0x0302 (X);
    R4 = 0x3ff (X);
    R5 = LITERALS (X);
    JUMP .Lnext;

.Lsecond:                                           // R0: the round's second entry, no root literal
    REFILL
.Lfirst:                                            // or its first; P0: what the refill took, not yet added to P5
    R1 = R0 >> 6;
    P1 = R1;
    CC = BITTST(R0, 15);
    P5 = P5 + P0;
    IF CC JUMP .Llink;
.Llength:                                           // R0: a length or the end, P1: its symbol; nothing of it taken
    P0.H = lengths - 512;
    P0.L = lengths - 512;
    [SP] = R7;
    [SP + 4] = R6;
    [SP + 8] = P5;
    P1 = P0 + (P1 << 1);
    DROP R0
    R1 = W[P1] (Z);
    R2 = R1 >> 12;
    CC = R1 == 0;
    IF CC JUMP .Lend;
    R1 <<= 23;
    R1 >>= 23;
    R5 = EXTRACT(R7, R2.L) (Z);
    R5 = R5 + R1;                                   // the match's length
    TAKE R2
    REFILL
    R0 = R7.B (Z);
    P1 = R0;
    P2 = [SP + 24];
    P5 = P5 + P0;
    P1 = P2 + (P1 << 1);
    R0 = W[P1] (Z);
    CC = BITTST(R0, 15);
    IF CC JUMP .Lfar;
    DROP R0
.Ldistance:                                         // R0: the distance code's entry, taken; 13 bits or more
    R0 >>= 6;
    P1 = R0;
    P0.H = distances;
    P0.L = distances;
    R1 = [SP + 16];
    R2 = P4;
    P1 = P0 + (P1 << 2);
    R1 = R1 - R2;                                   // the room left
    CC = R5 <= R1 (IU);
    R0 = [P1];
    IF !CC JUMP .Lback;
    CC = R0 == 0;
    IF CC JUMP .Lback;
    R1 = R0 >> 16;
    R0 = R0.L (Z);
    R2 = EXTRACT(R7, R1.L) (Z);
    R0 = R0 + R2;                                   // the distance
    TAKE R1
    R1 = [SP + 20];
    R2 = P4;
    R1 = R2 - R1;                                   // window[0] to out
    CC = R0 <= R1 (IU);
    R2 = R2 - R0;                                   // the match's bytes
    IF !CC JUMP .Lwrapped;
.Lcopy:
    P1 = R2;
    P0 = R5;
    P2 = [SP + 28];
    R5 = LITERALS (X);
    LSETUP(.Lbyte, .Lbyte_end) LC1 = P0;
.Lbyte:
    R0 = B[P1++] (Z);
.Lbyte_end:
    B[P4++] = R0;

.Lnext:
    CC = P5 <= FP (IU);
    IF !CC JUMP .Llow;
    P1 = -1 (X);                                    // more rounds than there is input
    R2 = [P5];
    LSETUP(.Lpair, .Lpair_end) LC0 = P1;
.Lpair:                                             // two literals; P5 is FP at most
    CC = P4 <= P2 (IU);
    IF !CC JUMP .Lcareful;
    R1 = LSHIFT R2 BY R6.L;
    R7 = R7 | R1;
    R0 = R7 & R4;
    P1 = R0;
    COUNT
    P1 = P3 + (P1 << 1);
    P0 = R1;
    R0 = W[P1] (Z);
    CC = R0 < R5 (IU);
    IF !CC JUMP .Lfirst;
    DROP R0
    R1 = R7 & R4;
    P1 = R1;
    P5 = P5 + P0;
    R0 >>= 6;
    CC = P5 <= FP (IU);
    B[P4++] = R0;
    P1 = P3 + (P1 << 1);
    IF !CC JUMP .Llow;
    R0 = W[P1] (Z);
    CC = R0 < R5 (IU);
    IF !CC JUMP .Lsecond;
    R7 = LSHIFT R7 BY R0.L || R2 = [P5];
    R6 = R6 + R0;
    R0 >>= 6;
.Lpair_end:
    B[P4++] = R0;
    JUMP .Lnext;

.Llink:                                             // R0: a root entry with a second table
    SECOND R0, P3, 10, .Lcareful
    R1 = R0 >> 6;
    P1 = R1;
    CC = R0 < R5 (IU);
    IF !CC JUMP .Llength;
    DROP R0
    B[P4++] = R1;                                   // the round had room for it
    JUMP .Lnext;

.Lfar:                                              // R0: a distance's root entry with a second table
    SECOND R0, P2, 8, .Lback
    DROP R0
    REFILL                                          // up to 15 bits taken, 13 more to come
    P5 = P5 + P0;
    JUMP .Ldistance;

.Lwrapped:                                          // they start before window[0]: at the window's end, 32 KB on
    R1 = R0 - R1;                                   // the bytes before its end
    CC = R5 <= R1 (IU);
    IF !CC JUMP .Lback;
    P1 = [SP + 12];
    R0 = [P1 + 8];
    CC = R1 <= R0 (IU);                             // no further back than the output's start
    IF !CC JUMP .Lback;
    R0 = 0x4000 (X);
    R0 <<= 1;
    R2 = R2 + R0;
    JUMP .Lcopy;

.Lend:                                              // R0: the entry, taken: the block's end, or no code
    R0 >>= 6;
    R1 = 256 (X);
    CC = R0 == R1;
    R0 = 1 (X);
    IF CC JUMP .Lout;
.Lback:
    R7 = [SP];
    R6 = [SP + 4];
    P5 = [SP + 8];
.Lcareful:
    R0 = 2 (X);
    JUMP .Lout;
.Llow:
    R0 = 0 (X);
.Lout:
    P0 = [SP + 12];
    [P0] = R7;
    [P0 + 4] = R6;
    [P0 + 12] = P5;
    [P0 + 20] = P4;
    [P0 + 40] = R0;
    SP += 32;
    FP = [SP++];
    (R7:4, P5:3) = [SP++];
    RTS;
.size _xyf_inflate_run, .-_xyf_inflate_run
