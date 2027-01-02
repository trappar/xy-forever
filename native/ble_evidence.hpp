#ifndef XYF_BLE_EVIDENCE_HPP
#define XYF_BLE_EVIDENCE_HPP
#include "ble_owner.hpp"

// Only an in-memory physical decision can be spent. Neither record nor digest encodes a decision.
namespace xyf_core { namespace ble { namespace owner {
class OneAttempt {
    volatile bool held;

public:
    explicit OneAttempt(bool fresh) : held(fresh) {}
    OneAttempt(const OneAttempt&) = delete;
    OneAttempt& operator=(const OneAttempt&) = delete;
    bool consume() {
        const bool yes = held;
        held = false;
        return yes;
    }
};

// Public record followed by the 32-byte identity digest, or explicit zeros without an identity.
// The independently saved original and its raw identifying bytes never belong to the user volume.
constexpr U32 digest_bytes = 32, header_bytes = sizeof(Record) + digest_bytes;
static inline bool encode_digest(Byte* out, const Record& record, const Original& original) {
    if (record.bytes[4] != (original.size ? 2 : 3) || (original.size && original.size != digest_bytes)) return false;
    for (U32 i = 0; i != digest_bytes; ++i) out[i] = original.size ? original.bytes[i] : 0;
    return true;
}
static inline bool decode_digest(Original& out, const Record& record, const Byte* data) {
    if (record.bytes[4] != 2 && record.bytes[4] != 3) return false;
    out.size = record.bytes[4] == 2 ? digest_bytes : 0;
    for (U32 i = 0; i != digest_bytes; ++i) {
        if (!out.size && data[i]) return false;
        out.bytes[i] = data[i];
    }
    return true;
}
}}}
#endif
