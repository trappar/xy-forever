#include "records/state.hpp"
#include "platform/crc32.hpp"
#include "../../native/json.hpp"
namespace xyf { namespace state {
namespace json = xyf_core::json;
namespace {
void zero(void* p, uint32_t n) {
    for (uint32_t i = 0; i != n; ++i) static_cast<char*>(p)[i] = 0;
}
void copy_state(store::State& to, const store::State& from) {
    const char* f = reinterpret_cast<const char*>(&from);
    char* t = reinterpret_cast<char*>(&to);
    for (uint32_t i = 0; i != sizeof(store::State); ++i) t[i] = f[i];
}
// A text field into out (capacity bytes with the NUL); an id must be valid_id. Absent: "".
bool field(const json_t* root, const char* name, char* out, uint32_t capacity, bool id) {
    out[0] = 0;
    if (!json::get(root, name)) return true;
    const char* v = json::text_field(root, name, capacity - 1);
    if (!v || (id && !store::valid_id(v))) return false;
    for (uint32_t i = 0; (out[i] = v[i]); ++i) {}
    return true;
}
const char crc_tag[] = ",\"crc32\":\"";
const uint32_t crc_tag_bytes = sizeof(crc_tag) - 1;
}

bool parse_slot(char* text, uint32_t length, Slot& out) {
    zero(&out, sizeof(out));
    if (!text || length < crc_tag_bytes || length > store::max_text) return false;
    // The crc32 field is the last one: the CRC-32 of every byte before its comma.
    uint32_t at = length - crc_tag_bytes + 1;
    for (bool found = false; !found;) {
        if (!at--) return false;
        found = true;
        for (uint32_t i = 0; found && i != crc_tag_bytes; ++i) found = text[at + i] == crc_tag[i];
    }
    const uint32_t crc = crc::update(0, reinterpret_cast<const uint8_t*>(text), at);
    json_t pool[json::small_count];
    const json::Document d = json::parse_in_place(text, length, pool, json::small_count, json::state_schema);
    if (d.status != json::ok) return false;
    const char* c = json::text_field(d.root, "crc32", 8);
    uint32_t expected = 0, n = 0;
    for (; c && c[n]; ++n) {
        const char h = c[n];
        const uint32_t v = h >= '0' && h <= '9' ? uint32_t(h - '0') :
                           h >= 'a' && h <= 'f' ? uint32_t(h - 'a' + 10) :
                                                  16;
        if (v == 16) return false;
        expected = expected << 4 | v;
    }
    store::State& s = out.state;
    if (n != 8 || expected != crc || !json::unsigned_value(json::get(d.root, "seq"), out.seq) ||
        !field(d.root, "default", s.default_id, sizeof(s.default_id), true) ||
        !field(d.root, "once", s.once, sizeof(s.once), true) ||
        !field(d.root, "stage2", s.stage2, sizeof(s.stage2), false) ||
        !field(d.root, "stage2_previous", s.stage2_previous, sizeof(s.stage2_previous), false))
        return false;
    const json_t* tries = json::get(d.root, "stage2_tries");
    if (tries && !json::unsigned_value(tries, s.stage2_tries)) return false;
    out.valid = true;
    return true;
}

uint32_t write_slot(const store::State& s, uint32_t seq, char* out, uint32_t capacity) {
    json::Writer w;
    w.begin(out, capacity, json::state_schema);
    if (s.default_id[0]) w.text("default", s.default_id);
    if (s.once[0]) w.text("once", s.once);
    if (s.stage2[0]) w.text("stage2", s.stage2);
    if (s.stage2_previous[0]) w.text("stage2_previous", s.stage2_previous);
    if (s.stage2_tries) w.number("stage2_tries", s.stage2_tries);
    w.number("seq", seq);
    const uint32_t crc = crc::update(0, reinterpret_cast<const uint8_t*>(out), w.bytes);
    char hex[9];
    for (uint32_t i = 0; i != 8; ++i) hex[i] = "0123456789abcdef"[(crc >> (28 - 4 * i)) & 15u];
    hex[8] = 0;
    w.text("crc32", hex);
    const uint32_t n = w.end();
    if (!n || n == capacity) return 0;
    out[n] = 0;
    return n;
}

void consider(Choice& choice, Source source, char* text, uint32_t length) {
    Slot slot;
    if (!parse_slot(text, length, slot)) return;
    if (choice.source != source_none && slot.seq <= choice.seq) return;
    choice.source = source;
    choice.seq = slot.seq;
    copy_state(choice.state, slot.state);
}

void next_write(const Choice& choice, Source& target, uint32_t& seq) {
    target = choice.source == source_a ? source_b : source_a;   // replace the older/invalid slot
    seq = choice.source == source_a || choice.source == source_b ? choice.seq + 1 : 1;
}
}}
