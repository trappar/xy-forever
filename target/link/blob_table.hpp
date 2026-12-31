#ifndef XYF_BLOB_TABLE_HPP
#define XYF_BLOB_TABLE_HPP
#include <stdint.h>
// A's table of the files in blobs/, from yaffs's 16-bit sum of a name to the file's object. yaffs looks a name up by
// walking its folder's list, so with thousands of blobs each stat by path walks thousands of entries.
// It only ever finds: what it answers is checked on the object itself (its folder, kind and full name), and a name it
// does not find, or finds in doubt, is looked up by yaffs as before. Whoever owns it drops it before a mount, an
// unmount and any change of names: its objects are yaffs's own memory.
// yaffs_obj (1.2.1 listing): lazy bit +0x01 (88a00f36), sum +0x04 (88a017be), device +0x08, folder +0x1c, its place in
// the folder's list +0x20 (next; the list starts at the folder's +0x68: 88a01788), header's page +0x28, type +0x64.
namespace xy_forever { namespace blob_table {
static const uint32_t slots = 8192, most = 6144; // most: files in the table, so that a search ends soon
static const uint32_t name_length = 64, name_room = 0x100; // the stock name reader's buffer
static const uint32_t object_lazy = 0x01, object_sum = 0x04, object_link = 0x20, object_header = 0x28,
                      object_kind = 0x64, folder_list = 0x68, kind_file = 1, kind_hardlink = 4;

struct State {
    uint32_t folder; // blobs/'s object; 0: no table
    uint32_t next;   // the list entry to go on from; 0: the whole list is in, or the table is full
    uint32_t count;
};

// yaffs's sum of a name (889fd5ec): its characters' low 5 bits, each times its place.
inline uint32_t name_sum(const char* name) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i != 126 && name[i]; ++i) sum += (i + 1) * (uint32_t(uint8_t(name[i])) & 0x1fu);
    return sum & 0xffffu;
}
inline uint32_t first_slot(uint32_t sum) { return (sum * 0x9e3779b1u) >> 19; }
static_assert(slots == 1u << (32 - 19), "first_slot covers the table");

// Yaffs: word, half and byte read its memory, slot(i) is the table's, object(address, folder) whether an object of the
// mount in this folder can be there, name(object, text) the stock name reader.
template<class Yaffs> void start(State& s, Yaffs& y, uint32_t folder) {
    for (uint32_t i = 0; i != slots; ++i) y.slot(i) = 0;
    s.folder = folder;
    s.next = y.word(folder + folder_list);
    s.count = 0;
}
// On along the list, as far as yaffs has loaded its entries (a mount from the checkpoint loads each on first use; the
// sum comes with that). Every step adds to count, so a list that does not end fills the table and stops.
template<class Yaffs> void read_on(State& s, Yaffs& y) {
    const uint32_t end = s.folder + folder_list;
    while (s.next) {
        const uint32_t object = s.next - object_link;
        if (s.next == end || s.count == most || !y.object(object, s.folder)) {
            s.next = 0;
            return;
        }
        const bool written = int32_t(y.word(object + object_header)) > 0;
        if (written && (y.byte(object + object_lazy) & 1u)) return;
        const uint32_t kind = y.word(object + object_kind);
        ++s.count;
        if (written && (kind == kind_file || kind == kind_hardlink)) {
            uint32_t i = first_slot(y.half(object + object_sum));
            while (y.slot(i)) i = (i + 1) & (slots - 1);
            y.slot(i) = object;
        }
        s.next = y.word(s.next);
    }
}
// The next entry from at (a place in the folder's list) that yaffs has not loaded, at then past it: of any kind, as
// yaffs's own search loads them (most blobs are hard links). 0: none within look_most entries, or none are left (at 0).
static const uint32_t look_most = 256;
template<class Yaffs> uint32_t unloaded(uint32_t& at, Yaffs& y, uint32_t folder) {
    for (uint32_t left = look_most; left; --left) {
        const uint32_t object = at - object_link;
        if (at == folder + folder_list || !y.object(object, folder)) return at = 0;
        at = y.word(at);
        if ((y.byte(object + object_lazy) & 1u) && int32_t(y.word(object + object_header)) > 0) return object;
    }
    return 0;
}
#if defined(__bfin__)
// name's address stays beside its call in the loop, where the builder's straight-line call audit resolves it.
#define XYF_CALL_IN_LOOP __attribute__((noinline, optimize("no-move-loop-invariants")))
#else
#define XYF_CALL_IN_LOOP
#endif
template<class Yaffs> XYF_CALL_IN_LOOP uint32_t probe(const State& s, Yaffs& y, const char* name, uint32_t sum) {
    char text[name_room];
    uint32_t i = first_slot(sum);
    for (uint32_t left = slots; left && y.slot(i); --left, i = (i + 1) & (slots - 1)) {
        const uint32_t object = y.slot(i);
        if (!y.object(object, s.folder) || y.half(object + object_sum) != sum) continue;
        const uint32_t kind = y.word(object + object_kind);
        if (kind != kind_file && kind != kind_hardlink) continue;
        text[0] = 0;
        y.name(object, text);
        uint32_t n = 0;
        while (n != name_length && text[n] == name[n]) ++n;
        if (n == name_length && !text[n]) return object;
    }
    return 0;
}
// The object of the blob with this name (64 characters), or 0: ask yaffs.
template<class Yaffs> uint32_t find(State& s, Yaffs& y, const char* name) {
    if (!s.folder) return 0;
    const uint32_t sum = name_sum(name), object = probe(s, y, name, sum);
    if (object || !s.next) return object;
    read_on(s, y);
    return probe(s, y, name, sum);
}
}}
#endif
