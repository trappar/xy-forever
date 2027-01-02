// target/link/blob_table.hpp over a model of yaffs's folder list: what the table finds is the list's own answer, and
// memory that changed under it gives no object, never a wrong one.
#include "doctest.h"
#include "link/blob_table.hpp"
#include <map>
#include <string.h>
#include <string>
#include <vector>
namespace bt = xy_forever::blob_table;
namespace {
const uint32_t folder = 0x1000, first = 0x2000, bytes = 0x80;
struct Yaffs {
    std::vector<uint32_t> memory, table;
    std::map<uint32_t, std::string> names; // object -> its name on the flash
    uint32_t used = 0, reads = 0;
    explicit Yaffs(uint32_t room) : memory((first + room * bytes) / 4), table(bt::slots, 0xdeadbeefu) {
        put(folder + bt::folder_list, folder + bt::folder_list);
        put(folder + bt::folder_list + 4, folder + bt::folder_list);
    }
    void put(uint32_t at, uint32_t value) { memory.at(at / 4) = value; }
    uint32_t word(uint32_t at) const { return memory.at(at / 4); }
    uint32_t half(uint32_t at) const { return word(at) & 0xffffu; }
    uint32_t byte(uint32_t at) const { return word(at & ~3u) >> (at & 3u) * 8 & 0xffu; }
    uint32_t& slot(uint32_t i) { return table.at(i); }
    bool object(uint32_t at, uint32_t in) const {
        return !(at & 3u) && at >= first && at <= memory.size() * 4 - bytes && word(at + 0x1c) == in;
    }
    void name(uint32_t at, char* text) {
        ++reads;
        memset(text, 0, bt::name_room);
        strcpy(text, names.at(at).c_str());
    }
    void set(uint32_t at, const std::string& name) {
        names[at] = name;
        put(at + bt::object_sum, bt::name_sum(name.c_str()));
        put(at + 0x1c, folder);
        put(at + bt::object_header, 1);
        put(at + bt::object_kind, bt::kind_file);
        const uint32_t head = folder + bt::folder_list, next = word(head);
        put(at + 0x20, next);
        put(at + 0x24, head);
        put(next + 4, at + 0x20);
        put(head, at + 0x20);
    }
    uint32_t add(const std::string& name) {
        const uint32_t at = first + used++ * bytes;
        set(at, name);
        return at;
    }
    void remove(uint32_t at) {
        put(word(at + 0x24), word(at + 0x20));
        put(word(at + 0x20) + 4, word(at + 0x24));
        put(at + 0x1c, 0);
    }
    uint32_t walk(const std::string& name) const { // 88a0175a
        const uint32_t head = folder + bt::folder_list;
        for (uint32_t at = word(head); at != head; at = word(at))
            if (names.at(at - 0x20) == name) return at - 0x20;
        return 0;
    }
};
std::string sha(uint32_t seed) {
    std::string name;
    uint32_t x = seed * 2654435761u + 1;
    for (int i = 0; i != 64; ++i) {
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        name += "0123456789abcdef"[x >> 28];
    }
    return name;
}
bt::State started(Yaffs& y) {
    bt::State s = {0, 0, 0};
    CHECK(!bt::find(s, y, sha(1).c_str())); // no table
    bt::start(s, y, folder);
    return s;
}
}

TEST_CASE("blob table: every file is the folder's own answer, at one name read each") {
    Yaffs y(3000);
    std::map<std::string, uint32_t> folder; // yaffs's own walk stops at the same file: every name is there once
    for (uint32_t i = 0; i != 2700; ++i) folder[sha(i)] = y.add(sha(i));
    bt::State s = started(y);
    for (uint32_t i = 0; i != 2800; ++i) {
        const auto own = folder.find(sha(i));
        CHECK(bt::find(s, y, sha(i).c_str()) == (own == folder.end() ? 0 : own->second));
        if (i % 100 == 50) CHECK(y.walk(sha(i)) == (own == folder.end() ? 0 : own->second));
    }
    CHECK(s.count == 2700);
    CHECK(y.reads < 2700 + 2700 / 2); // the rest share a sum with another file
}

TEST_CASE("blob table: two names with the same sum") {
    Yaffs y(8);
    std::string a = sha(1), b, c;
    for (uint32_t i = 2; b.empty() || c.empty(); ++i)
        if (bt::name_sum(sha(i).c_str()) == bt::name_sum(a.c_str())) (b.empty() ? b : c) = sha(i);
    const uint32_t one = y.add(a), two = y.add(b);
    bt::State s = started(y);
    CHECK(bt::find(s, y, a.c_str()) == one);
    CHECK(bt::find(s, y, b.c_str()) == two);
    CHECK(!bt::find(s, y, c.c_str())); // in neither
}

TEST_CASE("blob table: a table kept over a change never answers with another file") {
    Yaffs y(8);
    const uint32_t gone = y.add(sha(1)), renamed = y.add(sha(2)), reused = y.add(sha(3)), kept = y.add(sha(4));
    bt::State s = started(y);
    for (uint32_t i = 1; i != 5; ++i) REQUIRE(bt::find(s, y, sha(i).c_str()));
    y.remove(gone);
    y.remove(renamed);
    y.set(renamed, sha(20));
    y.remove(reused); // its memory is another file's now
    y.set(reused, sha(30));
    for (uint32_t i : {1u, 2u, 3u, 20u, 30u}) {
        const uint32_t found = bt::find(s, y, sha(i).c_str());
        CHECK((!found || found == y.walk(sha(i))));
    }
    CHECK(!bt::find(s, y, sha(1).c_str()));
    CHECK(bt::find(s, y, sha(4).c_str()) == kept);
    y.set(gone, sha(1)); // back again
    bt::start(s, y, folder);
    CHECK(bt::find(s, y, sha(1).c_str()) == gone);
    CHECK(!bt::find(s, y, sha(3).c_str()));
    y.put(kept + bt::object_kind, 3); // the same name, no file any more
    CHECK(!bt::find(s, y, sha(4).c_str()));
}

TEST_CASE("blob table: an entry that is no object of the folder ends the list") {
    Yaffs y(4);
    const uint32_t deep = y.add(sha(1)), other = y.add(sha(2)), top = y.add(sha(3));
    y.put(other + 0x1c, 0);
    bt::State s = started(y);
    CHECK(!bt::find(s, y, sha(1).c_str()));
    CHECK(bt::find(s, y, sha(3).c_str()) == top);
    CHECK(s.count == 1);
    CHECK(deep == y.walk(sha(1))); // yaffs still has it
}

TEST_CASE("blob table: full, and a list without an end") {
    Yaffs y(bt::most + 100);
    for (uint32_t i = 0; i != bt::most + 50; ++i) y.add(sha(i));
    bt::State s = started(y);
    CHECK(!bt::find(s, y, sha(0).c_str())); // the list's last: left to yaffs
    CHECK(s.count == bt::most);
    CHECK(!s.next);
    uint32_t found = 0;
    for (uint32_t i = 0; i != bt::most + 50; ++i) {
        const uint32_t object = bt::find(s, y, sha(i).c_str());
        CHECK((!object || object == first + i * bytes));
        found += object ? 1 : 0;
    }
    CHECK(found == bt::most);
    y.put(first + 0x20, first + 9 * bytes + 0x20); // the last entry leads back into the list
    bt::start(s, y, folder);
    CHECK(!bt::find(s, y, sha(99999).c_str()));
    CHECK(s.count == bt::most);
}

TEST_CASE("blob table: entries yaffs has not loaded, has not written, or that are no files") {
    Yaffs y(8);
    const uint32_t deep = y.add(sha(1)), lazy = y.add(sha(2)), fresh = y.add(sha(3)), other = y.add(sha(4)),
                   top = y.add(sha(5)), sum = y.word(lazy + bt::object_sum);
    y.put(lazy, 0x100); // its sum comes with loading it
    y.put(lazy + bt::object_sum, 0);
    y.put(fresh + bt::object_header, 0);
    y.put(other + bt::object_kind, 3);
    bt::State s = started(y);
    CHECK(bt::find(s, y, sha(5).c_str()) == top);
    for (uint32_t i : {1u, 2u, 3u, 4u}) CHECK(!bt::find(s, y, sha(i).c_str()));
    y.put(lazy, 0); // yaffs's own search loaded it: the table goes on from there
    y.put(lazy + bt::object_sum, sum);
    CHECK(bt::find(s, y, sha(1).c_str()) == deep);
    CHECK(bt::find(s, y, sha(2).c_str()) == lazy);
    CHECK(!bt::find(s, y, sha(3).c_str()));
}

TEST_CASE("blob table: the entries not loaded, each once") {
    Yaffs y(700);
    std::vector<uint32_t> lazy;
    for (uint32_t i = 0; i != 650; ++i) {
        const uint32_t at = y.add(sha(i));
        if (i % 3) continue;
        y.put(at, 0x100);
        if (i % 2) y.put(at + bt::object_kind, bt::kind_hardlink);
        lazy.push_back(at);
    }
    const uint32_t fresh = y.add(sha(1000));
    y.put(fresh, 0x100);
    y.put(fresh + bt::object_header, 0);
    const auto walk = [&](uint32_t stop) { // as A: on from its place in the list until none are left
        uint32_t at = y.word(folder + bt::folder_list), calls = 0;
        std::vector<uint32_t> found;
        while (at && found.size() != stop && ++calls != 2000)
            if (const uint32_t object = bt::unloaded(at, y, folder)) {
                y.put(object, 0);
                found.push_back(object);
            }
        CHECK(calls < 2000);
        return found;
    };
    CHECK(walk(100).size() == 100); // stopped by a change: the walk starts over, no file is read twice
    CHECK(walk(~0u).size() == lazy.size() - 100);
    CHECK(walk(~0u).empty());
    y.put(lazy[5], 0x100); // one that can't be read stays so: passed by
    uint32_t at = y.word(folder + bt::folder_list), found = 0;
    for (uint32_t i = 0; at && i != 2000; ++i) found += bt::unloaded(at, y, folder) == lazy[5];
    CHECK(!at);
    CHECK(found == 1);
}

TEST_CASE("blob table: looking for one not loaded takes a bounded look, and ends at what is no file of the folder") {
    Yaffs y(bt::look_most + 10);
    const uint32_t deep = y.add(sha(0));
    y.put(deep, 0x100);
    for (uint32_t i = 1; i != bt::look_most + 5; ++i) y.add(sha(i));
    uint32_t at = y.word(folder + bt::folder_list);
    CHECK(!bt::unloaded(at, y, folder));
    CHECK(at); // more to look at
    CHECK(bt::unloaded(at, y, folder) == deep);
    at = y.word(folder + bt::folder_list);
    y.put(at - bt::object_link + 0x1c, 0); // another folder's now
    CHECK(!bt::unloaded(at, y, folder));
    CHECK(!at);
}
