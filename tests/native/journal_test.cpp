// target/records/job_journal.hpp: durable intent: every publication IO boundary, canonical/newer formats and source
// identity.
#include "doctest.h"
#include "records/job_journal.hpp"
#include <map>
#include <string>
#include <stdexcept>
#include <cstring>
namespace J = xyf::journal;
namespace {
struct Cut {};
struct Io {
    std::map<std::string, std::string> files;
    struct F {
        std::string name;
        unsigned at;
        bool write;
    };
    std::map<int, F> handles;
    int next = 1, calls = 0, cut = 0;
    void tick() {
        if (++calls == cut) throw Cut();
    }
    bool lost() const { return false; }
    int open(const char* p, bool w) {
        tick();
        if (!w && !files.count(p)) return -2;
        if (w) files[p] = "";
        int fd = next++;
        handles[fd] = {p, 0, w};
        return fd;
    }
    int read(int fd, uint8_t* out, uint32_t n) {
        tick();
        auto& f = handles.at(fd);
        auto& s = files.at(f.name);
        n = std::min<unsigned>(n, s.size() - f.at);
        memcpy(out, s.data() + f.at, n);
        f.at += n;
        return n;
    }
    int write(int fd, const uint8_t* in, uint32_t n) {
        tick();
        auto& f = handles.at(fd);
        n = std::min<unsigned>(n, 31);
        files[f.name].append(reinterpret_cast<const char*>(in), n);
        return n;
    }
    int close(int fd) {
        tick();
        handles.erase(fd);
        return 0;
    }
    int unlink(const char* p) {
        tick();
        return files.erase(p) ? 0 : 1;
    }
    int mkdir(const char*) { return -1; }
    int publish_blob_link(const char* from, const char* to) {
        tick();
        if (!files.count(from)) return -1;
        files[to] = files[from];
        files.erase(from);
        return 0;
    }
};
int write(Io& io, const J::Record& r) {
    J::File f;
    J::begin(f);
    f.n = J::format(r, f.text);
    int out = 0;
    for (int guard = 0; !out && guard < 1000; ++guard) out = J::write_step(f, io);
    return out;
}
int read(Io& io, J::Record& r) {
    J::File f;
    J::begin(f);
    int out = 0;
    for (int guard = 0; !out && guard < 100; ++guard) out = J::read_step(f, io);
    return out == 1 ? J::parse(f.text, f.n, r) : out;
}
}  // namespace

TEST_CASE("journal: publication and source identity") {
    J::Record a = {};
    J::copy(a.target, "mods-a");
    J::copy(a.previous, "stock");
    a.write_default = 1;
    for (unsigned i = 0; i != 32; ++i) {
        a.to.info[i] = uint8_t(i);
        a.to.list[i] = uint8_t(i + 1);
        a.from.info[i] = uint8_t(i + 2);
        a.from.list[i] = uint8_t(i + 3);
    }
    char text[J::capacity];
    unsigned n = J::format(a, text);
    J::Record r;
    // The parse writes into its text: each on a copy.
    auto parsed = [&](const std::string& t) {
        std::string copy = t + '\0';
        return J::parse(&copy[0], unsigned(t.size()), r);
    };
    const std::string record(text, n);
    REQUIRE(parsed(record) == 1);
    REQUIRE((!strcmp(r.target, "mods-a") && !strcmp(r.previous, "stock") && r.write_default && r.to.list[0] == 1));
    const size_t version = record.find("\"schema_version\":1") + 17;
    std::string newer = record;
    newer[version] = '2';
    REQUIRE(parsed(newer) == -2);
    REQUIRE(parsed(record.substr(0, n - 3)) == -1);                            // torn
    std::string bad = record;
    bad[record.find("\"target_list\":\"") + 15] = 'x';                       // not hex
    REQUIRE(parsed(bad) == -1);
    // Every IO boundary of initial publication and replacement (undo); old or new durable intent only.
    Io complete;
    REQUIRE(write(complete, a) == 1);
    int steps = complete.calls;
    for (int at = 1; at <= steps + 1; ++at) {
        Io io;
        io.cut = at;
        try {
            write(io, a);
        } catch (Cut&) {}
        io.cut = 0;
        io.handles.clear();
        int found = read(io, r);
        REQUIRE((found == 2 || (found == 1 && r.undo == 0)));
    }
    J::Record undo = a;
    undo.undo = 1;
    Io updated = complete;
    updated.calls = 0;
    REQUIRE(write(updated, undo) == 1);
    steps = updated.calls;
    for (int at = 1; at <= steps + 1; ++at) {
        Io io = complete;
        io.calls = 0;
        io.cut = at;
        try {
            write(io, undo);
        } catch (Cut&) {}
        io.cut = 0;
        io.handles.clear();
        REQUIRE(read(io, r) == 1);
        REQUIRE((r.undo == 0 || r.undo == 1));
        REQUIRE(write(io, undo) == 1);
        REQUIRE((read(io, r) == 1 && r.undo == 1));
    }
    Io io;
    J::Source source;
    REQUIRE(J::source_begin(source, "mods-a"));
    int out = 0;
    while (!out) out = J::source_step(source, io);
    REQUIRE(out < 0); // missing is never official
    // The manifest's exact serialized bytes own source identity.
    const std::string native =
        "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\","
        "\"name\":\"Native\",\"bytes\":3,\"crc32\":\"00000000\","
        "\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\","
        "\"generation\":\"test\",\"needs_os\":\"0000000000000000000000000000000000000000000000000000000000000000\"}";
    const std::string path = "/yaffs2/xy-forever/firmware/mods-a/manifest.json";
    io.files[path] = native;
    J::source_begin(source, "mods-a");
    out = 0;
    while (!out) out = J::source_step(source, io);
    REQUIRE(out < 0); // assembled list required
    io.files["/yaffs2/xy-forever/firmware/mods-a/files.sha256"] = "bytes\n";
    J::source_begin(source, "mods-a");
    out = 0;
    while (!out) out = J::source_step(source, io);
    REQUIRE((out == 1 && source.mods));
    J::Identity first = source.identity;
    io.files["/yaffs2/xy-forever/firmware/mods-a/files.sha256"] = "changed\n";
    J::source_begin(source, "mods-a");
    out = 0;
    while (!out) out = J::source_step(source, io);
    REQUIRE((out == 1 && !J::equal(first, source.identity)));
    xyf_core::hash::Sha256 sha;
    xyf_core::hash::Digest digest;
    sha.reset();
    sha.update(reinterpret_cast<const uint8_t*>(native.data()), uint32_t(native.size()));
    sha.finish(digest);
    REQUIRE(!memcmp(source.identity.info, digest.bytes, 32));
    REQUIRE(io.files[path] == native);
    first = source.identity;
    io.files[path] += " \n";
    J::source_begin(source, "mods-a");
    out = 0;
    while (!out) out = J::source_step(source, io);
    REQUIRE((out == 1 && !J::equal(first, source.identity)));
    for (const char* bad : {"", "{", "{}", "{\"schema\":\"xy-forever.package\",\"schema_version\":2}"}) {
        io.files[path] = bad;
        J::source_begin(source, "mods-a");
        out = 0;
        while (!out) out = J::source_step(source, io);
        REQUIRE(out < 0);
    }
    io.files.erase(path);
    J::source_begin(source, "mods-a");
    out = 0;
    while (!out) out = J::source_step(source, io);
    REQUIRE(out < 0); // no manifest.json: never official
}
