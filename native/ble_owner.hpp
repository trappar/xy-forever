#ifndef XYF_BLE_OWNER_HPP
#define XYF_BLE_OWNER_HPP
#include "ble_update.hpp"

// No serial or storage operations.
namespace xyf_core { namespace ble {
// text comes next in the line. In text \1 is a hex digit, \2 a separator of an address, \3 a printable character but ';'
// and \4 the version's last digit.
static __attribute__((noinline, unused)) bool take(const Byte* line, U32 size, U32& at, const char* text,
                                                   App app = App::none) {
    for (; *text; ++text, ++at) {
        if (at >= size) return false;
        const Byte c = line[at], want = Byte(*text);
        const bool ok = want == 1 ? Byte(c - '0') < 10 || Byte((c | 32) - 'a') < 6 :
                        want == 2 ? c == ':' || c == '_' || c == '-' :
                        want == 3 ? c > 0x20 && c < 0x7f && c != ';' :
                        want == 4 ? c == '0' + Byte(app) :
                                    c == want;
        if (!ok) return false;
    }
    return true;
}
// The unescaped name can contain field delimiters. Require the exact fixed header, then
// compare the entire suffix, including any additional fields, without splitting it.
// The digest leaves the version out: it is the same under both.
static __attribute__((noinline, unused)) bool identity_digest(const Byte* line, U32 size, App app, Original& out) {
    constexpr U32 prefix = sizeof("mode:normal;product:OP-XY;sw_version:1.0.1+0;") - 1;
    U32 at = 0;
    if (other(app) == App::none || !line || size > sizeof(Frame::data) ||
        !take(line, size, at,
              "mode:normal;product:OP-XY;sw_version:1.0.\4+0;"
              "mac:\1\1\2\1\1\2\1\1\2\1\1\2\1\1\2\1\1;serial:\3",
              app))
        return false;
    while (take(line, size, at, "\3")) {}
    // Both application versions can include the eight-byte product serial before the name.
    // It never substitutes for the module serial. Keep the whole field in the hashed suffix.
    U32 value = at;
    if (take(line, size, value, ";product_serial:\3\3\3\3\3\3\3\3")) at = value;
    if (!take(line, size, at, ";name:") || size - at <= 15) return false;
    // The name itself is unescaped. Check the fixed trailing field from the end.
    at = size - 15;
    if (!take(line, size, at, ";sku:\3\3\3\3\3\3\3\3\3\3")) return false;
    hash::Sha256 sha;
    hash::Digest digest;
    if (!sha.update(line + prefix, size - prefix) || !sha.finish(digest)) return false;
    out.size = sizeof(digest.bytes);
    for (U32 i = 0; i != out.size; ++i) out.bytes[i] = digest.bytes[i];
    return true;
}
namespace owner {
// target: the version to install. original: the other one, which the chip had before.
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
