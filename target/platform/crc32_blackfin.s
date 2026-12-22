// CRC-32 four bytes at a time for the Blackfin (crc32.cpp, which has the portable loop and the first table):
//   uint32_t xyf_crc32_words(uint32_t running, const void* words, uint32_t count, const uint32_t* table)
// words word aligned, count of them, not 0. The four look-ups of a word overlap: a pointer register written from a
// data register stalls a use of it in the next four cycles, and the compiler, which finishes one look-up before the
// next, waits every time.
// GCC's workaround for the BF707's speculative loads is not applied to a file in assembly: a load in the shadow of a
// conditional branch (the instructions after it, or at its target when it is predicted taken) may start even when the
// branch goes the other way. So each one here must read mapped memory whatever the branch does, never a register of
// the system (a read there can have an effect).
.section .rodata.crc32, "a"
.align 4
after:                                              // the table's entries followed by one, two and three zero bytes
.macro TABLE bytes
    .set index, 0
.rept 256
    .set crc, index
.rept 8 + 8 * \bytes
    .set crc, (crc >> 1) ^ (0xedb88320 & (0 - (crc & 1)))
.endr
    .long crc
    .set index, index + 1
.endr
.endm
    TABLE 1
    TABLE 2
    TABLE 3

.section .text.crc32, "ax"
.align 8
.global _xyf_crc32_words
.type _xyf_crc32_words, STT_FUNC
_xyf_crc32_words:
    [--SP] = (R7:7, P5:3);
    I0 = R1;
    P5 = [SP + 28];                                 // the fourth argument, 12 in, behind the four saved
    P0.H = after;
    P0.L = after;
    R3 = 0x0808 (X);                                // EXTRACT's fields: bits 8..15, and 16..23
    R7 = 0x1008 (X);
    P1 = R2;
    LSETUP(.Lword, .Lword_end) LC0 = P1;
.Lword:
    R1 = [I0++];
    R0 = R0 ^ R1;
    R1 = R0.B (Z);
    P1 = R1;
    R1 = EXTRACT(R0, R3.L) (Z);
    P2 = R1;
    R1 = EXTRACT(R0, R7.L) (Z);
    P3 = R1;
    R0 >>= 24;
    P4 = R0;
    P1 = P0 + (P1 << 2);
    P2 = P0 + (P2 << 2);
    P3 = P0 + (P3 << 2);
    P4 = P5 + (P4 << 2);
    R0 = [P1 + 2048];
    R1 = [P2 + 1024];
    R0 = R0 ^ R1;
    R1 = [P3];
    R0 = R0 ^ R1;
    R1 = [P4];
.Lword_end:
    R0 = R0 ^ R1;
    (R7:7, P5:3) = [SP++];
    RTS;
.size _xyf_crc32_words, .-_xyf_crc32_words
