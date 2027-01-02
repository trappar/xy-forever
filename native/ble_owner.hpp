#ifndef XYF_BLE_OWNER_HPP
#define XYF_BLE_OWNER_HPP
#include "ble_update.hpp"

// Usable by a transmit-free rehearsal. No serial or storage operations.
namespace xyf_core { namespace ble {
static inline bool take(const Byte* line, U32 size, U32& at, const char* key) {
    for (; *key; ++at, ++key)
        if (at >= size || line[at] != Byte(*key)) return false;
    return true;
}
// The unescaped name can contain field delimiters. Require the exact fixed header, then
// compare the entire suffix, including any additional fields, without splitting it.
static inline bool identity_digest(const Byte* line, U32 size, bool original, Original& out) {
    const char* header =
        original ? "mode:normal;product:OP-XY;sw_version:1.0.1+0;" : "mode:normal;product:OP-XY;sw_version:1.0.2+0;";
    constexpr U32 prefix = sizeof("mode:normal;product:OP-XY;sw_version:1.0.1+0;") - 1;
    U32 at = 0;
    if (!line || size > sizeof(Frame::data) || !take(line, size, at, header) || !take(line, size, at, "mac:"))
        return false;
    for (U32 i = 0, separator = 2; i != 17; ++i) {
        if (at >= size) return false;
        const Byte c = line[at++];
        if (i == separator) {
            separator += 3; // no division runtime on Blackfin
            if (c != ':' && c != '_' && c != '-') return false;
        } else if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F')) return false;
    }
    if (!take(line, size, at, ";serial:")) return false;
    const U32 serial = at;
    while (at < size && line[at] != ';') {
        if (line[at] <= 0x20 || line[at] >= 0x7f) return false;
        ++at;
    }
    if (at == serial) return false;
    // Both application versions can include the eight-byte product serial before the name.
    // It never substitutes for the module serial. Keep the whole field in the hashed suffix.
    U32 value = at;
    if (take(line, size, value, ";product_serial:")) {
        at = value;
        for (U32 i = 0; i != 8; ++i) {
            if (at >= size || line[at] <= 0x20 || line[at] >= 0x7f || line[at] == ';') return false;
            ++at;
        }
    }
    if (!take(line, size, at, ";name:") || size - at <= 15) return false;
    // The name itself is unescaped. Check the fixed trailing field from the end.
    at = size - 15;
    if (!take(line, size, at, ";sku:")) return false;
    for (; at < size; ++at)
        if (line[at] <= 0x20 || line[at] >= 0x7f || line[at] == ';') return false;
    hash::Sha256 sha;
    hash::Digest digest;
    if (!sha.update(line + prefix, size - prefix) || !sha.finish(digest)) return false;
    out.size = sizeof(digest.bytes);
    for (U32 i = 0; i != out.size; ++i) out.bytes[i] = digest.bytes[i];
    return true;
}
namespace owner {
enum class Version { unknown, original, target, absent };
enum class Evidence { none, writing, checking, failed, complete, damaged };
enum class Action { idle, review, confirm, verify, write, capture };

// fresh is a new physical decision for this one invocation. No stored value can supply it.
// The caller separately enforces the pinned input, power, loader and independent backup checks.
static inline Action decide(Version observed, Evidence record, bool fresh, bool identity, U32 launches) {
    if (observed == Version::unknown) return Action::review;
    if (observed == Version::target) {
        if (record == Evidence::none && !identity && !fresh) return Action::idle;
        if (!identity || record == Evidence::damaged) return Action::review;
        if (record == Evidence::none || record == Evidence::complete) return fresh ? Action::verify : Action::review;
        if (record != Evidence::checking && record != Evidence::writing && record != Evidence::failed)
            return Action::review;
        // An application start can migrate the identity page. A file cannot request that
        // transition, even if it claims a previous launch failed. Never rewrite a target.
        if (launches > attempts) return Action::review;
        return fresh ? Action::verify : Action::confirm;
    }
    if (observed != Version::original && observed != Version::absent) return Action::review;
    if (observed == Version::absent && !identity) return Action::review;
    if (fresh) return identity ? Action::write : Action::capture;
    if (record == Evidence::damaged) return Action::review;
    if (observed == Version::original && (record == Evidence::none || record == Evidence::complete))
        return Action::idle;
    return Action::confirm;
}
}
}}
#endif
