#ifndef XYF_EMMC_FAKE_HPP
#define XYF_EMMC_FAKE_HPP
#include <stdint.h>

// Scripted reads only. No pointer conversion, target hooks or register storage. Keep this freestanding.
namespace emmc_transport_mock {
enum Fault {
    none,
    lost,
    early,
    missed,
    stale,
    stale_timeout,
    consumed_timeout,
    irq,
    late,
    late_irq,
    uncleared,
    silent,
    wrong_crc,
    wrong_index,
    mask_failed,
    unmask_failed,
    mask_race,
    spurious,
    flush_error,
    switch_error,
    lost_detect,
    late_done,
    after_clear,
    after_restore,
    changed_command
};
struct Bus {
    Fault fault = none;
    uint32_t role = 0, handle = 0x11b00200, type = 3, address = 0x5a7e, xfer = 0;
    uint32_t first = 0x11802f80, second = 0x11803180, partition = 0, cache = 1, revision = 8;
    uint32_t size = 1024, earlier = 1024;
    uint32_t cmd = 0x20002251, response = 0x900, control = 16, dma = 0x600, mask_bits = 0xffc2, raw = 0, latch = 0;
    uint32_t requests = 0, reads = 0, samples = 0, mmrs = 0, accesses = 0, ack = 0, syncs = 0, switches = 0;
    uint32_t errors = 0, arg = 0, clock = 0, stage = 0, masks = 0;
    bool allowed = true, invalid = false, drift = false;
    uint32_t immediate = 0, quiet_reads = 0;
    uint32_t now_ms() { return ++clock; }
    bool exclusive() const { return allowed && !(fault == lost && requests == 2); }
    uint32_t word(uint32_t at) {
        ++accesses;
        switch (at) {
        case 0x88073000: return handle;
        case 0x11b00298: return 0x88072d8c;
        case 0x11b0029c: return 1;
        case 0x880730f8: return type;
        case 0x11802f50: return second;
        case 0x11802f4c: return first;
        case 0x11b002ac: return latch;
        case 0x11b002a4: return xfer;
        case 0x11b002a8:
        case 0x88072d90: return 0;
        default: invalid = true; return 0;
        }
    }
    uint32_t half(uint32_t at) {
        if (at != 0x880730f4) invalid = true;
        return address;
    }
    uint32_t byte(uint32_t at) {
        ++accesses;
        if (at == 0x8807cac4) return role;
        if (at == 0x11907ab4 || at == 0x88072d8c) return 1;
        const uint32_t base = at < 0x11803180 ? 0x11802f80 : 0x11803180;
        const uint32_t off = at - base;
        if (off == 192) return revision;
        if (off == 179) return partition;
        if (off == 33) return cache;
        if (off >= 249 && off <= 252) return ((base == second ? size : earlier) >> (8 * (off - 249))) & 255;
        invalid = true;
        return 0;
    }
    uint32_t mmr(uint32_t at) {
        ++mmrs;
        switch (at) {
        case 0x20076000: ++samples; return control;
        case 0x20076080: return dma;
        case 0x20076024: return mask_bits;
        case 0x2007602c: return drift && samples > 1 ? cmd ^ 1 : cmd;
        case 0x20076044:
            if (!stage && ack && ++quiet_reads == 2) {
                if (fault == late_done) raw |= 4;
                if (fault == after_clear) latch = 2;
                if (fault == changed_command) cmd ^= 1;
                if (masks == 2 && fault == after_restore) latch = 0x100;
            }
            if (stage == 2) {
                // Submit first, then acceptance with no DONE. Command 2 may lose the pending interval.
                stage = 3;
                cmd &= 0x7fffffff;
            } else if (stage == 3 && !(requests == 2 && fault == missed)) {
                stage = 4;
            } else if (stage == 3 || stage == 4) {
                if (requests == 2 && fault == silent) {
                    clock += 10000;
                    return 0;
                }
                stage = 5;
                raw |= 4;
                if (fault == lost_detect) raw ^= 1;
                if (requests == 4 && fault == stale_timeout) raw |= 0x100;
                if (requests == 4 && fault == consumed_timeout) latch = 0x100;
                if (requests == 2) {
                    raw |= errors;
                    if (fault == early) cmd |= 1u << 31;
                    if (fault == irq) latch = 1u << 6;
                    if (fault == wrong_crc) cmd &= ~0x100u;
                    if (fault == wrong_index) cmd ^= 1u;
                }
            }
            return raw;
        case 0x20076030:
            ++reads;
            if (!requests) return response;
            if (stage != 5 || !(raw & 4)) invalid = true;
            if (requests == 2 && fault == late) raw |= 1u << 8;
            if (requests == 4 && fault == flush_error) return 0x900u | (1u << 19);
            if (requests == 4 && fault == switch_error) return 0x980;
            if (requests == (fault == spurious ? 4u : 3u)) return 0xe00;
            return response;
        default: invalid = true; return 0;
        }
    }
    void mask(uint32_t value) {
        ++masks;
        quiet_reads = 0;
        if (value && value != 0xffc2) invalid = true;
        if (fault == mask_race) latch = 1u << 1;
        if ((!value && fault == mask_failed) || (value && fault == unmask_failed)) return;
        mask_bits = value;
    }
    void argument(uint32_t value) {
        if (stage || mask_bits || requests >= 5) invalid = true;
        arg = value;
        stage = 1;
    }
    void submit(uint32_t value) {
        ++requests;
        const bool flush = requests == 2;
        if (stage != 1 || mask_bits || arg != (flush ? 0x03200100u : 0x5a7e0000u) ||
            value != (flush ? 0xa0002146u : 0xa000214du))
            invalid = true;
        if (flush) ++switches;
        cmd = value;
        stage = 2;
        if (immediate & (1u << requests)) cmd &= 0x7fffffff;
        if (requests == 4 && fault == stale) raw |= 4;
    }
    void clear(uint32_t value) {
        if (value != 4 || stage != 5 || reads != requests) invalid = true;
        ++ack;
        quiet_reads = 0;
        if (requests == 2 && fault == uncleared) return;
        if (requests == 2 && fault == late_irq) latch = 1u << 1;
        raw &= ~value;
        stage = 0;
    }
    void sync() { ++syncs; }
};
}
#endif
