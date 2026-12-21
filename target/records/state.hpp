#ifndef XYF_STATE_HPP
#define XYF_STATE_HPP
#include <stdint.h>
#include "records/store.hpp"
// Power-safe boot state without rename (docs/storage/state.md, State slots): two alternating slots
// state-a.json / state-b.json, each a JSON record (schema xy-forever.state) whose last fields are "seq" and
// "crc32" (8 hex digits): the CRC-32 of every byte before the comma that precedes it.
// Read: the valid slot with the higher seq wins. Write: rewrite the other slot.
namespace xyf { namespace state {
enum Source : uint32_t { source_none = 0, source_a = 1, source_b = 2 };
struct Slot {
    bool valid;
    uint32_t seq;
    store::State state;
};
// Parses one slot; valid only with a correct trailing crc32 field and a seq. text: length bytes and one more
// writable byte; the parse writes into it.
bool parse_slot(char* text, uint32_t length, Slot& out);
// The slot record (state fields, seq, crc32), NUL-terminated. 0 if capacity is too small.
uint32_t write_slot(const store::State& state, uint32_t seq, char* out, uint32_t capacity);
// Folds one more candidate into the running choice (call for a, then b; text as parse_slot's).
struct Choice {
    Source source;
    uint32_t seq;
    store::State state;
};
void consider(Choice& choice, Source source, char* text, uint32_t length);
// Which slot the next write must replace, and its seq.
void next_write(const Choice& choice, Source& target, uint32_t& seq);
}}
#endif
