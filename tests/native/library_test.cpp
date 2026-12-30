// target/boot/library.hpp: the library scanner and the boot choice, over an in-memory file system
// offering the same direct_* calls as the cold read-only storage session.
#include "doctest.h"
#include "boot/library.hpp"
#include <string.h>
#include <string>
using namespace xyf;
using xy_forever::services::Error;

namespace {
struct File {
    const char* path;
    const char* text;
};
struct Dir {
    const char* path;
    const char* names[24];
    bool regular[24];
    unsigned count;
};
struct FakeFs {
    File files[32];
    unsigned file_count;
    Dir dirs[4];
    unsigned dir_count;
    struct Open {
        const File* file;
        uint32_t position;
    } open[8];
    int open_fds, open_dirs;
    const Dir* dir;
    unsigned dir_at;
    uint8_t dirent[80];
    bool fail_closedir, opened_layout;
    const char* fail_open;
    int error;
    int direct_open(const char* path) {
        if (fail_open && !strcmp(fail_open, path)) {
            error = -5;
            return -1;
        }
        if (strstr(path, "/layout.json")) opened_layout = true;
        for (unsigned i = 0; i != file_count; ++i)
            if (!strcmp(files[i].path, path))
                for (int h = 0; h != 8; ++h)
                    if (!open[h].file) {
                        open[h].file = &files[i];
                        open[h].position = 0;
                        ++open_fds;
                        return h;
                    }
        error = -2;
        return -1;
    }
    int direct_error() const { return error; }
    int direct_read(int fd, uint8_t* out, uint32_t count) {
        Open& o = open[fd];
        const char* text = o.file->text ? o.file->text : "LDR";
        const uint32_t size = uint32_t(strlen(text));
        if (count > size - o.position) count = size - o.position;
        memcpy(out, text + o.position, count);
        o.position += count;
        return int(count);
    }
    int direct_close(int fd) {
        open[fd].file = 0;
        --open_fds;
        return 0;
    }
    uint32_t direct_opendir(const char* path) {
        for (unsigned i = 0; i != dir_count; ++i)
            if (!strcmp(dirs[i].path, path)) {
                dir = &dirs[i];
                dir_at = 0;
                ++open_dirs;
                return 0x1234;
            }
        return 0;
    }
    const uint8_t* direct_readdir(uint32_t handle) {
        if (handle != 0x1234 || dir_at == dir->count) return 0;
        memset(dirent, 0xee, sizeof(dirent));
        dirent[library::dirent_type] = dir->regular[dir_at] ? 8 : 4;
        strcpy(reinterpret_cast<char*>(dirent + library::dirent_name), dir->names[dir_at]);
        ++dir_at;
        return dirent;
    }
    int direct_closedir(uint32_t) {
        --open_dirs;
        return fail_closedir ? -1 : 0;
    }
};

static uint8_t scratch[library::scratch_needed];
static library::Library lib;
// A state slot (state-a.json) naming default and once.
static const char* slot(char (&out)[512], const char* default_id, const char* once) {
    store::State s = {};
    strcpy(s.default_id, default_id);
    strcpy(s.once, once);
    REQUIRE(state::write_slot(s, 1, out, sizeof(out)));
    return out;
}
// A firmware manifest.json: generation (an assembled mod set) when given.
static const char* manifest_text(std::string& out, const char* name, const char* kind, unsigned bytes,
                                 const char* crc32, const char* generation = 0) {
    const std::string zeros(64, '0');
    out = std::string("{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\",\"name\":\"") +
          name + "\",\"kind\":\"" + kind + "\",\"bytes\":" + std::to_string(bytes) + ",\"crc32\":\"" + crc32 +
          "\",\"sha256\":\"" + zeros + "\"" +
          (generation ? std::string(",\"generation\":\"") + generation + "\",\"needs_os\":\"" + zeros + "\"" : "") +
          "}";
    return out.c_str();
}
// content-state.json: the head line, the file lines, "]}".
static std::string content_record(const std::string& head, const char* file = 0) {
    return "{\"schema\":\"xy-forever.content-state\",\"schema_version\":1,\"state\":\"" + head + "\",\"files\":[\n" +
           (file ? std::string("[\"") + file + "\"]\n" : "") + "]}\n";
}

}  // namespace

TEST_CASE("scan and boot choice") {
    static FakeFs fs;
    unsigned n = 0;
    static char state_text[512], mods_state[512];
    static std::string official_manifest, broken_manifest, mods_manifest;
    fs.files[n++] = {"/yaffs2/xy-forever/state-a.json", slot(state_text, "opxy-121", "granular")};
    fs.files[n++] = {"/yaffs2/xy-forever/firmware/opxy-121/manifest.json",
                     manifest_text(official_manifest, "OP-XY 1.2.1", "official", 2373336, "89d08ddd")};
    fs.files[n++] = {"/yaffs2/xy-forever/firmware/opxy-121/os.ldr", 0};
    fs.files[n++] = {"/yaffs2/xy-forever/firmware/granular/os.ldr", 0};
    fs.files[n++] = {"/yaffs2/xy-forever/firmware/granular/layout.json", "invalid external leftovers"};
    fs.files[n++] = {"/yaffs2/xy-forever/firmware/broken/manifest.json",
                     manifest_text(broken_manifest, "Broken", "unverified", 10, "00000000")};
    fs.files[n++] = {"/yaffs2/xy-forever/firmware/broken/os.ldr", 0};
    fs.file_count = n;
    fs.dirs[0] = {"/yaffs2/xy-forever/firmware",
                  {".", "..", "opxy-121", "granular", "broken", "Bad Name", "notes.txt", "noimage", "granular"},
                  {false, false, false, false, false, false, true, false, false},
                  9};
    fs.dir_count = 1;

    REQUIRE(library::scan_direct(fs, lib, scratch, 100) == Error::capacity);
    REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
    REQUIRE((fs.open_fds == 0 && fs.open_dirs == 0));
    REQUIRE((lib.has_state && !strcmp(lib.state.default_id, "opxy-121") && !strcmp(lib.state.once, "granular")));
    REQUIRE(lib.count == 4);                                   // broken, granular, noimage, opxy-121 (sorted)
    REQUIRE((!strcmp(lib.entries[0].id, "broken") && !strcmp(lib.entries[1].id, "granular")));
    REQUIRE((!strcmp(lib.entries[2].id, "noimage") && !strcmp(lib.entries[3].id, "opxy-121")));
    REQUIRE((lib.entries[0].usable && lib.entries[0].info.has_bytes && lib.entries[0].info.bytes == 10));
    REQUIRE((lib.entries[1].usable && lib.entries[1].info.machines == 0 && !fs.opened_layout));
    REQUIRE(!strcmp(lib.entries[1].info.name, "granular"));   // no manifest.json -> id as name
    REQUIRE((!lib.entries[2].usable && !lib.entries[2].image_present));
    REQUIRE((lib.entries[3].usable && lib.entries[3].info.kind == store::kind_official &&
             lib.entries[3].info.crc32 == 0x89d08dddu && !strcmp(lib.entries[3].info.name, "OP-XY 1.2.1")));
    REQUIRE(lib.skipped == 3);                                 // "Bad Name", duplicate "granular", noimage

    uint32_t index = 99;
    REQUIRE((library::boot_choice(lib, index) == library::Choice::once && index == 1));
    strcpy(lib.state.once, "noimage");
    REQUIRE((library::boot_choice(lib, index) == library::Choice::by_default && index == 3));
    strcpy(lib.state.default_id, "missing");
    REQUIRE(library::boot_choice(lib, index) == library::Choice::menu);

    // A slot that is not one (an old key=value state, a text past its capacity): no state.
    fs.files[0].text = "default=opxy-121\nonce=granular\n";
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && !lib.has_state));
    static char over[9000];
    memset(over, '#', sizeof(over) - 1);
    over[sizeof(over) - 1] = 0;
    fs.files[0].text = over;
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && !lib.has_state));
    REQUIRE(fs.open_fds == 0);
    fs.fail_closedir = true;
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::directory && lib.count == 0));
    fs.fail_closedir = false;
    // An assembled mod set (manifest.json with generation) is listed, its content not installed: not usable,
    // never the boot choice even as default or once (content_installed).
    fs.files[0].text = slot(mods_state, "mods-a", "mods-a");
    fs.files[fs.file_count++] = {
        "/yaffs2/xy-forever/firmware/mods-a/manifest.json",
        manifest_text(mods_manifest, "OP-XY mods", "open-xy", 10, "00000000", "0.0.6-370a949e96aa")};
    fs.files[fs.file_count++] = {"/yaffs2/xy-forever/firmware/mods-a/os.ldr", 0};
    fs.dirs[0].names[1] = "mods-a";
    fs.dirs[0].regular[1] = false;
    REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
    const int32_t mods = library::find(lib, "mods-a");
    REQUIRE((mods >= 0 && lib.entries[mods].image_present && lib.entries[mods].content_missing &&
             !lib.entries[mods].usable && !strcmp(lib.entries[mods].info.name, "OP-XY mods")));
    REQUIRE((!library::content_installed(lib.content, lib.entries[mods]) &&
             library::content_installed(lib.content, lib.entries[0])));
    REQUIRE(library::boot_choice(lib, index) == library::Choice::menu);
    // The content state record decides. Installed for mods-a: mods-a usable (the boot choice), the
    // stock entries not; switching (or a malformed record): nothing; official again: the stock entries.
    const int32_t stock = library::find(lib, "opxy-121");
    REQUIRE((stock >= 0 && lib.entries[stock].usable && lib.content.kind == content::official));
    static const std::string installed = content_record("installed\",\"entry\":\"mods-a", "display/x.svg"),
                             switching = content_record("switching\",\"target\":\"mods-a", "display/x.svg"),
                             cut = installed.substr(0, 90), upper = content_record("installed\",\"entry\":\"Mods-a"),
                             other = content_record("installed\",\"entry\":\"mods-b"),
                             official = content_record("official");
    fs.files[fs.file_count++] = {"/yaffs2/xy-forever/content-state.json", installed.c_str()};
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok &&
             lib.content.kind == content::installed));
    REQUIRE((lib.entries[mods].usable && !lib.entries[mods].content_missing && !lib.entries[stock].usable &&
             lib.entries[stock].content_missing));
    REQUIRE((library::boot_choice(lib, index) == library::Choice::once && index == uint32_t(mods)));
    const char* const unbootable[5] = {switching.c_str(), cut.c_str(), upper.c_str(), "garbage",
                                       "state=installed\nentry=mods-a\n"};
    for (const char* text : unbootable) {
        fs.files[fs.file_count - 1].text = text;
        REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok &&
                 lib.content.kind == content::switching));
        REQUIRE((!lib.entries[mods].usable && !lib.entries[stock].usable &&
                 library::boot_choice(lib, index) == library::Choice::menu));
    }
    fs.files[fs.file_count - 1].text = other.c_str();
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && !lib.entries[mods].usable &&
             !lib.entries[stock].usable));
    fs.files[fs.file_count - 1].path = "/yaffs2/xy-forever/content-state.json.old"; // only the .old: a cut write
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok &&
             lib.content.kind == content::switching));
    REQUIRE((!lib.entries[mods].usable && !lib.entries[stock].usable));
    fs.files[fs.file_count - 1].path = "/yaffs2/xy-forever/content-state.json";
    fs.files[fs.file_count - 1].text = official.c_str();
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && !lib.entries[mods].usable &&
             lib.entries[stock].usable));
    REQUIRE(fs.open_fds == 0);
    --fs.file_count;
    // Native metadata, and strict refusal cannot turn an invalid assembled entry into apparently official firmware.
    const unsigned native_at = fs.file_count++;
    fs.files[native_at] = {
        "/yaffs2/xy-forever/firmware/granular/manifest.json",
        "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\","
        "\"name\":\"Native granular\",\"kind\":\"unverified\",\"bytes\":10,\"crc32\":\"00000000\","
        "\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"machines\":3}"};
    REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
    REQUIRE((lib.entries[1].usable && lib.entries[1].has_info && lib.entries[1].info.machines == 3 &&
             !strcmp(lib.entries[1].info.name, "Native granular") && !lib.entries[1].invalid_record));
    // A firmware the user added (kind custom) boots on whatever content/ holds: another entry's content, or a switch
    // left unfinished. The same goes for an unverified image unless it has its own content (the previous OS).
    const char* const unverified_native = fs.files[native_at].text;
    const char* const user_native = "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\","
                                    "\"name\":\"Mine\",\"kind\":\"custom\",\"bytes\":10,\"crc32\":\"00000000\","
                                    "\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}";
    for (const std::string* text : {&installed, &switching}) {
        fs.files[fs.file_count++] = {"/yaffs2/xy-forever/content-state.json", text->c_str()};
        fs.files[native_at].text = user_native;
        REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
        REQUIRE((lib.entries[1].usable && !lib.entries[1].content_missing &&
                 lib.entries[1].info.kind == store::kind_custom && !lib.entries[stock].usable));
        fs.files[native_at].text = unverified_native;
        REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
        REQUIRE((lib.entries[1].usable && !lib.entries[1].content_missing));
        std::string found(unverified_native);
        found.insert(found.size() - 1, ",\"content\":\"found\"");
        fs.files[native_at].text = found.c_str();
        REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
        REQUIRE((!lib.entries[1].usable && lib.entries[1].content_missing && !lib.entries[1].invalid_record));
        fs.files[native_at].text = unverified_native;
        --fs.file_count;
    }
    // A valid mod manifest alongside os.ldr is never firmware. Reports still parse
    // mod metadata, but firmware library/content/journal callers require firmware.
    const char* saved_native = fs.files[native_at].text;
    fs.files[native_at].text = "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"mod\","
                               "\"name\":\"Not firmware\",\"machine\":\"synth\",\"generation\":\"kit1\"}";
    REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
    REQUIRE((lib.entries[1].invalid_record && !lib.entries[1].usable && !lib.entries[1].has_info));
    strcpy(lib.state.default_id, "granular");
    lib.state.once[0] = 0;
    REQUIRE(library::boot_choice(lib, index) == library::Choice::menu);
    fs.files[native_at].text = saved_native;
    fs.fail_open = fs.files[native_at].path;
    REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
    REQUIRE((lib.entries[1].invalid_record && !lib.entries[1].usable && !lib.entries[1].has_info));
    fs.fail_open = 0;
    const char* invalid[] = {"",
                             "{",
                             "{}",
                             "{\"schema\":\"xy-forever.package\",\"schema_version\":2,\"type\":\"firmware\"}",
                             "{\"schema\":\"stock.pack\",\"schema_version\":1}",
                             "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\"}"};
    for (unsigned k = 0; k != sizeof(invalid) / sizeof(invalid[0]); ++k) {
        fs.files[native_at].text = invalid[k];
        REQUIRE(library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok);
        REQUIRE((lib.entries[1].invalid_record && !lib.entries[1].usable && !lib.entries[1].has_info));
        strcpy(lib.state.default_id, "granular");
        lib.state.once[0] = 0;
        REQUIRE(library::boot_choice(lib, index) == library::Choice::menu); // valid other entries are not substitutes
    }
    fs.files[native_at].text = over;
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && lib.entries[1].invalid_record));
    --fs.file_count;
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && lib.entries[1].usable &&
             !lib.entries[1].invalid_record && lib.entries[1].info.machines == 0));
    fs.dir_count = 0;                                          // no firmware folder: empty library, not an error
    REQUIRE((library::scan_direct(fs, lib, scratch, sizeof(scratch)) == Error::ok && lib.count == 0));
    REQUIRE(library::boot_choice(lib, index) == library::Choice::menu);
}
