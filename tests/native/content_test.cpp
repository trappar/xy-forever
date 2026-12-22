// target/content/content_job.hpp: the content switch: the path rule, the record's head, and the job over an in-memory
// file system with a fault, a power cut or A going silent at every request.
#include "doctest.h"
#include "content/content_job.hpp"
#include "content/prune.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <vector>
using namespace xyf::content;

namespace {

static std::string hex(const std::string& data) {
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    h.update(reinterpret_cast<const uint8_t*>(data.data()), uint32_t(data.size()));
    h.finish(d);
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (int i = 0; i != 32; ++i) {
        out += digits[d.bytes[i] >> 4];
        out += digits[d.bytes[i] & 15];
    }
    return out;
}
typedef std::map<std::string, std::string> Files;
struct Tree {
    Files files;
    std::set<std::string> dirs;
    std::map<std::string, uint32_t> objects;
    uint32_t next_object = 1;
    static constexpr uint32_t sealed = 0x80000000u;
    uint32_t object(const std::string& path) {
        if (!objects.count(path)) objects[path] = next_object++;
        return objects[path];
    }
    bool operator==(const Tree& o) const { return files == o.files && dirs == o.dirs; }
};

struct FakeIo {
    Tree t;
    std::string blob; // the sealed file being written: A then takes only reads and that file's own requests
    long puts = 0, flip_put = -1, fail_put = -1; // this put stores its first byte changed; this one stores nothing
    bool fail_close = false;                     // the sealed file closes, with an error
    std::string unreadable = "?";                // no file with this in its path opens for reading
    int stat_asset(const char* path, xyf::managed_asset::File& info) {
        if (!request()) return -1;
        if (!t.files.count(path)) return 1;
        const uint32_t id = t.object(path);
        info = {1, id, uint32_t(t.files.at(path).size()), (id & Tree::sealed) != 0, (id & Tree::sealed) != 0};
        return 0;
    }
    int stage_blob_link(const char* temporary, const uint8_t* hash) {
        if (!request()) return -1;
        const std::string source =
            std::string(xyf::blob::root) + "/" + std::string(reinterpret_cast<const char*>(hash), 64);
        if (!t.files.count(source)) return 1;
        if (!folder(parent(temporary)) || t.files.count(temporary)) return -1;
        const auto id = t.object(source);
        if (!(id & Tree::sealed)) return 2;
        t.files[temporary] = t.files.at(source);
        t.objects[temporary] = id;
        written.push_back(temporary);
        return 0;
    }
    int create_blob(const char* path) { // a new file only, one at a time
        if (!request() || !blob.empty() || t.files.count(path) || !folder(parent(path))) return -1;
        blob = path;
        t.files[blob] = "";
        t.objects[blob] = Tree::sealed | t.next_object++;
        written.push_back(blob);
        return 0;
    }
    int put_blob(const uint8_t* in, uint32_t n) {
        if (!request(true) || blob.empty() || ++puts == fail_put) return -1;
        std::string piece(reinterpret_cast<const char*>(in), n);
        if (puts == flip_put) piece[0] ^= 1;
        t.files[blob] += piece;
        return 0;
    }
    int close_blob() {
        if (!request(true) || blob.empty()) return -1;
        blob.clear();
        return fail_close ? -1 : 0;
    }
    int publish_blob_link(const char* from, const char* to) { return rename(from, to, true); }
    struct Handle {
        std::string path;
        size_t pos;
        bool write;
    };
    std::map<int, Handle> open_;
    int next = 3;
    long requests = 0, fail_at = -1, cut_at = -1, silent_at = -1;
    bool silent = false, cut = false;
    std::vector<std::string> written;                      // every path written, renamed onto, removed or made
    std::vector<std::string> reads;                        // every path opened for reading
    bool request(bool beside_blob = false) {               // false: this request fails
        ++requests;
        if (requests == silent_at) silent = true;
        if (requests == cut_at) cut = true;
        return !silent && !cut && requests != fail_at && (blob.empty() || beside_blob);
    }
    static std::string parent(const std::string& p) { return p.substr(0, p.rfind('/')); }
    bool folder(const std::string& p) const { return p == "/yaffs2" || t.dirs.count(p); }
    int open(const char* path, bool write) {
        if (!request()) return -1;
        std::string p(path);
        if (write) {
            if (!folder(parent(p)) || t.dirs.count(p)) return -1;
            written.push_back(p);
            t.files[p] = "";
            t.objects.erase(p);
        } else if (reads.push_back(p), !t.files.count(p) || p.find(unreadable) != p.npos) return -2;
        open_[next] = Handle{p, 0, write};
        return next++;
    }
    int read(int fd, uint8_t* out, uint32_t n) {
        if (!request(true) || !open_.count(fd)) return -1;
        Handle& h = open_[fd];
        const std::string& d = t.files[h.path];
        const size_t k = std::min<size_t>(n, d.size() - h.pos);
        memcpy(out, d.data() + h.pos, k);
        h.pos += k;
        return int(k);
    }
    std::vector<uint8_t> kept; // read_keep's bytes: gone at the next read (the address sanitizer sees a late use)
    int read_keep(int fd, xyf_core::hash::Sha256& sha, uint8_t*, const uint8_t*& bytes) {
        std::vector<uint8_t>(1024).swap(kept);
        const int n = read(fd, kept.data(), 1024u);
        ahead = n > 0 ? fd : -1;
        bytes = kept.data();
        return n <= 0 ? n : sha.update(bytes, uint32_t(n)) ? n : -1;
    }
    int read_hash(int fd, xyf_core::hash::Sha256& sha, uint8_t* out = 0, uint32_t room = 0) {
        uint8_t piece[1024];
        const int n = read(fd, piece, sizeof(piece));
        ahead = n > 0 ? fd : -1;
        if (n <= 0 || (out && uint32_t(n) > room)) return n;
        if (out) memcpy(out, piece, size_t(n));
        return sha.update(piece, uint32_t(n)) ? n : -1;
    }
    int write(int fd, const uint8_t* in, uint32_t n) {
        if (!request() || !open_.count(fd)) return -1;
        t.files[open_[fd].path].append(reinterpret_cast<const char*>(in), n);
        return int(n);
    }
    int ahead = -1; // the file with a read ahead still out: only its close takes that, the link lost or not
    int close(int fd) {
        if (fd == ahead) ahead = -1;
        if (!request()) return -1;
        open_.erase(fd);
        return 0;
    }
    int unlink(const char* path) {
        if (!request()) return -1;
        written.push_back(path);
        t.objects.erase(path);
        return t.files.erase(path) ? 0 : 1;
    }
    bool empty(const std::string& p) const {
        for (const auto& f : t.files)
            if (f.first.compare(0, p.size() + 1, p + "/") == 0) return false;
        for (const auto& d : t.dirs)
            if (d.compare(0, p.size() + 1, p + "/") == 0) return false;
        return true;
    }
    int rmdir(const char* path) {
        if (!request()) return -1;
        written.push_back(path);
        if (!t.dirs.count(path)) return 0;
        if (!empty(path)) return 1;
        t.dirs.erase(path);
        return 0;
    }
    int mkdir(const char* path) {
        if (!request()) return -1;
        written.push_back(path);
        if (t.files.count(path) || !folder(parent(path))) return -1;
        t.dirs.insert(path);
        return 0;
    }
    int rename(const char* from, const char* to, bool over = false) {
        if (!request()) return -1;
        written.push_back(to);
        if (!t.files.count(from) || t.dirs.count(to) || (!over && t.files.count(to))) return -1;
        t.objects[to] = t.object(from);
        t.objects.erase(from);
        t.files[to] = t.files[from];
        t.files.erase(from);
        return 0;
    }
    bool lost() const { return silent; }
    std::map<std::string, std::string> put_backs; // a catalog another tool added to, and the bytes it puts back to
    uint32_t put_back(uint8_t* data, uint32_t n) {
        const auto f = put_backs.find(std::string(reinterpret_cast<const char*>(data), n));
        if (f == put_backs.end()) return 0;
        memcpy(data, f->second.data(), f->second.size());
        return uint32_t(f->second.size());
    }
};

static const std::string C = "/yaffs2/content/", F = "/yaffs2/xy-forever/firmware/";
static std::string list_text(const Files& files) { // shasum lines, sorted (map order = bytewise)
    std::string out;
    for (const auto& f : files) out += hex(f.second) + "  " + f.first + "\n";
    return out;
}
static const Files official_files = {{"display/a.svg", "<svg a/>"},
                                     {"op1_factory.json", "{\"official\": 1}"},
                                     {"presets/p/x.preset", "preset x"},
                                     {"samples/s.wav", std::string(3000, 's')}};
// A firmware entry's manifest.json: an assembled mod set's has a generation.
static std::string manifest(const std::string& name, bool mods) {
    const std::string zeros(64, '0');
    return "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\",\"name\":\"" + name +
           "\",\"kind\":\"" + (mods ? "open-xy" : "official") + "\",\"bytes\":3,\"crc32\":\"00000000\",\"sha256\":\"" +
           zeros + "\"" + (mods ? ",\"generation\":\"0.0.6-test\",\"needs_os\":\"" + zeros + "\"" : "") + "}";
}
// content-state.json: its head line, then one line per file (["path"] or ["path","<sha256>"]), then "]}".
static std::string state_record(const std::string& head, const std::vector<std::string>& files) {
    std::string r =
        "{\"schema\":\"xy-forever.content-state\",\"schema_version\":1,\"state\":\"" + head + "\",\"files\":[\n";
    for (size_t i = 0; i != files.size(); ++i) r += files[i] + (i + 1 == files.size() ? "\n" : ",\n");
    return r + "]}\n";
}
// A record's file lines (without their commas).
static std::vector<std::string> file_lines(const std::string& record) {
    std::vector<std::string> out;
    for (size_t at = record.find('\n') + 1, e; (e = record.find('\n', at)) != std::string::npos; at = e + 1) {
        std::string line = record.substr(at, e - at);
        if (line.size() && line.back() == ',') line.pop_back();
        if (line.compare(0, 2, "[\"") == 0) out.push_back(line);
    }
    return out;
}
// An assembled mod set: content files (op1_factory.json among them), manifest.json with generation.
static void add_mods(Tree& t, const std::string& id, const Files& content) {
    const std::string e = F + id;
    t.dirs.insert(e);
    Files listed;
    for (const auto& f : content) {
        std::string p = e + "/content/" + f.first;
        for (size_t k = (e + "/content").size(); (k = p.find('/', k + 1)) != std::string::npos;)
            t.dirs.insert(p.substr(0, k));
        t.dirs.insert(e + "/content");
        t.files[p] = f.second;
        const auto blob = std::string(xyf::blob::root) + "/" + hex(f.second);
        t.dirs.insert(xyf::blob::root);
        t.files[blob] = f.second;
        t.objects[p] = t.objects[blob] = t.object(blob) | Tree::sealed;
        listed["content/" + f.first] = f.second;
    }
    listed["manifest.json"] = manifest(id, true);
    listed["os.ldr"] = "LDR";
    t.files[e + "/manifest.json"] = listed["manifest.json"];
    t.files[e + "/os.ldr"] = "LDR";
    t.files[e + "/files.sha256"] = list_text(listed);
}
static Tree seed() {
    Tree t;
    for (const char* d :
         {"/yaffs2/content", "/yaffs2/content/display", "/yaffs2/content/presets", "/yaffs2/content/presets/p",
          "/yaffs2/content/samples", "/yaffs2/content/dlc", "/yaffs2/xy-forever", "/yaffs2/xy-forever/firmware",
          "/yaffs2/xy-forever/firmware/opxy-121", "/yaffs2/xy-forever/firmware/opxy-121-stock", "/yaffs2/user"})
        t.dirs.insert(d);
    for (const auto& f : official_files) t.files[C + f.first] = f.second;
    t.files[C + "dlc/pack.bin"] = "dlc";
    t.files[C + "stray.txt"] = "unknown";
    t.files["/yaffs2/user/project.xy"] = "user";
    t.files[F + "opxy-121/os.ldr"] = "LDR";
    t.files[F + "opxy-121/manifest.json"] = manifest("OP-XY 1.2.1", false);
    t.files[F + "opxy-121-stock/os.ldr"] = "LDR";
    t.files[F + "opxy-121-stock/content.sha256"] = list_text(official_files);
    add_mods(t, "mods-a",
             {{"op1_factory.json", "{\"mods\": \"a\"}"},
              {"display/alpha.svg", "<svg alpha/>"},
              {"display/common.svg", "<svg common/>"},
              {"presets/alpha/1.preset", "a1"},
              {"presets/alpha/2.preset", std::string(2500, 'a')},
              {"aux_presets/alpha/x", "ax"}});
    add_mods(t, "mods-b",
             {{"op1_factory.json", "{\"mods\": \"b\"}"},
              {"display/beta.svg", "<svg beta/>"},
              {"display/common.svg", "<svg common/>"},
              {"presets/beta/1.preset", "b1"}});
    return t;
}
static std::vector<uint8_t> work(work_needed + 0x10000);
static const char* const candidates[3] = {"mods-a", "opxy-121", "opxy-121-stock"};
static Job job;
// Runs a switch to target (from the beginning: a new job, as after a restart). Returns the final stage.
static uint32_t run(FakeIo& io, const char* target) {
    REQUIRE(start(job, target, candidates, 3, work.data(), uint32_t(work.size())));
    for (long guard = 0; guard != 100000 && step(job, io) < phase_done && !io.cut; ++guard) {}
    return io.cut ? st_failed : job.stage;
}
static std::string record(const FakeIo& io) {
    auto f = io.t.files.find(record_path);
    return f == io.t.files.end() ? std::string("(none)") : f->second;
}
static State state_of(const FakeIo& io) {
    State s;
    s.kind = official;
    s.entry[0] = 0;
    auto f = io.t.files.find(record_path);
    if (f != io.t.files.end()) parse(reinterpret_cast<const uint8_t*>(f->second.data()), uint32_t(f->second.size()), s);
    else if (io.t.files.count(record_old)) s.kind = switching; // as read_state
    return s;
}
// What content/ and the record must be after a finished switch to target (from seed()).
static Tree expected(const Tree& base, const char* target) {
    Tree t = base;
    for (auto it = t.files.begin(); it != t.files.end();) { // drop every non-official file XY Forever could install
        const std::string& p = it->first;
        const bool content = p.compare(0, C.size(), C) == 0;
        const std::string rel = content ? p.substr(C.size()) : "";
        if (content && !official_files.count(rel) && rel.compare(0, 4, "dlc/") && rel != "stray.txt")
            it = t.files.erase(it);
        else ++it;
    }
    for (const char* d : {"/yaffs2/content/presets/alpha", "/yaffs2/content/presets/beta",
                          "/yaffs2/content/aux_presets", "/yaffs2/content/aux_presets/alpha"})
        t.dirs.erase(d);
    std::string head = "official";
    std::vector<std::string> lines;
    if (base.files.count(F + target + "/files.sha256")) {
        head = std::string("installed\",\"entry\":\"") + target;
        const std::string e = F + target + "/content/";
        for (const auto& f : base.files)
            if (f.first.compare(0, e.size(), e) == 0) {
                const std::string rel = f.first.substr(e.size());
                t.files[C + rel] = f.second;
                if (rel != "op1_factory.json") lines.push_back("[\"" + rel + "\",\"" + hex(f.second) + "\"]");
                for (size_t k = 0; (k = rel.find('/', k + 1)) != std::string::npos;)
                    t.dirs.insert(C + rel.substr(0, k));
            }
    }
    t.files[record_path] = state_record(head, lines);
    t.dirs.insert(saved_folder);
    t.files[saved_list] = list_text(official_files);
    t.files[saved_catalog] = official_files.at("op1_factory.json");
    t.dirs.insert("/yaffs2/xy-forever/tmp");
    return t;
}
static bool same_tree(const Tree& a, const Tree& b, const char* what, long n) { // equal, else the differences
    if (a == b) return true;
    fprintf(stderr, "%s (request %ld):\n", what, n);
    for (const auto& f : a.files)
        if (!b.files.count(f.first) || b.files.at(f.first) != f.second) fprintf(stderr, "  got %s\n", f.first.c_str());
    for (const auto& f : b.files)
        if (!a.files.count(f.first)) fprintf(stderr, "  missing %s\n", f.first.c_str());
    for (const auto& d : a.dirs)
        if (!b.dirs.count(d)) fprintf(stderr, "  extra folder %s\n", d.c_str());
    for (const auto& d : b.dirs)
        if (!a.dirs.count(d)) fprintf(stderr, "  missing folder %s\n", d.c_str());
    return false;
}
static bool only_allowed_writes(const FakeIo& io) {
    for (const std::string& p : io.written) {
        const bool ok =
            allowed(Use::blob, p.c_str(), false) ||
            (p.compare(0, C.size(), C) == 0 ? p.compare(0, C.size() + 4, C + "dlc/") != 0 :
                                              p.compare(0, 35, "/yaffs2/xy-forever/content-official") == 0 ||
                                                  p.compare(0, 33, "/yaffs2/xy-forever/content-state.") == 0);
        if (!ok) {
            fprintf(stderr, "write outside the rule: %s\n", p.c_str());
            return false;
        }
        const std::string rel = p.compare(0, C.size(), C) == 0 ? p.substr(C.size()) : "";
        std::string base =
            rel.size() > 5 && rel.compare(rel.size() - 5, 5, ".part") == 0 ? rel.substr(0, rel.size() - 5) : rel;
        if (!rel.empty() && base != "op1_factory.json" && official_files.count(base)) {
            fprintf(stderr, "official: %s\n", p.c_str());
            return false;
        }
        if (rel == "stray.txt") return false;
    }
    return true;
}

static void path_rule() {
    REQUIRE((allowed(Use::record, record_path, false) &&
             !allowed(Use::record, "/yaffs2/xy-forever/content-state.json.part", false)));
    REQUIRE((!allowed(Use::record, "/yaffs2/xy-forever/state-a.json", false) &&
             !allowed(Use::record, "/yaffs2/xy-forever/content-state.json.x", false)));
    REQUIRE((allowed(Use::record, record_old, false) &&
             !allowed(Use::record, "/yaffs2/xy-forever/content-state.json.old.part", false)));
    REQUIRE((allowed(Use::saved, saved_folder, false) && allowed(Use::saved, saved_list, false) &&
             !allowed(Use::saved, "/yaffs2/xy-forever/content-official/op1_factory.json.part", false)));
    REQUIRE((!allowed(Use::saved, "/yaffs2/xy-forever/content-official/other", false) &&
             !allowed(Use::saved, record_path, false)));
    REQUIRE((allowed(Use::catalog, "/yaffs2/content/op1_factory.json", false) &&
             !allowed(Use::catalog, "/yaffs2/content/op1_factory.json.part", false)));
    REQUIRE((!allowed(Use::catalog, "/yaffs2/content/op1.json", false) &&
             !allowed(Use::install, "/yaffs2/content/op1_factory.json", false)));
    REQUIRE((!allowed(Use::remove_file, "/yaffs2/content/op1_factory.json", false) &&
             !allowed(Use::remove_file, "/yaffs2/content/op1_factory.json.part", false)));
    REQUIRE((allowed(Use::install, "/yaffs2/content/display/x.svg", false) &&
             allowed(Use::install, "/yaffs2/content/presets/x/1.preset.part", false)));
    REQUIRE((!allowed(Use::install, "/yaffs2/content/display/x.svg", true) &&
             !allowed(Use::remove_file, "/yaffs2/content/display/a.svg", true)));
    REQUIRE((allowed(Use::make_folder, "/yaffs2/content/presets", true) &&
             !allowed(Use::remove_folder, "/yaffs2/content/presets", true)));
    for (const char* p :
         {"/yaffs2/content/dlc/x", "/yaffs2/content/dlc", "/yaffs2/content/DLC/x", "/yaffs2/content/Dlc"})
        for (Use u : {Use::install, Use::make_folder, Use::remove_file, Use::remove_folder})
            REQUIRE(!allowed(u, p, false));
    REQUIRE((allowed(Use::install, "/yaffs2/content/dlcx/a", false) &&
             allowed(Use::install, "/yaffs2/content/x/dlc/a", false)));
    for (const char* p :
         {"/yaffs2/user/a", "/yaffs2/bootloader.dev", "/yaffs2/content/bootloader.dev", "/yaffs2/content/x/BootLoader",
          "/yaffs2/content/../user/a", "/yaffs2/content/./a", "/yaffs2/content//a", "/yaffs2/content/",
          "/yaffs2/content", "/yaffs2/content/a:b", "/yaffs2/content/a\\b", "/yaffs2/content/a\tb", "/content/a",
          "yaffs2/content/a", "/yaffs2/xy-forever/state-a.json", "/yaffs2/os.ldr", "/yaffs2/content/a/"})
        for (Use u : {Use::record, Use::saved, Use::catalog, Use::install, Use::make_folder, Use::remove_file,
                      Use::remove_folder})
            REQUIRE(!allowed(u, p, false));
    REQUIRE(!allowed(Use::install, 0, false));
    std::string longest = "/yaffs2/content/" + std::string(239 - 16, 'a');
    REQUIRE((allowed(Use::install, longest.c_str(), false) && !allowed(Use::install, (longest + "a").c_str(), false)));
}
static void head() {
    State s;
    const std::string texts[] = {state_record("official", {}),
                                 state_record("installed\",\"entry\":\"mods-a", {"[\"x\"]"}),
                                 state_record("switching\",\"target\":\"mods-a", {}),
                                 state_record("installed\",\"entry\":\"mods-a", {}).substr(0, 90),
                                 state_record("installed\",\"entry\":\"", {}),
                                 state_record("official", {}).substr(0, 70),
                                 "",
                                 state_record("installed\",\"entry\":\"a b", {}),
                                 "state=official\n"};
    const uint32_t kinds[] = {official,  installed, switching, switching, switching,
                              switching, switching, switching, switching};
    for (int i = 0; i != 9; ++i) {
        parse(reinterpret_cast<const uint8_t*>(texts[i].data()), uint32_t(texts[i].size()), s);
        REQUIRE((s.kind == kinds[i] && (s.kind != installed || !strcmp(s.entry, "mods-a"))));
    }
    s.kind = installed;
    strcpy(s.entry, "mods-a");
    REQUIRE((matches(s, "mods-a", true) && !matches(s, "mods-b", true) && !matches(s, "opxy-121", false)));
    s.kind = official;
    REQUIRE((!matches(s, "mods-a", true) && matches(s, "opxy-121", false)));
    s.kind = switching;
    REQUIRE((!matches(s, "mods-a", true) && !matches(s, "opxy-121", false)));
}
// official -> mods-a -> mods-b -> official, each compared whole.
static void round_trip() {
    FakeIo io;
    io.t = seed();
    const Tree base = io.t;
    REQUIRE((run(io, "mods-a") == st_done && io.t == expected(base, "mods-a") && only_allowed_writes(io)));
    REQUIRE((job.done == job.total && job.total == 6 && !strcmp(job.detail, "mods-a")));
    REQUIRE((run(io, "mods-b") == st_done && io.t == expected(base, "mods-b") && only_allowed_writes(io)));
    REQUIRE(job.total == 4 + 4); // 3 files + catalog, 4 of mods-a's removed (common.svg stays)
    REQUIRE((run(io, "mods-b") == st_done && io.t == expected(base, "mods-b"))); // again: nothing changes
    REQUIRE((run(io, "opxy-121") == st_done && io.t == expected(base, "official") && only_allowed_writes(io)));
    Tree back = expected(base, "official");
    REQUIRE((io.t == back && io.open_.empty()));
}
// A fault, a power cut and A going silent at every request of mods-a -> mods-b: the record is never absent,
// it says the old entry, switching or the new one; until it says mods-b nothing of mods-b is promised;
// nothing boots while switching; one more switch to mods-b repairs. Also official -> mods-a.
static void faults(const char* from, const char* to) {
    FakeIo io;
    io.t = seed();
    const Tree base = io.t;
    if (strcmp(from, "official")) REQUIRE(run(io, from) == st_done);
    const Tree before = io.t;
    FakeIo count = io;
    count.requests = 0;
    REQUIRE(run(count, to) == st_done);
    const long total = count.requests;
    REQUIRE(total > 20);
    for (int kind = 0; kind != 3; ++kind)
        for (long n = 1; n <= total; ++n) {
            io.t = before;
            io.written.clear();
            io.open_.clear();
            io.requests = 0;
            io.silent = io.cut = false;
            io.fail_at = kind == 0 ? n : -1;
            io.cut_at = kind == 1 ? n : -1;
            io.silent_at = kind == 2 ? n : -1;
            const uint32_t end = run(io, to);
            const State s = state_of(io);
            REQUIRE(only_allowed_writes(io));
            const Tree want_end = expected(base, to);
            if (end == st_done)
                REQUIRE(same_tree(io.t, want_end, kind == 0 ? "fault" : kind == 1 ? "cut" : "silent", n));
            else {
                if (kind == 2) REQUIRE(job.error == e_link);
                if (kind == 0) REQUIRE((job.error != e_link && job.error != e_none));
                const std::string old_record =
                    before.files.count(record_path) ? before.files.at(record_path) : "(none)";
                REQUIRE(
                    (record(io) == old_record || s.kind == switching || record(io) == want_end.files.at(record_path)));
                if (record(io) == old_record && !io.t.files.count(record_old)) // before the mark: content/ as it was
                    for (const auto& f : before.files)
                        if (!f.first.compare(0, C.size(), C))
                            REQUIRE((io.t.files.count(f.first) && io.t.files.at(f.first) == f.second));
            }
            io.fail_at = io.cut_at = io.silent_at = -1;
            io.silent = io.cut = false;
            io.open_.clear();
            REQUIRE(run(io, to) == st_done);
            Tree want = expected(base, to);
            for (auto& f : io.t.files) // a cut's upload may stay (the next start removes it)
                if (f.first.find("/tmp/put-") != f.first.npos) want.files[f.first] = f.second;
            REQUIRE(same_tree(io.t, want,
                              kind == 0 ? "repair after a fault" :
                              kind == 1 ? "repair after a cut" :
                                          "repair after silence",
                              n));
        }
}
// Refusals before any change: no stock content set; an entry replacing an official file; dlc; no catalog.
static void refusals() {
    FakeIo io;
    io.t = seed();
    io.t.files.erase(F + "opxy-121-stock/content.sha256");
    Tree before = io.t;
    REQUIRE((run(io, "mods-a") == st_failed && job.code == r_not_official && io.t == before));
    for (const char* bad : {"samples/s.wav", "dlc/x.bin", "../user/x"}) {
        io.t = seed();
        add_mods(io.t, "mods-a", {{"op1_factory.json", "{}"}, {bad, "evil"}});
        before = io.t;
        REQUIRE((run(io, "mods-a") == st_failed && io.t == before));
        REQUIRE(job.error == (strcmp(bad, "samples/s.wav") ? uint32_t(e_path) : uint32_t(e_content)));
        if (!strcmp(bad, "samples/s.wav"))
            REQUIRE((job.code == r_official_file && !strcmp(job.detail, "samples/s.wav")));
    }
    io.t = seed();
    add_mods(io.t, "mods-a", {{"display/x.svg", "x"}});
    before = io.t;
    REQUIRE((run(io, "mods-a") == st_failed && job.code == r_no_catalog && io.t == before));
    // A record naming an official file, a dlc file, an unknown path: never removed.
    io.t = seed();
    REQUIRE(run(io, "mods-a") == st_done);
    io.t.files[record_path] +=
        "file=samples/s.wav\nfile=dlc/pack.bin\nfile=op1_factory.json\nfile=../user/project.xy\n";
    REQUIRE((run(io, "opxy-121") == st_done && io.t == expected(seed(), "official") && only_allowed_writes(io)));
    // Not the official state and no saved list: refused.
    io.t = seed();
    REQUIRE(run(io, "mods-a") == st_done);
    io.t.files.erase(saved_list);
    before = io.t;
    REQUIRE((run(io, "opxy-121") == st_failed && job.code == r_no_saved && io.t == before));
    // A corrupted entry file: the SHA-256 differs before anything of it is written.
    io.t = seed();
    io.t.files[F + "mods-a/content/display/alpha.svg"] = "<svg tampered/>";
    REQUIRE((run(io, "mods-a") == st_failed && job.error == e_sha256 && state_of(io).kind == switching));
    io.t.files[F + "mods-a/content/display/alpha.svg"] = "<svg alpha/>";
    REQUIRE((run(io, "mods-a") == st_done && io.t == expected(seed(), "mods-a")));
}

// By difference. Writes counted: unchanged files are neither written nor (trusted record) read; one mod
// removed removes only its files; one added writes only its files; a file changed behind our back is repaired
// by switching to the installed entry again (or from an untrusted record).
static size_t count_of(const std::vector<std::string>& v, const std::string& p) {
    size_t n = 0;
    for (const auto& x : v) n += x == p;
    return n;
}
static bool content_writes(const FakeIo& io, std::set<std::string> want) { // the content/ paths written
    std::set<std::string> got;
    for (const auto& p : io.written)
        if (!p.compare(0, C.size(), C) && !io.t.dirs.count(p) && (p.size() < 5 || p.compare(p.size() - 5, 5, ".part")))
            got.insert(p.substr(C.size()));
    want.insert("op1_factory.json");
    if (got != want)
        for (const auto& p : got) fprintf(stderr, "written: %s\n", p.c_str());
    return got == want;
}
static void by_difference() {
    FakeIo io;
    io.t = seed();
    const Files a = {{"op1_factory.json", "{\"mods\": \"a\"}"},
                     {"display/alpha.svg", "<svg alpha/>"},
                     {"display/common.svg", "<svg common/>"},
                     {"presets/alpha/1.preset", "a1"},
                     {"presets/alpha/2.preset", std::string(2500, 'a')},
                     {"aux_presets/alpha/x", "ax"}};
    Files removed = a, added = a;
    removed.erase("aux_presets/alpha/x");
    removed["op1_factory.json"] = "{\"mods\": \"a-\"}";
    added["presets/gamma/1.preset"] = "g1";
    added["op1_factory.json"] = "{\"mods\": \"a+\"}";
    add_mods(io.t, "mods-c", removed);
    add_mods(io.t, "mods-d", added);
    REQUIRE((run(io, "mods-a") == st_done && job.written == 6 && job.read == 0 && job.compared == 5));
    io.written.clear();
    io.reads.clear();
    REQUIRE((run(io, "mods-c") == st_done &&
             content_writes(io, {"aux_presets/alpha/x", "aux_presets/alpha", "aux_presets"})));
    REQUIRE((job.removed == 1 && job.written == 1 && job.read == 0 && job.compared == 4 && job.done == job.total));
    for (const auto& opened : io.reads) {
        const bool asset =
            opened.find("/content/") != std::string::npos && opened.find("op1_factory.json") == std::string::npos;
        REQUIRE(!asset);
        // no staged alias was read back (the record's own upload is)
        REQUIRE((opened.find("/tmp/put-") == std::string::npos || opened.find("-b10bcace") != std::string::npos));
    }
    REQUIRE((!count_of(io.reads, C + "display/alpha.svg") && !io.t.files.count(C + "aux_presets/alpha/x")));
    REQUIRE(io.t.files.at(C + "op1_factory.json") == removed.at("op1_factory.json"));
    io.t.files[record_old] = "0.5.0's"; // left by a cut there: gone after the next switch
    io.written.clear();
    io.reads.clear();
    REQUIRE((run(io, "mods-d") == st_done && content_writes(io, {"aux_presets/alpha/x", "presets/gamma/1.preset"})));
    REQUIRE(
        (job.written == 3 && job.removed == 0 && job.read == 0 && io.t.files.at(C + "presets/gamma/1.preset") == "g1"));
    REQUIRE(!io.t.files.count(record_old));
    // A host replacement changes the file object, so the switch repairs the alias.
    io.t.files[C + "display/alpha.svg"] = "<svg changed/>";
    io.t.objects.erase(C + "display/alpha.svg");
    io.t.files.erase(C + "presets/alpha/1.preset");
    io.t.objects.erase(C + "presets/alpha/1.preset");
    io.written.clear();
    io.reads.clear();
    REQUIRE((run(io, "mods-d") == st_done && content_writes(io, {"display/alpha.svg", "presets/alpha/1.preset"})));
    REQUIRE((job.read == 0 && job.written == 3 && io.t.files.at(C + "display/alpha.svg") == "<svg alpha/>"));
    REQUIRE(io.t.files.at(C + "presets/alpha/1.preset") == "a1");
    // A cut leaves the switching record. Replaying it checks identities and repairs replacements.
    io.t.files[C + "display/common.svg"] = "<svg changed/>";
    io.t.objects.erase(C + "display/common.svg");
    io.t.files[record_path] = state_record("switching\",\"target\":\"mods-a", file_lines(io.t.files[record_path]));
    io.written.clear();
    io.reads.clear();
    REQUIRE((run(io, "mods-a") == st_done &&
             content_writes(io, {"display/common.svg", "presets/gamma/1.preset", "presets/gamma"})));
    REQUIRE((job.read == 0 && job.removed == 1 && job.written == 2));
    Tree want = expected(io.t, "mods-a");
    REQUIRE(record(io) == want.files.at(record_path));
    // File order in the record does not affect the identity checks.
    std::vector<std::string> lines = file_lines(record(io));
    std::swap(lines[0], lines[1]);
    io.t.files[record_path] = state_record("installed\",\"entry\":\"mods-a", lines);
    io.reads.clear();
    REQUIRE((run(io, "mods-c") == st_done && job.read == 0 && job.written == 1));
}

static void native_records() {
    FakeIo io;
    io.t = seed();
    const std::string path = F + "mods-a/manifest.json";
    const std::string native =
        "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\","
        "\"name\":\"Native\",\"bytes\":3,\"crc32\":\"00000000\","
        "\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\","
        "\"generation\":\"test\",\"needs_os\":\"0000000000000000000000000000000000000000000000000000000000000000\"}";
    io.t.files[path] = native;
    Files listed;
    const std::string prefix = F + "mods-a/";
    for (const auto& f : io.t.files)
        if (!f.first.compare(0, prefix.size(), prefix) && f.first != prefix + "files.sha256")
            listed[f.first.substr(prefix.size())] = f.second;
    io.t.files[prefix + "files.sha256"] = list_text(listed);
    const Tree want = expected(io.t, "mods-a");
    REQUIRE((run(io, "mods-a") == st_done && io.t == want && io.t.files.at(path) == native));
    for (const char* bad : {"", "{", "{}", "{\"schema\":\"xy-forever.package\",\"schema_version\":2}"}) {
        FakeIo refused;
        refused.t = seed();
        refused.t.files[path] = bad;
        const Tree before = refused.t;
        REQUIRE((run(refused, "mods-a") == st_failed && job.error == e_info));
        REQUIRE((refused.written.empty() && refused.t == before)); // refusal before any publication
    }
}

// the previous OS's entry keeps its files in content/ only (the first start copies none: no room needed). Its
// record is installed; a switch away moves each file into firmware/previous/content/ before any change, and a switch
// back links it from the blob store. A fault, a cut or silence at any request loses none of them; a file that cannot be
// moved refuses the switch with content/ as it was.
static const Files previous_files = {{"display/fm.svg", "<svg fm/>"}, {"presets/fm/init.json", "{}"}};
static Tree previous_seed() {
    Tree t = seed();
    Files own = previous_files;
    own["op1_factory.json"] = "{\"open-xy\": 1}";
    add_mods(t, "previous", own);
    std::vector<std::string> lines;
    for (const auto& f : previous_files) {
        t.files.erase(F + "previous/content/" + f.first); // not copied: only in content/
        t.objects.erase(F + "previous/content/" + f.first);
        t.files[C + f.first] = f.second;
        lines.push_back("[\"" + f.first + "\",\"" + hex(f.second) + "\"]");
    }
    t.dirs.insert(C + "presets/fm");
    t.files[C + "op1_factory.json"] = own["op1_factory.json"];
    t.files[record_path] = state_record("installed\",\"entry\":\"previous", lines);
    t.dirs.insert(saved_folder);
    t.files[saved_list] = list_text(official_files);
    t.files[saved_catalog] = official_files.at("op1_factory.json");
    return t;
}
static bool each_kept_once(const FakeIo& io) { // in content/ or in the entry, never lost
    for (const auto& f : previous_files) {
        const std::string live = C + f.first, kept = F + "previous/content/" + f.first;
        if (!(io.t.files.count(live) && io.t.files.at(live) == f.second) &&
            !(io.t.files.count(kept) && io.t.files.at(kept) == f.second))
            return false;
    }
    return true;
}
static void previous_kept() {
    FakeIo io;
    io.t = previous_seed();
    REQUIRE(run(io, "opxy-121") == st_done);
    for (const auto& f : previous_files)
        REQUIRE((!io.t.files.count(C + f.first) && io.t.files.at(F + "previous/content/" + f.first) == f.second));
    REQUIRE(io.t.files.at(C + "op1_factory.json") == official_files.at("op1_factory.json"));
    REQUIRE(run(io, "previous") == st_done);
    for (const auto& f : previous_files) REQUIRE(io.t.files.at(C + f.first) == f.second);
    REQUIRE(run(io, "opxy-121") == st_done); // linked in both places now: nothing to move
    REQUIRE(each_kept_once(io));
    // A file that cannot be moved (its place in the entry is a folder): refused, content/ and the record as they were.
    io.t = previous_seed();
    io.t.dirs.insert(F + "previous/content/presets/fm/init.json");
    io.written.clear();
    const Tree before = io.t;
    REQUIRE((run(io, "opxy-121") == st_failed && job.error == e_rename));
    REQUIRE((io.t.files.at(record_path) == before.files.at(record_path) && each_kept_once(io)));
    for (const auto& f : before.files)
        if (!f.first.compare(0, C.size(), C) && f.first != C + "display/fm.svg")
            REQUIRE(io.t.files.at(f.first) == f.second);
    // Every request: a fault, a cut or silence, then the switch again.
    FakeIo count;
    count.t = previous_seed();
    REQUIRE(run(count, "opxy-121") == st_done);
    for (int kind = 0; kind != 3; ++kind)
        for (long n = 1; n <= count.requests; ++n) {
            io = FakeIo();
            io.t = previous_seed();
            io.fail_at = kind == 0 ? n : -1;
            io.cut_at = kind == 1 ? n : -1;
            io.silent_at = kind == 2 ? n : -1;
            run(io, "opxy-121");
            REQUIRE(each_kept_once(io));
            io.fail_at = io.cut_at = io.silent_at = -1;
            io.silent = io.cut = false;
            io.open_.clear();
            REQUIRE(run(io, "opxy-121") == st_done);
            REQUIRE(each_kept_once(io));
            for (const auto& f : previous_files) REQUIRE(!io.t.files.count(C + f.first));
        }
}

// the catalog's line in a list, fed in pieces as A reads it (every split of the text), and what is no match.
static std::string line_of(const std::string& text, const char* path, size_t piece) {
    LineFinder f;
    find_begin(f, path);
    for (size_t at = 0; at < text.size(); at += piece)
        find_feed(f, reinterpret_cast<const uint8_t*>(text.data()) + at, uint32_t(std::min(piece, text.size() - at)));
    return f.found ? std::string(reinterpret_cast<const char*>(f.hex), 64) : std::string();
}
static void list_lines() {
    const Tree t = seed();
    const std::string official = t.files.at(F + "opxy-121-stock/content.sha256");
    const std::string entry = t.files.at(F + "mods-a/files.sha256");
    for (size_t piece : {size_t(1), size_t(7), size_t(64), official.size()}) {
        REQUIRE(line_of(official, catalog, piece) == hex(official_files.at("op1_factory.json")));
        REQUIRE(line_of(entry, list_catalog, piece) == hex("{\"mods\": \"a\"}"));
    }
    REQUIRE(line_of(entry, catalog, 1).empty()); // files.sha256 names it under content/ only
    const std::string h = hex("x");
    REQUIRE(line_of(h + "  op1_factory.json.bak\n" + h + " *op1_factory.json\n", catalog, 3) == h);
    REQUIRE(line_of(h + "  op1_factory.json", catalog, 5).empty());                  // not LF-ended
    REQUIRE(line_of(h.substr(1) + "   op1_factory.json\n", catalog, 5).empty());     // 63 hex digits
    REQUIRE(line_of(h + "  content/op1_factory.jso\n", list_catalog, 2).empty());    // a shorter path
    REQUIRE(line_of("G" + h.substr(1) + "  op1_factory.json\n", catalog, 9).empty()); // not hex
}
// in the official state, a catalog another tool wrote is never saved as official. Without XY Forever's saved
// copy it is put back or the switch is refused before any change; with it, the saved copy is the official one:
// a switch to the stock entry (the power-on repair) puts it back, and a switch away saves nothing new.
static void outside_catalog() {
    const std::string foreign = "{\"official\": 1, \"opxy\": 2}", official = official_files.at("op1_factory.json");
    FakeIo io;
    io.t = seed();
    io.t.files[C + "op1_factory.json"] = foreign;
    Tree before = io.t;
    REQUIRE((run(io, "mods-a") == st_failed && job.error == e_content && job.code == r_catalog && io.t == before));
    REQUIRE((run(io, "opxy-121") == st_failed && job.code == r_catalog && io.t == before));
    io.put_backs[foreign] = official; // Open-XY's additions dropped: the official bytes
    REQUIRE((run(io, "mods-a") == st_done && io.t.files.at(saved_catalog) == official));
    REQUIRE(io.t.files.at(saved_list) == list_text(official_files));
    REQUIRE((run(io, "opxy-121") == st_done && io.t == expected(seed(), "official")));
    // The saved copy: the stock entry gets its catalog back, nothing else changes; a switch away saves nothing new.
    io.put_backs.clear();
    for (const char* target : {"opxy-121", "mods-a"}) {
        io.t = expected(seed(), "official");
        io.t.files[C + "op1_factory.json"] = foreign;
        io.written.clear();
        REQUIRE(run(io, target) == st_done);
        REQUIRE(io.t == expected(seed(), strcmp(target, "mods-a") ? "official" : "mods-a"));
        REQUIRE(!count_of(io.written, saved_catalog));
    }
    // A saved copy another tool changed too: no list names it: as without one.
    io.t = expected(seed(), "official");
    io.t.files[C + "op1_factory.json"] = io.t.files[saved_catalog] = foreign;
    before = io.t;
    REQUIRE((run(io, "opxy-121") == st_failed && job.code == r_catalog && io.t == before));
    // Installed: the switch to the same entry writes its own catalog again.
    io.t = seed();
    REQUIRE(run(io, "mods-a") == st_done);
    io.t.files[C + "op1_factory.json"] = foreign;
    REQUIRE((run(io, "mods-a") == st_done && io.t == expected(seed(), "mods-a")));
}

} // namespace

TEST_CASE("content: the catalog's line in a list, in pieces") { list_lines(); }
TEST_CASE("content: another tool's catalog is never saved as official") { outside_catalog(); }
TEST_CASE("content: the path rule") { path_rule(); }
TEST_CASE("content: the record's head") { head(); }
TEST_CASE("content: official -> mods-a -> mods-b -> official") { round_trip(); }
TEST_CASE("content: a fault, a cut or silence at every request") {
    SUBCASE("official -> mods-a") { faults("official", "mods-a"); }
    SUBCASE("mods-a -> mods-b") { faults("mods-a", "mods-b"); }
    SUBCASE("mods-b -> opxy-121") { faults("mods-b", "opxy-121"); }
}
TEST_CASE("content: refusals before any change") { refusals(); }
TEST_CASE("content: by difference") { by_difference(); }
TEST_CASE("content: native package records") { native_records(); }

TEST_CASE("content: a standalone development base survives a trial and rolls back") {
    FakeIo io;
    io.t = seed();
    const char* id = "xyf-keep-a";
    // Only metadata and assets. A standalone image has content and no generation.
    const std::string base = F + id + "/";
    const std::string meta =
        R"({"schema":"xy-forever.package","schema_version":1,"type":"firmware","name":"Development A",)"
        R"("source":"xyf-persist","kind":"open-xy","version":"0123456789ab","content":"development",)"
        R"("bytes":3,"crc32":"00000000","sha256":")" +
        std::string(64, '0') + R"("})";
    io.t.dirs.insert(F + id);
    io.t.dirs.insert(base + "content");
    io.t.dirs.insert(base + "content/display");
    const std::string asset = "development icon";
    const std::string blob = std::string(xyf::blob::root) + "/" + hex(asset);
    io.t.files[blob] = asset;
    Files listed = {{"manifest.json", meta}, {"content/op1_factory.json", "{}"}, {"content/display/mine.svg", asset}};
    for (const auto& entry : listed) io.t.files[base + entry.first] = entry.second;
    io.t.objects[base + "content/display/mine.svg"] = io.t.objects[blob] = io.t.object(blob) | Tree::sealed;
    io.t.files[base + "files.sha256"] = list_text(listed);
    const Tree before = io.t;
    for (const char* target : {id, "mods-b", id, "opxy-121"}) {
        REQUIRE(run(io, target) == st_done);
        REQUIRE(io.t == expected(before, target));
        REQUIRE(only_allowed_writes(io));
    }
}
TEST_CASE("content: the previous entry's files, kept in content/ only") { previous_kept(); }

namespace {
void add_factory(Tree& t, const std::string& id, const Files& files) {
    const std::string base = F + id + "/";
    t.dirs.insert(F + id);
    auto m = manifest("OP-XY", false);
    m.insert(m.size() - 1, ",\"content\":\"factory\"");
    t.files[base + "manifest.json"] = m;
    t.files[base + "content.sha256"] = list_text(files);
    for (const auto& f : files) {
        const auto blob = std::string(xyf::blob::root) + "/" + hex(f.second);
        t.files[blob] = f.second;
        t.objects[blob] = t.object(blob) | Tree::sealed;
    }
}

static Tree migrate_seed() {
    Tree t = seed();
    t.dirs.insert("/yaffs2/xy-forever/tmp");
    t.dirs.insert(saved_folder);
    t.files[original_list] = t.files[saved_list] = list_text(official_files);
    t.files[saved_catalog] = official_files.at(catalog);
    return t;
}

void migrate(FakeIo& io) {
    REQUIRE(start(job, "opxy-121", candidates, 3, work.data(), uint32_t(work.size())));
    job.stage = st_adopt_factory;
    for (long guard = 0; guard != 100000 && !io.cut && step(job, io) < phase_done; ++guard) {}
    if (!io.cut) {
        INFO(job.detail);
        REQUIRE(job.stage == st_done);
    }
}
}

TEST_CASE("factory content: preserve edits since setup and resume adoption at each cut") {
    Tree before = migrate_seed();
    Files edited = official_files;
    before.files[C + "display/a.svg"] = edited["display/a.svg"] = "owner edit";
    edited.erase("samples/s.wav");
    before.files.erase(C + "samples/s.wav");
    FakeIo count;
    count.t = before;
    migrate(count);
    for (long n = 1; n <= count.requests; ++n) {
        FakeIo interrupted;
        interrupted.t = before;
        interrupted.cut_at = n;
        migrate(interrupted);
        FakeIo resumed;
        resumed.t = interrupted.t;
        migrate(resumed);
        CHECK(resumed.t.files.at(original_list) == list_text(edited));
        CHECK(resumed.t.files.at(managed_list) == list_text(edited));
        add_factory(resumed.t, "opxy-126", official_files);
        REQUIRE(run(resumed, "opxy-126") == st_done);
        REQUIRE(run(resumed, "opxy-121") == st_done);
        CHECK(resumed.t.files.at(C + "display/a.svg") == "owner edit");
        CHECK_FALSE(resumed.t.files.count(C + "samples/s.wav"));
    }
}

TEST_CASE("factory content: a lost link during adoption leaves no read out") {
    FakeIo count;
    count.t = migrate_seed();
    migrate(count);
    for (long n = 1; n <= count.requests; ++n) {
        FakeIo io;
        io.t = migrate_seed();
        io.silent_at = n;
        REQUIRE(start(job, "opxy-121", candidates, 3, work.data(), uint32_t(work.size())));
        job.stage = st_adopt_factory;
        while (step(job, io) < phase_done) {}
        CHECK(job.stage == st_failed);
        CHECK(io.ahead == -1);
    }
}

TEST_CASE("factory content: no live changes between identical sets, even the catalog") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    add_factory(io.t, "opxy-126", official_files);
    auto blob = std::string(xyf::blob::root) + "/" + hex(official_files.at(catalog));
    CHECK(io.t.object(C + catalog) == io.t.object(blob));
    CHECK(io.t.object(saved_catalog) == io.t.object(blob));
    io.written.clear();
    for (const char* id : {"opxy-126", "opxy-121"}) {
        REQUIRE(run(io, id) == st_done);
        CHECK(job.written == 0);
        CHECK(job.removed == 0);
        for (const auto& p : io.written) CHECK(p.compare(0, C.size(), C) != 0);
    }
}

TEST_CASE("factory content: one changed asset, one addition and one removal survive each cut") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    Files changed = official_files;
    changed.erase("samples/s.wav");
    changed["display/a.svg"] = "new icon";
    changed["display/b.svg"] = "extra";
    changed[catalog] = "updated catalog";
    add_factory(io.t, "older", changed);
    const Tree before = io.t;
    io.requests = 0;
    REQUIRE(run(io, "older") == st_done);
    CHECK(job.removed == 1);
    CHECK(job.written == 3);
    CHECK(io.t.object(C + catalog) == io.t.object(std::string(xyf::blob::root) + "/" + hex(changed.at(catalog))));
    FakeIo damaged;
    damaged.t = before;
    damaged.unreadable = "/xy-forever/tmp/put-00000008-"; // the new icon's staged link
    REQUIRE(run(damaged, "older") == st_failed);
    CHECK((job.error == e_content && job.code == r_stored));
    for (long n = 1; n <= io.requests; ++n) {
        FakeIo interrupted;
        interrupted.t = before;
        interrupted.cut_at = n;
        run(interrupted, "older");
        FakeIo resumed;
        resumed.t = interrupted.t;
        REQUIRE(run(resumed, "older") == st_done);
        for (const auto& f : changed) CHECK(resumed.t.files.at(C + f.first) == f.second);
        CHECK_FALSE(resumed.t.files.count(C + "samples/s.wav"));
        REQUIRE(run(resumed, "mods-a") == st_done);
        REQUIRE(run(resumed, "opxy-121") == st_done);
        for (const auto& f : official_files) CHECK(resumed.t.files.at(C + f.first) == f.second);
        CHECK_FALSE(resumed.t.files.count(C + "display/b.svg"));
        CHECK(resumed.t.files.at(C + "dlc/pack.bin") == "dlc");
        CHECK(resumed.t.files.at(C + "stray.txt") == "unknown");
    }
}

TEST_CASE("factory content: deleting the active package keeps edited files, then the same id can be applied again") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    add_factory(io.t, "opxy-126", official_files);
    REQUIRE(run(io, "opxy-126") == st_done);
    io.t.files.erase(F + "opxy-126/manifest.json");
    io.t.files[C + "display/a.svg"] = "owner edit";
    io.t.objects.erase(C + "display/a.svg");
    xyf::blob::Collect g = {};
    prune_begin(job, work.data());
    int result = 0;
    for (unsigned i = 0; i < 1000 && !result; ++i) result = prune_step(job, g, io);
    REQUIRE(result == 1);
    CHECK(io.t.files.at(C + "display/a.svg") == "owner edit");
    CHECK(io.t.files.at(C + "stray.txt") == "unknown");
    CHECK_FALSE(io.t.files.count(C + "samples/s.wav"));
    CHECK_FALSE(io.t.files.count(C + catalog));
    CHECK(state_of(io).kind == xyf::content::removed);
    add_factory(io.t, "opxy-126", official_files);
    REQUIRE(run(io, "opxy-126") == st_done);
    CHECK(io.t.files.at(C + "samples/s.wav") == official_files.at("samples/s.wav"));
}

TEST_CASE("factory content: a removed path replaced by its owner stays untouched") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    Files older = official_files;
    older.erase("samples/s.wav");
    add_factory(io.t, "older", older);
    io.t.files[C + "samples/s.wav"] = "user";
    io.t.objects.erase(C + "samples/s.wav");
    REQUIRE(run(io, "older") == st_done);
    CHECK(io.t.files.at(C + "samples/s.wav") == "user");
}

TEST_CASE("factory content: a file replaced by its owner stays through switches, mods and each cut") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    Files newer = official_files;
    newer["samples/s.wav"] = "new sample";
    add_factory(io.t, "newer", newer);
    io.t.files[C + "samples/s.wav"] = "owner edit";
    io.t.objects.erase(C + "samples/s.wav");
    const Tree before = io.t;
    io.requests = 0;
    for (const char* id : {"newer", "mods-a", "opxy-121"}) {
        REQUIRE(run(io, id) == st_done);
        CHECK(io.t.files.at(C + "samples/s.wav") == "owner edit");
    }
    for (const auto& f : official_files)
        if (f.first != "samples/s.wav") CHECK(io.t.files.at(C + f.first) == f.second);
    io.t = before;
    io.requests = 0;
    REQUIRE(run(io, "newer") == st_done);
    const long requests = io.requests;
    for (long n = 1; n <= requests; ++n) {
        FakeIo interrupted;
        interrupted.t = before;
        interrupted.cut_at = n;
        run(interrupted, "newer");
        FakeIo resumed;
        resumed.t = interrupted.t;
        REQUIRE(run(resumed, "newer") == st_done);
        CHECK(resumed.t.files.at(C + "samples/s.wav") == "owner edit");
        CHECK(resumed.t.files.at(C + catalog) == newer.at(catalog));
    }
}

TEST_CASE("factory content: a switch after an unfinished stock restore replaces its ordinary files, at each cut") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    Files newer = official_files;
    newer["samples/s.wav"] = "new sample";
    newer.erase("display/a.svg");
    add_factory(io.t, "newer", newer);
    for (const auto& f : official_files) io.t.objects.erase(C + f.first); // each its own writable file
    io.t.files[restored] = "";
    const Tree before = io.t;
    io.requests = 0;
    REQUIRE(run(io, "newer") == st_done);
    const long requests = io.requests;
    for (long n = 1; n <= requests; ++n) {
        FakeIo interrupted;
        interrupted.t = before;
        interrupted.cut_at = n;
        run(interrupted, "newer");
        FakeIo resumed;
        resumed.t = interrupted.t;
        REQUIRE(run(resumed, "newer") == st_done);
        for (const auto& f : newer) CHECK(resumed.t.files.at(C + f.first) == f.second);
        CHECK_FALSE(resumed.t.files.count(C + "display/a.svg"));
        CHECK_FALSE(resumed.t.files.count(restored));
    }
}

TEST_CASE("factory content: adopted upgrade without a content set leaves the active files alone") {
    FakeIo io;
    io.t = migrate_seed();
    migrate(io);
    add_factory(io.t, "opxy-126", official_files);
    REQUIRE(run(io, "opxy-126") == st_done);
    auto m = manifest("Upgrade", false);
    m.replace(m.find("official"), 8, "unverified");
    io.t.files[F + "upgrade/manifest.json"] = m;
    io.written.clear();
    REQUIRE(run(io, "upgrade") == st_done);
    CHECK(io.written.empty());
    CHECK(std::string(state_of(io).entry) == "opxy-126");
}

TEST_CASE("a blob made again: one copy, read back, and nothing wrong under its name at any cut") {
    namespace ma = xyf::managed_asset;
    const std::string data(9000, 'd'), live = C + "samples/s.wav";
    const std::string blob = std::string(xyf::blob::root) + "/" + hex(data);
    FakeIo seed;
    for (const char* d : {"/yaffs2/xy-forever", "/yaffs2/xy-forever/tmp", "/yaffs2/content", "/yaffs2/content/samples"})
        seed.t.dirs.insert(d);
    seed.t.dirs.insert(xyf::blob::root);
    seed.t.files[live] = data;
    seed.t.files[blob] = "bad";
    seed.t.objects[blob] = Tree::sealed | 500u;
    const auto run = [&](FakeIo& io) {
        ma::Asset a;
        const std::string digits = hex(data);
        REQUIRE(ma::begin(a, live.c_str(), reinterpret_cast<const uint8_t*>(digits.data()), true, true));
        ma::Result r;
        while ((r = ma::step(a, io)) == ma::more) {}
        if (r != ma::ready) ma::abandon(a, io);
        return r;
    };
    FakeIo whole = seed;
    REQUIRE(run(whole) == ma::ready);
    CHECK(whole.t.files.at(blob) == data);
    CHECK((whole.t.objects.at(blob) & Tree::sealed));
    CHECK(std::count(whole.reads.begin(), whole.reads.end(), live) == 1);
    CHECK(whole.reads.size() == 2); // the source, then the sealed file's read-back
    for (long at = 1; at <= whole.requests; ++at) {
        FakeIo io = seed;
        io.cut_at = at;
        CHECK(run(io) != ma::ready);
        CHECK((!io.t.files.count(blob) || io.t.files.at(blob) == "bad" || io.t.files.at(blob) == data));
        CHECK(io.t.files.at(live) == data);
    }
    for (long at = 1; at <= whole.requests; ++at) { // one refused request, the link's among them: never a success
        FakeIo io = seed;
        io.fail_at = at;
        CHECK(run(io) != ma::ready);
        CHECK(io.t.files.at(live) == data);
    }
    FakeIo other = seed;
    other.t.files[live] = "edited";
    CHECK(run(other) == ma::source); // the next source may do: the name is untouched, no scratch left
    CHECK(other.t.files.at(blob) == "bad");
    CHECK(other.t.files.size() == seed.t.files.size());
    FakeIo gone = seed;
    gone.t.files.erase(live);
    CHECK(run(gone) == ma::storage);
}

TEST_CASE("a blob made again: a write that went wrong never gets its name, and only a bad blob is unlinked first") {
    namespace ma = xyf::managed_asset;
    const std::string data(9000, 'd'), live = C + "samples/s.wav", digits = hex(data);
    const std::string blob = std::string(xyf::blob::root) + "/" + digits;
    FakeIo seed;
    for (const char* d : {"/yaffs2/xy-forever", "/yaffs2/xy-forever/tmp", "/yaffs2/content", "/yaffs2/content/samples"})
        seed.t.dirs.insert(d);
    seed.t.dirs.insert(xyf::blob::root);
    seed.t.files[live] = data;
    seed.t.files[blob] = "bad";
    seed.t.objects[blob] = Tree::sealed | 500u;
    const auto run = [&](FakeIo& io, const std::string& from, bool bad) {
        ma::Asset a;
        REQUIRE(ma::begin(a, from.c_str(), reinterpret_cast<const uint8_t*>(digits.data()), true, bad));
        ma::Result r;
        while ((r = ma::step(a, io)) == ma::more) {}
        if (r != ma::ready) ma::abandon(a, io);
        return r;
    };
    // Refused: the old blob and the live file as they were, no scratch left, nothing open on A.
    const auto refused = [&](const FakeIo& io) { CHECK((io.t.files == seed.t.files && io.blob.empty())); };
    for (long put = 1; put <= 3; ++put) {
        FakeIo flipped = seed;
        flipped.flip_put = put;
        CHECK(run(flipped, live, true) == ma::damaged); // only the read-back can tell
        refused(flipped);
        FakeIo failed = seed;
        failed.fail_put = put;
        CHECK(run(failed, live, true) == ma::storage);
        CHECK(failed.puts == put); // it ends there
        refused(failed);
    }
    FakeIo closing = seed;
    closing.fail_close = true;
    CHECK(run(closing, live, true) == ma::storage);
    refused(closing);
    // An unsealed blob with the right bytes may be the only copy: its name has them at every cut.
    FakeIo only = seed;
    only.t.files.erase(live);
    only.t.files[blob] = data;
    only.t.objects[blob] = 500u;
    FakeIo whole = only;
    REQUIRE(run(whole, blob, false) == ma::ready);
    CHECK((whole.t.objects.at(blob) & Tree::sealed));
    for (long at = 1; at <= whole.requests; ++at) {
        FakeIo io = only;
        io.cut_at = at;
        run(io, blob, false);
        CHECK((io.t.files.count(blob) && io.t.files.at(blob) == data));
    }
    // A bad blob loses its name before the new one takes it, so its other names keep their file (publish_seal).
    FakeIo bad = seed;
    REQUIRE(run(bad, live, true) == ma::ready);
    CHECK(std::count(bad.written.begin(), bad.written.end(), blob) == 2); // unlinked, then renamed onto
}

TEST_CASE("factory content: adoption makes a damaged blob again from the live file, and no other") {
    const std::string path = "samples/s.wav", data = official_files.at(path);
    const std::string blob = std::string(xyf::blob::root) + "/" + hex(data);
    const std::string twisted(data.size(), 'x');
    for (const std::string& found : {twisted, std::string("short"), data})
        for (const bool sealed : {true, false}) {
            Tree before = migrate_seed();
            before.dirs.insert(xyf::blob::root);
            before.files[blob] = found;
            before.objects[blob] = sealed ? Tree::sealed | 700u : 700u;
            FakeIo count;
            count.t = before;
            migrate(count);
            const auto check = [&](const FakeIo& io) {
                CHECK(io.t.files.at(blob) == data);
                CHECK((io.t.objects.at(blob) & Tree::sealed));
                CHECK((io.t.objects.at(blob) == (Tree::sealed | 700u)) == (sealed && found == data));
                CHECK(io.t.files.at(C + path) == data);
                CHECK(io.t.objects.at(C + path) == io.t.objects.at(blob));
            };
            check(count);
            for (long n = 1; n <= count.requests; ++n) {
                FakeIo io;
                io.t = before;
                io.cut_at = n;
                migrate(io);
                CHECK(io.t.files.at(C + path) == data);
                FakeIo resumed;
                resumed.t = io.t;
                migrate(resumed);
                CHECK(resumed.t.files.at(blob) == data);
                CHECK(resumed.t.files.at(managed_list) == list_text(official_files));
            }
        }
}
