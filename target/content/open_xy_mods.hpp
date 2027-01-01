#ifndef XYF_OPEN_XY_MODS_HPP
#define XYF_OPEN_XY_MODS_HPP
#include <stdint.h>
// Open-XY's loadable mods as its files say, for the menu's Mods page: /yaffs2/open-xy/modules/<id>.xymod (each file's
// header and manifest), settings.json (which are on), logs/status-*.json and state.json (what the last start did).
// Open-XY owns the formats (its docs/loadable-standard.md, docs/loadable.md for the reasons); the rules are the
// website's (clients/ts/src/open-xy-mods.ts, open-xy-installed.ts). Pure: no storage, no stock call, no allocation.
// JSON is read in place, never copied into a tree: settings.json is changed by editing its text, so whatever else it
// holds stays byte for byte, and a long status file needs no more memory than its text.
namespace xyf { namespace open_xy {
static const char settings_path[] = "/yaffs2/open-xy/settings.json";
// The copy that Open-XY's own site keeps while it replaces that file: read when the file is missing or damaged.
static const char previous_path[] = "/yaffs2/open-xy/settings.previous.json";
static const uint32_t header_bytes = 32, format = 4, max_manifest = 16 * 1024;
static const uint32_t max_depth = 16; // the nesting of settings.json that every Open-XY reads
static const uint32_t unlimited_from = 1u << 16 | 9; // the first Open-XY interface that takes any number of mods: 1.9
// What one before it reads of settings.json: bytes, JSON values (keys included), mods turned on.
static const uint32_t max_settings = 32 * 1024, max_values = 2048, max_enabled = 256;
static const uint32_t max_files = 8192;  // the files listed: the room there is (cold_layout.hpp XYF_MODS_LIST)
static const uint32_t max_rows = 10240;  // them, and the IDs that only settings.json or a status file names
static const uint32_t no_row = 0xffffu;
static const uint32_t places = 32768;    // of Table::place: a power of two, well over max_rows
enum Flag : uint8_t {
    f_file = 1,     // a file in modules/ (else a row only the records name: never listed)
    f_on = 2,       // on, as the page shows it
    f_saved = 4,    // on in settings.json as last read or written; f_on differs: a switch for the next boot
    f_sent = 8,     // on in the text being written
    f_was = 16,     // on at Open-XY's last start
    f_crc = 32,     // crc is known
    f_seen = 64,    // met by the listing that runs
    f_head = 128    // its header and manifest are read
};
enum Problem : uint8_t { p_none = 0, p_damaged, p_misnamed, p_unread };
// A mark's own bits (Row.mark). m_was: settings.json had the mod on when it was marked, which the plan changes before it
// deletes the file. m_failed: a plan could not delete it. m_look: the plan has still to see that it is the marked file.
enum Mark : uint8_t { m_was = 1, m_failed = 2, m_look = 4 };
struct Row {
    char id[32];      // the file's name without .xymod: the mod's ID in settings.json
    char name[32];
    char version[20]; // "" none; p_misnamed: the ID the file holds
    char kind[12];    // "" not known
    uint32_t print;  // which file this is (print_of; 0: not known)
    uint32_t marked; // the print of the file that the next boot deletes (0: none)
    uint32_t crc, size, needs; // its header's CRC-32; the file's bytes; the interface it needs (version_word)
    uint32_t last_crc[2];      // the CRC-32 each processor's status has for it (0: none)
    uint16_t other[2];         // the mod it can't run beside (reason 29): its row, or no_row
    uint8_t reason[2];         // each processor's reason
    uint8_t refused;           // bit per processor: refused, skipped or not loaded there (reasons 25, 26)
    uint8_t listed;            // bit per processor: its status names the mod
    uint8_t flags, problem;
    uint8_t kept;              // filter_on or filter_off while that lists it: stays there once switched; else 0
    uint8_t mark;              // Mark, while marked
};
// What the Mods page lists: all, the mods that are on, those that are off, or one kind (filter_kinds + its place in the
// order below).
enum Filter : uint32_t { filter_all = 0, filter_on = 1, filter_off = 2, filter_kinds = 3, filters = 9 };
static const char* const filter_names[filters] = {"all",      "on only", "off only", "synths",    "drums",
                                                  "samplers", "effects", "players",  "extensions"};
// s_unread: it can't be read, or is far over the size Open-XY takes (nothing is changed then, as for s_newer).
enum SettingsState : uint32_t { s_ok = 0, s_damaged, s_newer, s_unread };
// Why every mod is paused; of several, the highest is said.
enum Held : uint8_t { held_none = 0, held_crashes, held_marker, held_starts };
struct Table {
    uint32_t count, settings;  // SettingsState
    uint32_t has_status;       // bit per processor: its status file was read
    uint8_t held;              // Held: why Open-XY's next start loads no mod (starts_held, crashes_held)
    uint32_t offers[2];        // the interface each offers (version_word)
    uint32_t files;            // the files listed, and their rows by name (sort)
    uint32_t filter, shown;    // Filter, and the rows of order it lists (show)
    bool more;                 // files past max_files: not listed
    bool over, over_sent;      // settings.json is past the limits below unlimited; so is edit_settings' text
    uint16_t order[max_files];
    uint16_t list[max_files];
    uint16_t place[places];    // the rows by their ID's hash (row_of); no_row: none there
    Row rows[max_rows];
};
static inline bool on(const Row& r) { return (r.flags & f_on) != 0; }
static inline bool was(const Row& r) { return (r.flags & f_was) != 0; }
// (its version: "" when the package has none; a misnamed file's holds its ID instead)
static inline bool has_version(const Row& r) { return r.problem != p_misnamed && r.version[0]; }
static inline bool edited(const Row& r) { return ((r.flags & f_on) != 0) != ((r.flags & f_saved) != 0); }
static inline bool gone(const Row& r) { return r.marked != 0; } // the next boot deletes its file
static inline bool stays(const Row& r) { return on(r) && !gone(r); } // on after the next boot
static inline bool due(const Row& r) { return stays(r) != ((r.flags & f_saved) != 0); } // settings.json has to change
static inline bool fixed(const Table& t) { return t.settings == s_newer || t.settings == s_unread; } // nothing turns
static inline void unmark(Row& r) { r.marked = r.mark = 0; }
static inline void mark(Row& r) { // for deletion: the file it is now
    r.marked = r.print;
    r.mark = r.flags & f_saved ? m_was : 0;
}
// Whether the Open-XY that started last takes any number of mods, as both its processors said (one not known: it doesn't).
static inline bool unlimited(const Table& t) { return t.offers[0] >= unlimited_from && t.offers[1] >= unlimited_from; }
// Whether it loads none of them for that.
static inline bool too_many(const Table& t) {
    return t.over &&
           ((t.has_status & 1u && t.offers[0] < unlimited_from) || (t.has_status & 2u && t.offers[1] < unlimited_from));
}
static inline void turn(Row& r, bool to) { r.flags = uint8_t(to ? r.flags | f_on : r.flags & ~f_on); }

void clear(Table& t);
// The row of id (n bytes), made when there is none; no_row: the table is full, or no row can have that ID.
uint32_t row_of(Table& t, const char* id, uint32_t n, bool make);
// A listing of modules/: begin, each file (false: no mod's file, or no room), end (files gone lose their row's place).
void list_begin(Table& t);
bool list_file(Table& t, const char* name, uint32_t n, uint32_t size);
void list_end(Table& t);
// A file's first n bytes. True: done. False: its manifest lies at..at + bytes, past them: read it, then manifest().
bool head(Row& r, const uint8_t* data, uint32_t n, uint32_t& at, uint32_t& bytes);
void manifest(Row& r, const char* text, uint32_t n);
void unread(Row& r); // the file can't be read
// Tells a file from any other put in its place, by its inode, its size and its first n bytes (never 0).
uint32_t print_of(uint32_t inode, uint32_t size, const uint8_t* data, uint32_t n);
// A manifest's description, for the page, into out (room bytes, cut): its spaces and line breaks one space each, what the
// font lacks left out; "" when it has none.
static const uint32_t about_bytes = 256; // (Open-XY's site takes 160 characters)
void about(const char* text, uint32_t n, char* out, uint32_t room);
// settings.json's text (n 0: missing). Switches not made in it yet stay, but in a newer one. settings_unread: it can't be
// read (every switch goes).
void read_settings(Table& t, const char* text, uint32_t n);
void settings_unread(Table& t);
bool settings_whole(const char* text, uint32_t n); // settings to go by: neither missing nor damaged
// settings.json with every change in t made, a mod that the next boot deletes turned off (each changed row's f_sent set as it writes it): the new text's bytes in
// out, or 0 and why. A missing or damaged one starts afresh. Entries that only say off are left out when
// an Open-XY with limits would not read the text with them.
enum EditError : uint32_t { e_none = 0, e_newer, e_too_many, e_room };
uint32_t edit_settings(Table& t, const char* text, uint32_t n, char* out, uint32_t room, uint32_t& why);
void saved(Table& t); // the text edit_settings made is written
// The changes not saved yet put back (additions: only the mods turned on).
void put_back(Table& t, bool additions);
// The switches not made in settings.json yet as text, "+halo,-dust" (on, off), and the files to delete: how config.json
// has them. "!30badcafehalo": a digit (mark_on, m_was and m_failed), the file's print in 8 hex digits, the ID. The digit
// says how the mod is once its mark is taken away, also after a cut when settings.json has it off already.
// wire: that text as config.get says it (docs/protocol): "-halo,!+halo" for a mark, so that a computer that knows no mark
// sees a mod that the next boot turns off, and turns it on if it adds it. Into out (switches_bytes); its bytes, no NUL.
// switches: t's, into out, when that is sw_fit; sw_many: more than fit, and the marks alone would; sw_bad: not even those,
// or an ID can't be in the text. A mod without a file has none (its switch goes). switch_mods: the mods text names switched, any other as it is. own: config.json's text; else a
// computer's, which marks none, and whose switch keeps a file that was to be deleted.
static const uint32_t switches_bytes = 2048; // the text and its NUL
static const uint32_t mark_on = 4;
uint32_t wire(const char* text, uint32_t n, char* out);
enum Switches : uint32_t { sw_fit = 0, sw_many, sw_bad };
Switches switches(Table& t, char* out);
void switch_mods(Table& t, const char* text, bool own);
bool unsaved(const Table& t);
// The marks on files that were replaced since taken away. Whether there was one.
bool drop_marks(Table& t);
void file_gone(Row& r); // its file was deleted: nothing of the mod waits any more
uint32_t count(const Table& t); // the listed mods that the next boot leaves there
uint32_t count_on(const Table& t); // those of them that are on
bool takes(const Table& t, uint32_t more); // whether that Open-XY loads this many more than are on now
// status-audio.json (role 0) or status-gui.json (1); n 0: none. cut: text is the first part of a longer one, so the mods
// past it count as not named there. status_end after both: what was on.
void read_status(Table& t, uint32_t role, const char* text, uint32_t n, bool cut = false);
void status_end(Table& t);
bool wants_state(const Table& t); // a mod was skipped after a crash and only state.json says which file that was
void read_state(Table& t, const char* text, uint32_t n);
// A build tried once (xyf dev) runs on a set of its own in folder, the owner's kept in own_folder meanwhile, its
// own in test_folder before and after (usb_menu_test_mods.cpp).
static const char folder[] = "/yaffs2/open-xy", own_folder[] = "/yaffs2/xy-forever/open-xy-own",
                  test_folder[] = "/yaffs2/xy-forever/open-xy-test";
// The owner's state.json after that: own's text, with test's entry (test: state.json as the test left it) for each mod
// that own has no numbers for. One that holds a number of own's (the loader of the test had moved that) is left out, so
// the owner's loader gives that mod new ones. Bytes in out; 0: own stays as it is (nothing to add; either is damaged or
// newer; more than Open-XY reads, or than room). m 0: there was none.
uint32_t own_state(const char* test, uint32_t n, const char* own, uint32_t m, char* out, uint32_t room);
// Whether the text of logs/starting.json or logs/starting-gui.json (one for each processor; there, n 0: empty) keeps
// every mod off: two unfinished starts (held_starts; not always crashes: one switched off within some 3 s counts), or a
// record that can't be read (held_marker); a newer Open-XY's is not judged. crash.json's: two crashes in a row that
// Open-XY blames on no mod. Mods load again once the records that hold them are deleted.
Held starts_held(const char* text, uint32_t n);
Held crashes_held(const char* text, uint32_t n);
const char* held_line(const Table& t);
static const char too_many_line[] = "Too many mods on for this Open-XY: none loads.";
// Whether nothing was switched or replaced since the last start: what a reason that depends on the other mods needs.
bool unchanged(const Table& t);
// What to say of mod i: its file's own problem, or, for one that is on, that mods are held or why it did not load at the last start; 0:
// nothing. out: room for a text with a name in it.
static const uint32_t problem_bytes = 72;
const char* problem(const Table& t, uint32_t i, bool unchanged, char* out);
// The listed files' rows by name (A to Z, capitals aside; of one name, by ID), those without a kind (files that can't be
// read) last, into order and files; then list and shown, as show does with nothing fresh.
void sort(Table& t);
// The rows filter lists, into list and shown. fresh: filter_on and filter_off list what is on or off now; else
// what they listed stays too.
void show(Table& t, uint32_t filter, bool fresh);
bool lists(const Row& r, uint32_t filter); // whether filter lists r
}}
#endif
