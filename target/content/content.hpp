#ifndef XYF_CONTENT_HPP
#define XYF_CONTENT_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "../../native/text.hpp"
// What /yaffs2/content/ currently matches (the content state record, docs/storage/state.md "Content
// state"), and the one path rule for every write the content switch makes (allowed). Freestanding:
// processor A reads the record's head in the library scan (library.hpp), processor B runs the switch
// (content_job.hpp). What stays here is static: an inline (weak) function is a register call on Blackfin, which the
// builder's call audit rejects.
//
// The record, /yaffs2/xy-forever/content-state.json (schema xy-forever.content-state), written under tmp/ and
// renamed over it. Its layout is the format (the switch writes it; A reads its head by the exact bytes, B its files line by line):
//   {"schema":"xy-forever.content-state","schema_version":1,"state":"<state>"<id>,"files":[    the head, one line
//   ["<path>","<64 hex>"],                         one line per file XY Forever installed in /yaffs2/content/
//   ["<path>"]                                     (relative to it, any order; the SHA-256 written, or none)
//   ]}
// state "official" (also: no record at all); "installed" with ,"entry":"<id>": content/ matches library entry <id>
// (an assembled mod set); "switching" with ,"target":"<id>": a switch started and has not finished: nothing boots.
// Replaced in one rename (records/replace.hpp). 0.5.0 moved the old record to .old first: only a .old (a cut there)
// reads as switching, never as official.
namespace xyf { namespace content {
// what the first start found: {"differs":true|false}, whether OS 1.2.1's content as found differs from official
// (a file changed or missing: its list is not the official one; schema xy-forever.found).
XYF_SHARED_CONST const char* found_note = "/yaffs2/xy-forever/found.json";
// the previous OS's entry. Its own files stay only in content/ (the first start copies none of them); a switch
// away moves each into firmware/previous/content/ first (content_job.hpp st_keep).
XYF_SHARED_CONST const char* previous_entry = "previous";
XYF_SHARED_CONST const char* found_schema = "xy-forever.found";
XYF_SHARED_CONST const char* record_path = "/yaffs2/xy-forever/content-state.json";
XYF_SHARED_CONST const char* record_old =
    "/yaffs2/xy-forever/content-state.json.old"; // 0.5.0's, while it replaced the record
XYF_SHARED_CONST const char* head_text = "{\"schema\":\"xy-forever.content-state\",\"schema_version\":1,\"state\":\"";
XYF_SHARED_CONST const char* files_text = "\",\"files\":[\n";
XYF_SHARED_CONST const char* saved_folder = "/yaffs2/xy-forever/content-official";
XYF_SHARED_CONST const char* saved_list = "/yaffs2/xy-forever/content-official/content.sha256";
XYF_SHARED_CONST const char* managed_list = "/yaffs2/xy-forever/content-official/managed.sha256";
XYF_SHARED_CONST const char* original_list = "/yaffs2/xy-forever/firmware/opxy-121/content.sha256";
XYF_SHARED_CONST const char* saved_catalog = "/yaffs2/xy-forever/content-official/op1_factory.json";
// A stock restore began: its files are ordinary ones, as an owner's are, until the next switch has replaced them.
XYF_SHARED_CONST const char* restored = "/yaffs2/xy-forever/recovery/restored";
XYF_SHARED_CONST char root[] = "/yaffs2/content/";         // the OS's content folder
XYF_SHARED_CONST const char* catalog = "op1_factory.json"; // relative to root
static const uint32_t root_bytes = sizeof(root) - 1;
static const uint32_t max_path = 240;                   // bytes with the NUL (file_engine::max_path)
static const uint32_t max_rel = 160;                    // a listed path (docs/storage/packages.md files.sha256)
static const uint32_t head_bytes = 128;                 // A reads only this much of the record (the head)

enum Kind : uint32_t { official = 0, installed = 1, switching = 2, removed = 3 };
struct State {
    uint32_t kind;
    char entry[32];
};        // entry: for installed

// t[0..n) starts with s; at: where s ends, or the first byte that differs.
bool starts(const uint8_t* t, uint32_t n, const char* s, uint32_t& at);
// The record's head. Anything but the official and installed heads is "switching" (needs repair: nothing boots).
void parse(const uint8_t* t, uint32_t n, State& s);
// Processor A (library scan, read-only direct API): no record (and no .old) = official; only a .old, or a
// record it cannot read whole enough = switching.
template<class Fs> static void read_state(Fs& fs, State& s) {
    s.kind = official;
    s.entry[0] = 0;
    const int fd = fs.direct_open(record_path);
    if (fd < 0) {
        const int old = fs.direct_open(record_old);
        if (old >= 0) {
            fs.direct_close(old);
            s.kind = switching;
        }
        return;
    }
    uint8_t head[head_bytes];
    uint32_t n = 0;
    for (uint32_t guard = 0; guard != 8 && n != head_bytes; ++guard) {
        const int got = fs.direct_read(fd, head + n, head_bytes - n);
        if (got <= 0 || uint32_t(got) > head_bytes - n) break;
        n += uint32_t(got);
    }
    fs.direct_close(fd);
    parse(head, n, s);
}
using xyf_core::text::same;
// THE rule (library content_installed): an assembled mod set's (or an entry's own) content is installed when
// the state is
// installed for it; every other entry runs on the official content. Switching: nothing is installed.
static inline bool matches(const State& s, const char* id, bool mod_set) {
    if (s.kind == switching) return false;
    return mod_set ? s.kind == installed && same(s.entry, id) : s.kind == official;
}

// ---- the path rule: every path the content switch writes, renames onto, removes or makes
enum class Use : uint32_t {
    blob,            // verified raw SHA-256 cache and its scratch folder
    record,          // the record (or 0.5.0's .old)
    saved,           // the saved official catalog and list, their folder
    catalog,         // /yaffs2/content/op1_factory.json
    install,         // a file of the target entry's files.sha256 (or its .part)
    make_folder,     // a folder for an install path
    remove_file,     // a file the record says XY Forever installed (or its .part)
    remove_folder    // a folder left empty by remove_file
};
// official: the path (relative to root, without ".part") is listed in the official content.sha256 (install,
// remove_file) or is a folder of a listed path (remove_folder). Writes: only the record, the saved official
// files and, in /yaffs2/content/, the catalog and non-official paths outside dlc/. Never user/, the boot
// partition or bootloader.dev (not under these roots, or refused by well_formed).
bool allowed(Use use, const char* path, bool official);

// a + b[0..bn) + c into out (max_path); false when it does not fit.
bool join(char* out, const char* a, const uint8_t* b, uint32_t bn, const char* c);
bool join(char* out, const char* a, const uint8_t* b, uint32_t bn);
bool join(char* out, const char* a);

// ---- shasum lists (files.sha256, content.sha256): `<64 hex><space><space or *><path>` LF
struct Line {
    uint32_t hash, path, bytes, next;
};      // offsets into the text
using xyf_core::text::is_hex_digit;
// The line at `at`. False at the end (bad = false) or on a malformed line (bad = true).
bool line(const uint8_t* t, uint32_t n, uint32_t at, Line& l, bool& bad);
// Bytewise order of two byte strings (LC_ALL=C sort).
int order(const uint8_t* a, uint32_t an, const uint8_t* b, uint32_t bn);
static inline uint32_t unhex(uint8_t c) { return c <= '9' ? uint32_t(c - '0') : uint32_t(c - 'a' + 10); }
bool hash_equal(const uint8_t* hex, const uint8_t* digest);
// the catalog's line in a list: files.sha256 names it as list_catalog, content.sha256 as catalog. A reads the
// list in pieces (find_feed, any split): hex is the first well-formed LF-ended line with exactly that path's hash.
XYF_SHARED_CONST const char* list_catalog = "content/op1_factory.json";
struct LineFinder {
    const char* path;
    uint32_t column, length;
    bool alive, found;
    uint8_t line[64], hex[64];
};
void find_begin(LineFinder& f, const char* path);
void find_feed(LineFinder& f, const uint8_t* t, uint32_t n);
}}
#endif
