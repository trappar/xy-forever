// native/zip.cpp list_end: which names clash. Every pair of an archive's names gets the verdict of the plain rule:
// the same name in any case, or a file where another name has a folder.
#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <vector>
#include "doctest.h"
#include "text.hpp"
#include "zip.hpp"

namespace z = xyf_core::zip;
using xyf_core::Byte;
using xyf_core::U32;
using Names = std::vector<std::string>;

static bool read_bytes(void* context, U32 offset, Byte* out, U32 count) {
    const auto& data = *static_cast<const std::vector<Byte>*>(context);
    for (U32 i = 0; i != count; ++i) out[i] = data[offset + i];
    return true;
}
static void put(std::vector<Byte>& out, U32 value, int bytes) {
    for (int i = 0; i != bytes; ++i) out.push_back(Byte(value >> (8 * i)));
}
// A ZIP directory of empty stored members, alone (Check::names reads nothing else).
static std::vector<Byte> directory(const Names& names) {
    std::vector<Byte> out;
    for (const auto& name : names) {
        put(out, 0x02014b50, 4);
        for (int i = 0; i != 6; ++i) put(out, 0, 4);
        put(out, U32(name.size()), 2);
        for (int i = 0; i != 4; ++i) put(out, 0, 4);
        out.insert(out.end(), name.begin(), name.end());
    }
    const U32 bytes = U32(out.size());
    put(out, 0x06054b50, 4);
    put(out, 0, 4);
    put(out, U32(names.size()), 2);
    put(out, U32(names.size()), 2);
    put(out, bytes, 4);
    put(out, 0, 4);
    put(out, 0, 2);
    return out;
}
static bool counted(void* steps) { return ++*static_cast<U32*>(steps) != 0; }
static z::Status opened(const Names& names, U32* steps = nullptr) {
    std::vector<Byte> data = directory(names);
    static std::vector<z::Entry> entries(4096);
    z::Archive archive;
    U32 none = 0;
    xyf_core::Work work(steps ? steps : &none, counted);
    return z::open_index({&data, U32(data.size()), read_bytes}, z::Limits(), entries.data(), 4096, archive, &work);
}
// The rule: the common part first, then what follows it. A set with both clashes: either (both: set).
static z::Status plain(const Names& names, bool* both = nullptr) {
    if (names.empty()) return z::Status::bounds;
    bool duplicate = false, layout = false;
    for (size_t i = 0; i != names.size(); ++i)
        for (size_t k = 0; k != i; ++k) {
            const std::string &x = names[i], &y = names[k];
            const bool xd = x.back() == '/', yd = y.back() == '/';
            const size_t a = x.size() - xd, b = y.size() - yd, common = a < b ? a : b;
            size_t same = 0;
            while (same != common && xyf_core::text::lower(x[same]) == xyf_core::text::lower(y[same])) ++same;
            if (same != common) continue;
            duplicate = duplicate || a == b;
            layout = layout || (a < b && !xd && y[a] == '/') || (b < a && !yd && x[b] == '/');
        }
    if (both) *both = duplicate && layout;
    return duplicate ? z::Status::duplicate : layout ? z::Status::layout : z::Status::ok;
}

TEST_CASE("zip names: clashes in any order and case") {
    const Names sets[] = {{},
                          {"a"},
                          {"a", "a"},
                          {"a", "A"},
                          {"a", "a/"},
                          {"a/", "a"},
                          {"a/", "A/"},
                          {"a", "a/b"},
                          {"a/b", "A"},
                          {"a/", "a/b"},
                          {"a/b", "a/"},
                          {"a", "a/b/"},
                          {"a/b/", "a"},
                          {"a", "ab"},
                          {"a-", "a/b"},
                          {"a/b", "a/c"},
                          {"a/b", "a/b/c"},
                          {"a/b/c", "a/B"}};
    const z::Status o = z::Status::ok, d = z::Status::duplicate, l = z::Status::layout;
    const z::Status want[] = {z::Status::bounds, o, d, d, d, d, d, l, l, o, o, l, l, o, o, o, l, l};
    for (size_t i = 0; i != sizeof(sets) / sizeof(sets[0]); ++i) {
        CAPTURE(i);
        CHECK(int(opened(sets[i])) == int(want[i]));
        CHECK(int(plain(sets[i])) == int(want[i]));
    }
}
TEST_CASE("zip names: the plain rule's verdict on random sets") {
    std::mt19937 random(1);
    const auto below = [&](unsigned n) { return unsigned(random() % n); };
    U32 seen[3] = {};
    for (int round = 0; round != 20000; ++round) {
        // Some sets sit under a folder path that brings them to the longest name, 255.
        const std::string folder = below(8) ? "" : std::string(120, 'x') + "/" + std::string(125, 'Y') + "/";
        Names names(below(9));
        for (auto& name : names) {
            name = folder;
            const unsigned parts = 1 + below(3);
            for (unsigned part = 0; part != parts; ++part) {
                if (part) name += '/';
                for (unsigned n = 1 + below(2); n; --n) name += "aAb-"[below(4)];
            }
            if (name.size() < 255 && !below(4)) name += '/';
        }
        bool both = false;
        const z::Status want = plain(names, &both), got = opened(names);
        seen[want == z::Status::ok ? 0 : want == z::Status::duplicate ? 1 : 2]++;
        if (got != want && !(both && got == z::Status::layout)) {
            std::string all;
            for (const auto& name : names) all += name + "\n";
            FAIL(all);
        }
    }
    for (U32 n : seen) CHECK(n > 1000); // every verdict came up
}
TEST_CASE("zip names: a full list, and one clash at its end") {
    Names names;
    for (int i = 0; i != 4096; ++i) names.push_back("content/samples/n" + std::to_string(i));
    CHECK(opened(names) == z::Status::ok);
    names.back() = "Content/Samples/N0";
    CHECK(opened(names) == z::Status::duplicate);
    names.back() = "content/samples/n7/x";
    CHECK(opened(names) == z::Status::layout);
    names.push_back("one-more");
    CHECK(opened(names) == z::Status::bounds);
}
TEST_CASE("zip names: the work grows with the names, not with their pairs") {
    std::mt19937 random(1);
    Names names;
    for (int i = 0; i != 4096; ++i) names.push_back("content/samples/n" + std::to_string(i));
    for (int order = 0; order != 3; ++order) {
        U32 steps = 0; // one every 32 comparisons
        CHECK(opened(names, &steps) == z::Status::ok);
        CHECK(steps < 2 * names.size());
        if (order) std::shuffle(names.begin(), names.end(), random);
        else std::reverse(names.begin(), names.end());
    }
}
