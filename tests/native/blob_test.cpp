// target/content/blob_gc.hpp: verified blob publication and streaming GC, including every cut boundary.
#include "doctest.h"
#include "content/blob_gc.hpp"
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace b = xyf::blob;

namespace {
struct Io {
    struct Handle {
        std::string path;
        size_t at;
    };
    std::map<std::string, std::string> files;
    std::map<int, Handle> handles;
    std::set<std::string> dirs;
    int next = 0, writes = 0, short_at = 0, full_at = 0; // the write that takes half, the one refused (1: the first)
    bool damage = false;                                 // what is written lands wrong
    int open(const char* p, bool write) {
        if (!write && !files.count(p)) return -2;
        if (write) files[p] = "";
        handles[++next] = {p, 0};
        return next;
    }
    int close(int fd) {
        handles.erase(fd);
        return 0;
    }
    int read(int fd, uint8_t* out, uint32_t n) {
        auto& h = handles.at(fd);
        const auto& s = files.at(h.path);
        const size_t count = std::min<size_t>(n, s.size() - h.at);
        memcpy(out, s.data() + h.at, count);
        h.at += count;
        return int(count);
    }
    std::vector<uint8_t> kept; // read_keep's bytes: gone at the next read (the address sanitizer sees a late use)
    int read_keep(int fd, xyf_core::hash::Sha256& sha, uint8_t*, const uint8_t*& bytes) {
        std::vector<uint8_t>(8192).swap(kept);
        const int n = read(fd, kept.data(), 8192u);
        bytes = kept.data();
        return n <= 0 ? n : sha.update(bytes, uint32_t(n)) ? n : -1;
    }
    int read_hash(int fd, xyf_core::hash::Sha256& sha, uint8_t* out = 0, uint32_t room = 0) {
        uint8_t piece[8192];
        const int n = read(fd, piece, sizeof(piece));
        if (n <= 0 || (out && uint32_t(n) > room)) return n;
        if (out) memcpy(out, piece, size_t(n));
        return sha.update(piece, uint32_t(n)) ? n : -1;
    }
    int write(int fd, const uint8_t* data, uint32_t n) {
        REQUIRE(n <= b::write_piece);
        if (++writes == full_at) return -1;
        if (writes == short_at) n /= 2;
        std::string& file = files[handles.at(fd).path];
        file.append(reinterpret_cast<const char*>(data), n);
        if (damage) file.back() ^= 1;
        return int(n);
    }
    int mkdir(const char* p) {
        dirs.insert(p);
        return 0;
    }
    int unlink(const char* p) {
        files.erase(p);
        return 0;
    }
    int rename(const char* from, const char* to) {
        if (!files.count(from) || files.count(to)) return -1;
        files[to] = files.at(from);
        files.erase(from);
        return 0;
    }
    std::map<std::string, uint32_t> children(const char* folder) const {
        std::map<std::string, uint32_t> found;
        const std::string prefix = std::string(folder) + "/";
        for (const std::string& link : dangling) // (each lies in a folder of its own)
            if (!link.compare(0, prefix.size(), prefix)) {
                const size_t slash = link.find('/', prefix.size());
                found[link.substr(prefix.size(), slash - prefix.size())] = slash == std::string::npos ? 2 : 1;
            }
        for (auto f = files.lower_bound(prefix); f != files.end() && !f->first.compare(0, prefix.size(), prefix); ++f) {
            const std::string tail = f->first.substr(prefix.size());
            const size_t slash = tail.find('/');
            found[tail.substr(0, slash)] = slash == std::string::npos ? 0 : 1;
        }
        return found;
    }
    int list_one(const char* folder, uint32_t skip, char* name, uint32_t& kind) {
        const std::map<std::string, uint32_t> found = children(folder);
        if (skip >= found.size()) return 0;
        auto it = found.begin();
        std::advance(it, skip);
        strcpy(name, it->first.c_str());
        kind = it->second;
        return 1;
    }
    // A folder read in order: its children when it opened; readdirs counted.
    std::map<uint32_t, std::vector<std::pair<std::string, uint32_t>>> folders;
    uint32_t next_dir = 0x80000000u, readdirs = 0;
    int open_dir(const char* folder, uint32_t& dir) {
        const std::map<std::string, uint32_t> found = children(folder);
        if (found.empty()) return 0;
        dir = ++next_dir;
        folders[dir].assign(found.rbegin(), found.rend());
        return 1;
    }
    int read_dir(uint32_t dir, char* name, uint32_t& kind) {
        ++readdirs;
        auto& left = folders.at(dir);
        if (left.empty()) return 0;
        strcpy(name, left.back().first.c_str());
        kind = left.back().second;
        left.pop_back();
        return 1;
    }
    std::set<std::string> dangling; // links to nothing: open calls them missing, their folder lists them
    int absent(const char* p) { return !files.count(p) && !dangling.count(p); }
    std::map<std::string, uint32_t> counts; // a pack's files, by its record
    uint32_t pack_files(const char* id) { return counts.count(id) ? counts[id] : 0; }
    int close_dir(uint32_t dir) { return folders.erase(dir) ? 0 : -1; }
};
static std::string digest(const std::string& data, uint8_t* out = nullptr) {
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    h.reset();
    h.update(reinterpret_cast<const uint8_t*>(data.data()), uint32_t(data.size()));
    h.finish(d);
    std::string hex;
    for (int i = 0; i != 32; ++i) {
        if (out) out[i] = d.bytes[i];
        hex += "0123456789abcdef"[d.bytes[i] >> 4];
        hex += "0123456789abcdef"[d.bytes[i] & 15];
    }
    return hex;
}
static std::string blob(const std::string& data) { return std::string(b::root) + "/" + digest(data); }
static int copy(Io& io, int stop = -1) {
    b::Copy c;
    uint8_t expected[32];
    digest(io.files.at("/source"), expected);
    REQUIRE(b::begin(c, "/source", "/scratch/blob.part", expected));
    for (int step = 0; step != 1000; ++step) {
        if (step == stop) return step;
        const int result = b::advance(c, io);
        if (result < 0) return -1;
        if (result) { // checked: published over the target, as every caller does
            io.unlink(c.target);
            return io.rename(c.temporary, c.target) ? -1 : step;
        }
    }
    FAIL("no end");
    return -1;
}
static int collect(Io& io, int stop = -1, bool live = false) {
    b::Collect g;
    std::vector<uint8_t> workspace(4096);
    b::collect_begin(g, workspace.data(), uint32_t(workspace.size()), live);
    for (int step = 0; step != 10000; ++step) {
        if (step == stop) return step;
        int result = b::collect_step(g, io);
        if (result) return result < 0 ? -1 : step;
    }
    FAIL("no end");
    return -1;
}
}  // namespace

TEST_CASE("copy, gc, shared references and every cut") {
    Io seed;
    for (int i = 0; i != 13000; ++i) seed.files["/source"] += char(i % 251); // two reads, 4 KiB writes, a short end
    Io completed = seed;
    const int copies = copy(completed);
    REQUIRE((copies > 10 && completed.files.at(blob(seed.files.at("/source"))) == seed.files.at("/source")));
    for (int cut = 0; cut <= copies; ++cut) {
        Io io = seed;
        copy(io, cut);
        io.handles.clear();
        REQUIRE((!io.files.count(blob(seed.files.at("/source"))) ||
                 io.files.at(blob(seed.files.at("/source"))) == seed.files.at("/source")));
        REQUIRE((copy(io) >= 0 && io.files.at(blob(seed.files.at("/source"))) == seed.files.at("/source")));
    }
    REQUIRE(completed.writes == 4);
    for (int at = 1; at <= completed.writes; ++at) {
        Io io = seed;
        io.short_at = at; // the rest goes in the next write
        REQUIRE((copy(io) > 0 && io.files.at(blob(seed.files.at("/source"))) == seed.files.at("/source")));
        io = seed;
        io.full_at = at;
        REQUIRE((copy(io) == -1 && !io.files.count(blob(seed.files.at("/source")))));
    }
    Io damaged = seed;
    damaged.damage = true;
    REQUIRE((copy(damaged) == -1 && !damaged.files.count(blob(seed.files.at("/source"))))); // the read-back's
    Io refs;
    const std::string a = "/yaffs2/xy-forever/firmware/a/content.sha256";
    const std::string z = "/yaffs2/xy-forever/firmware/z/files.sha256";
    refs.files[a] = digest("shared") + "  display/shared.svg\n" + digest("old") + "  sounds/old.aif\n";
    refs.files[z] = digest("shared") + "  content/display/shared.svg\n" + digest("metadata") + "  info.txt\n";
    for (const char* data : {"shared", "old", "dead", "metadata"}) refs.files[blob(data)] = data;
    completed = refs;
    const int steps = collect(completed);
    REQUIRE((steps > 10 && !completed.files.count(blob("metadata")) && !completed.files.count(blob("dead")) &&
             completed.files.count(blob("shared")) && completed.files.count(blob("old"))));
    for (int cut = 0; cut <= steps; ++cut) {
        Io io = refs;
        collect(io, cut);
        io.handles.clear();
        REQUIRE((io.files.count(blob("shared")) && io.files.count(blob("old"))));
        REQUIRE((collect(io) >= 0 && io.files.count(blob("shared")) && !io.files.count(blob("dead"))));
    }
    completed.files.erase(a);
    REQUIRE(collect(completed) >= 0);
    REQUIRE((completed.files.count(blob("shared")) && !completed.files.count(blob("old"))));
    completed.files.erase(z);
    REQUIRE((collect(completed) >= 0 && !completed.files.count(blob("shared"))));
    {
        Io io = refs;
        b::Collect g;
        alignas(4) uint8_t tiny[32];
        b::collect_begin(g, tiny, sizeof(tiny));
        int result = 0;
        for (int n = 0; n != 1000 && !result; ++n) result = b::collect_step(g, io);
        REQUIRE((result == -1 && io.files.count(blob("dead")) && io.files.count(blob("shared"))));
    }
    for (const char* invalid : {"version=2\n", "", "bad", "00  ../escape\n"}) {
        Io io = refs;
        io.files[a] = invalid;
        REQUIRE((collect(io) == -1 && io.files.count(blob("shared")) && io.files.count(blob("old")) &&
                 io.files.count(blob("dead"))));
    }
}

TEST_CASE("the blob folder is read once, in order; a full workspace frees in rounds") {
    Io io;
    std::vector<std::pair<std::string, std::string>> lines; // (path, hash)
    for (int i = 0; i != 2000; ++i) {
        const std::string data = "kept" + std::to_string(i);
        io.files[blob(data)] = data;
        lines.emplace_back("k/" + std::to_string(100000 + i), digest(data));
    }
    std::string list;
    for (const auto& l : lines) list += l.second + "  " + l.first + "\n";
    io.files["/yaffs2/xy-forever/firmware/a/content.sha256"] = list;
    for (int i = 0; i != 300; ++i) io.files[blob("dead" + std::to_string(i))] = "x";
    const auto run = [](Io& io, uint32_t room) {
        b::Collect g;
        std::vector<uint8_t> workspace((2000 + room) * 32);
        b::collect_begin(g, workspace.data(), uint32_t(workspace.size()));
        for (int n = 0; n != 1000000; ++n)
            if (const int r = b::collect_step(g, io)) return r == 1 && g.dir == 0 && g.fd < 0 ? int(g.removed) : -1;
        return -2;
    };
    Io once = io;
    REQUIRE(run(once, 1000) == 300);
    CHECK(once.readdirs == 2300 + 1); // every entry once, then the end: never a readdir per entry before it
    Io rounds = io;
    REQUIRE(run(rounds, 7) == 300); // rounds of at most 7, the folder read again after each
    for (int i = 0; i != 300; ++i) CHECK(!rounds.files.count(blob("dead" + std::to_string(i))));
    for (int i = 0; i != 2000; ++i) CHECK(rounds.files.count(blob("kept" + std::to_string(i))));
    Io full = io;
    CHECK(run(full, 0) == -1); // the references fill it: nothing deleted
    CHECK(full.files.size() == io.files.size());
}

TEST_CASE("the live factory set stays while a firmware without content of its own remains") {
    Io io;
    const std::string mine = "/yaffs2/xy-forever/firmware/mine/files.sha256";
    io.files[mine] = digest("os") + "  os.ldr\n";
    io.files[xyf::content::managed_list] = digest("base") + "  samples/s.wav\n";
    for (const char* data : {"base", "live", "gone"}) io.files[blob(data)] = data;
    Io official = io;                                  // no content record: the migrated 1.2.1 set is live
    REQUIRE(collect(official) >= 0);
    CHECK(official.files.count(blob("base")));
    CHECK_FALSE(official.files.count(blob("gone")));
    std::string record = R"({"state":"installed","entry":"opxy-126","files":[)"; // longer than one read
    for (int i = 0; i != 60; ++i) record += "\n[\"samples/" + std::to_string(i) + ".wav\",\"" + digest("x") + "\"],";
    io.files[xyf::content::record_path] = record + "\n[\"samples/s.wav\",\"" + digest("live") + "\"]\n]}\n";
    Io installed = io;
    REQUIRE(collect(installed) >= 0);
    CHECK(installed.files.count(blob("live")));
    CHECK_FALSE(installed.files.count(blob("base")));
    CHECK_FALSE(installed.files.count(blob("gone")));
    installed.files.erase(mine);
    REQUIRE(collect(installed, -1, true) >= 0); // the idle menu's: a switch away still needs the blob
    CHECK(installed.files.count(blob("live")));
    REQUIRE(collect(installed) >= 0);
    CHECK_FALSE(installed.files.count(blob("live")));
}

TEST_CASE("an Open-XY overlay retains the migrated factory set until the last overlay is gone") {
    Io io;
    const std::string entry = "/yaffs2/xy-forever/firmware/overlay/files.sha256";
    io.files[entry] = digest("overlay") + "  content/display/a.svg\n" + digest("os") + "  os.ldr\n";
    io.files[xyf::content::managed_list] = digest("base") + "  samples/s.wav\n";
    for (const char* data : {"base", "gone", "overlay"}) io.files[blob(data)] = data;
    REQUIRE(collect(io) >= 0);
    CHECK(io.files.count(blob("base")));
    CHECK(io.files.count(blob("overlay")));
    CHECK_FALSE(io.files.count(blob("gone")));
    io.files.erase(entry);
    REQUIRE(collect(io) >= 0);
    CHECK_FALSE(io.files.count(blob("base")));
    CHECK_FALSE(io.files.count(blob("overlay")));
}

TEST_CASE("a list that shows it was cut, or is a link to nothing, frees nothing; every whole one counts") {
    const std::string base = "/yaffs2/xy-forever/", own = base + "firmware/own/files.sha256";
    const std::string pack = base + "pack-records/p/xyf-pack-v1.sha256";
    const std::string one = digest("one"), two = digest("two"), file = one + "  content/a.svg\n";
    const std::string sound = one + "  a.wav\n", image = one + "  os.ldr\n", record = one + "  manifest.json\n";
    const auto frees = [&](const std::string& path, const std::string& list, uint32_t count = 0) {
        Io io;
        if (list.empty()) io.dangling.insert(path);
        else io.files[path] = list;
        if (count) io.counts["p"] = count;
        for (const char* data : {"one", "dead"}) io.files[blob(data)] = data;
        const bool freed = collect(io) >= 0;
        CHECK(io.files.count(blob("dead")) == !freed);
        if (!freed) CHECK(io.files.count(blob("one")));
        return freed;
    };
    for (const std::string& whole : {file + record + image, file + image, record + image, image})
        CHECK(frees(own, whole));
    CHECK_FALSE(frees(own, file));
    CHECK(frees(pack, sound + two + "  b.wav\n", 2));
    CHECK(frees(pack, sound)); // no record, or one without the count
    CHECK_FALSE(frees(pack, sound, 2));
    for (const std::string& path : {own, pack, base + "firmware/own/content.sha256"}) CHECK_FALSE(frees(path, ""));
}
