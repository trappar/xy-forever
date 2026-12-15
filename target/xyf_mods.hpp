#ifndef XYF_MODS_HPP
#define XYF_MODS_HPP
#include <stdint.h>
// The Mods page (processor B's menu): the machines and extensions of the newest complete
// mod package generation on the device (docs/storage/mods.md, "Mod packages"), kind . mod . on/off (#187), the
// memory the choice needs against the mods region in the header, and the line saying why the choice cannot be built:
// the toggles are a pending copy of the saved configuration (xyf_config.hpp), saved and built when you
// boot (xyf_mods_io's converge sequence, #197, shown on the progress screen: Progress, draw_progress).
// This part is pure (host-tested, previewed): the page model, its keys, the package texts it reads,
// the memory estimate, the job request and the result line. Reading the packages and running the job
// is xyf_mods_io (processor B only); drawing is xyf_mods_view. No stock calls, no division, no BSS.
namespace xyf { namespace mods {
// Open-XY v0.0.8's site: 111 machines and 8 extensions the OP-XY can link, 53 services (the base's services.txt rows).
// rows, sorted and list hold package indexes in uint8_t: max_packages stays at most 256.
static const uint32_t max_packages = 128, pool_bytes = 4096, max_services = 64, name_chars = 22;
static const uint32_t max_machines = 64, max_extensions = 8;    // mods.apply's bounds (usb_service)
// Page::selected: no row (nothing listed). #187: the page is kind . mod . on/off; the filter is the kind column.
static const uint32_t no_row = 0xffffu;
static const uint32_t missing_ids_taken = 5;                    // start_refused: usb_service mods_ids_taken
enum Kind : uint8_t { kind_synth, kind_drum, kind_sample, kind_effect, kind_player, kind_extension, kind_other };
// Page::filter (the kind column's row): filter_all, 1 + a Kind (that kind only), or filter_on (what was on when it was
// chosen). facts: a mod's own page's rows (on/off, RAM, runs on, version, by).
static const uint32_t filter_all = 0, filter_on = uint32_t(kind_other) + 1, facts = 5;
enum Flag : uint8_t { flag_on = 1, flag_read = 2, flag_saved = 4, flag_listed = 8, flag_changes = 16 };
// saved: on in the saved configuration; listed: the filter shows it; changes (#293): the changes list has its row (the
// next boot turns it on or off: the row is marked)
struct Package {
    uint16_t id, name;              // pool offsets: folder name (an extension's id without "ext-"), info name=
    uint8_t kind, flags;
    uint16_t order;                 // info order= (collection order)
    uint32_t services[2];           // bit i of word i / 32: the base's service i (info services=)
    uint32_t bytes;                 // code + data + state + 8 per object (alignment allowance)
    // #292, its page: version=, the author (by: source='s repository owner, as `<host>/<owner>/<repo>@<commit>`), and
    // the profile it runs on when it names one other than the base's (0: the base's, Page::profile). Pool offsets.
    uint16_t version, author, runs;
};
enum class View : uint32_t { reading, list };
// What the I/O part should do next (set by keys, taken by xyf_mods_io).
enum Request : uint32_t { request_none = 0, request_build, request_build_unverified, request_cancel };
// The result line's kind.
enum Line : uint32_t { line_none = 0, line_info, line_error, line_done };
struct Page {
    View view;
    uint32_t count; // packages listed (some may not be read yet)
    uint32_t shown; // packages read and shown (rows)
    uint32_t selected; // a package index (a listed one), or no_row
    uint32_t request;
    bool shift;
    char profile[32], generation[32];
    // #292: the base's needs_os= (the stock os.ldr SHA-256 it is built on; "" unknown), and whether the current base
    // (the saved one, xyf_mods_io) is another firmware: then no package runs here (set_base_other).
    char needs_os[65];
    bool base_other;
    // #187: kind_page: a kind's own page (mod . on/off; knob 1's push on the kind column). detail: the selected
    // package's own page (its facts, fact the selected one; a push on the mod column). m1 goes back a page.
    // safe: safe mode is saved (xyf_mods_io menu_state): the header says so in place of the RAM budget.
    bool kind_page, detail, safe;
    uint32_t fact;
    // limit: the mods region of the standard layout (base info module_bytes); expanded_limit, the 4 MiB
    // layout's (module_bytes + module_base - expanded_module_base; 0: the base offers none). memory_limit() is
    // the one in use.
    uint32_t limit, expanded_limit, base_bytes, service_count;
    uint32_t service_bytes[max_services];
    uint16_t service_names[max_services];
    Package packages[max_packages];
    uint8_t rows[max_packages]; // build order (requests, saves): machines by order, then extensions by order
    // The display: sorted = every shown package by kind (Kind order), then name (case-insensitive), then
    // folder; list = the rows the filter shows (listed of them), in that order.
    uint8_t sorted[max_packages], list[max_packages];
    uint32_t filter, listed;
    char pool[pool_bytes];
    uint32_t pool_used;
    Line line;
    char text[80]; // the reading or result line
    // unknown_ok: SHIFT + m1 (SHIFT + STOP before #187) allowed an unknown base;
    // saved_missing: saved mods this package set does not list (xyf_mods_io; the selection then differs).
    uint32_t saved_missing;
    bool unknown_ok;
    // Mod memory (the Settings page): expanded, the pending choice (the 4 MiB layout); expanded_saved, the
    // saved configuration's (config.json memory=). Both outlive reset(): the choice is made before the list is read.
    bool expanded, expanded_saved;
};
// The progress screen (#197): the converge sequence's (xyf_mods_io), shown by key_ui from the home menu in place of
// any page (draw_progress). save = save_on | save_build (it builds; 0: a build alone, the previews' "Step n of 8"),
// save_stage: 0 the build, 1 installing content, 2 saving. The job: phase 0..10 as mod_job::Phase, done of total in
// that phase; job_commit: 1 while B commits the result into the library (phase finish, done of 3; it cannot be
// cancelled). The bar: 0..bar_full, never lower than before; the current step (stage << 16 | done) and when it
// began (ms since the sequence started). cancel: STOP asked the build to stop; note: why STOP did nothing.
struct Progress {
    uint32_t job, job_phase, job_done, job_total, job_commit;
    uint32_t bar, bar_step, bar_since;
    uint32_t save, save_stage, cancel;
    uint32_t reading; // #183: the base's content read (job_done of job_total bytes): its own bar
    // #375: a boot plan's pack step has the screen (its label the title): step_now of steps (0: none), its own bar:
    // its done of total (#413: an import's files, as counted). #418: counted, the step has a count ("0 of ..." until its
    // total is known); else a moment between counts (the sequence's check, the uninstall's): no count, the bar holds
    uint32_t step_now, steps, counted;
    const char*
        title; // what runs now: the plan's step ("Building mods", a pack's), else the sequence's ("Saving changes")
    // #187: the sequence ("Applying changes", "First start"), its plan's step plan_now of plan_steps (0: no plan), and
    // the ms progress() last had: the screen's motion (one step about every 200 ms)
    const char* head;
    uint32_t plan_now, plan_steps, ms;
    // #418: mb, the count in MiB (job_done of job_total bytes: one large file); fixed, a job that cannot stop (the
    // uninstall's): no "stop"; bar_of: the plan step the bar belongs to (a new step's bar starts at 0); passes, the
    // job's byte passes by phase (bit n: phase n; an OS adoption: its hash, copy and read back over the same file),
    // the step's bar shared among the ones still ahead when the step began (pass_from: the first one it saw)
    uint32_t mb, fixed, bar_of, passes, pass_from;
    // #418: the plan's steps by their expected time (xyf_step_times.hpp, ms): the steps before this one, this one's,
    // the whole plan's (0: every step an equal share)
    uint32_t plan_before, plan_weight, plan_total;
    char job_name[16];
    char note[64];
};
static const uint32_t save_on = 1, save_build = 2;
// Empty page, reading (keeps nothing but the memory choice: expanded, expanded_saved).
void reset(Page& page);
// One key event. Returns 0 nothing, 1 redraw, 2 leave the page (m1 on Mods itself).
// #187: knob n turns column n (menu::turn_key; a push: menu::key_knob1 + n - 1). Mods is kind . mod . on/off, a kind's
// page mod . on/off, a mod's page fact . value. A list's knob moves its selection (clamped) and its push goes into the
// selected row (a kind: its page; a mod: its page); the on/off knob sets it (clockwise on) and its push steps it (on a
// mod's page only while on/off is the selected fact). A package that is not available is never turned on (the line
// says why). m1 goes back; SHIFT + m3 turns every listed mod on, or off when all are on; SHIFT + m1 allows (or
// refuses again) an unknown base for the next save. -, +, PLAY and STOP do nothing.
enum Effect : uint32_t { effect_none = 0, effect_redraw, effect_leave };
Effect key(Page& page, uint32_t key, bool pressed);
// A key on the progress screen: only STOP acts (once), stopping the running step at once (#291), or, in a step that
// goes on to the end, saying so (stop_later). effect_redraw when it changed anything.
Effect progress_key(Progress& progress, uint32_t key, bool pressed);
// The selection's row in list (0 when nothing is listed).
uint32_t position(const Page& page);
// The filter. set_filter: list again (filter_on: what is on now; the selection stays when listed, else
// the first row); all_on: every listed row is on (false when none is listed); filter_name: "all", "synths", ...
// "on only".
void set_filter(Page& page, uint32_t filter);
bool all_on(const Page& page);
const char* filter_name(uint32_t filter);
// Pool helpers.
const char* text_at(const Page& page, uint16_t offset);
// #292: whether a package runs on the current base (#188's rule: the base the add-on was made for is the current one):
// not when the base is another firmware (base_other) or its own profile= names another profile. runs_on: the profile
// it runs on (its own, else the base's). set_base_other: the current base's os.ldr SHA-256 (64 hex digits; "" unknown:
// no verdict) against needs_os: another one makes every package unavailable (one already on can still be turned off).
bool available(const Page& page, const Package& package);
const char* runs_on(const Page& page, const Package& package);
void set_base_other(Page& page, const char* sha256);
// The author of a source= (`https://github.com/<owner>/<repo>@<commit>`: owner; no slash: the text before '@') into
// out (room bytes, cut).
void author_of(const char* source, char* out, uint32_t room);
// A generation folder found: keeps the newest kit version (`<version>-<12 hex>`, dotted numbers
// compared as numbers). >0: a newer than b.
int compare_generation(const char* a, const char* b);
// A generation folder name mods.apply takes (1-31 of a-z 0-9 _ - ., a letter or digit first).
bool generation_token(const char* t);
// Package texts. The base's manifest.json (module_bytes, code/data/state, runtime_*) and services.txt
// (`name users=… code= data= state=`): false when a needed field is missing.
bool parse_base(Page& page, const char* text, uint32_t length);
bool parse_services(Page& page, const char* text, uint32_t length);
// A package folder of the generation (not base): adds it unread; the index, or -1 (not a package
// name, or the page is full).
int add_package(Page& page, const char* folder);
// Its manifest.json read (and its files.sha256 present): shown. False: malformed (stays hidden).
bool parse_package(Page& page, uint32_t index, const char* text, uint32_t length);
// The memory estimate for the current toggles: the base, runtime, every service a chosen package
// names and each chosen package's bytes. The linker's check (module_bytes) stays the authority.
// Shared, the services' part of it (a service is charged once, with the first mod that needs it);
// memory_limit, the region of the pending layout (limit, or expanded_limit when the choice is expanded).
uint32_t used(const Page& page);
uint32_t shared(const Page& page);
uint32_t memory_limit(const Page& page);
// Settings' Mod memory row (xyf_settings.hpp Memory): reading until the base is read (read: the reading is
// over), unavailable when the base offers no 4 MiB layout (unless the choice is expanded: it can go back), else the
// choice. flip_memory: PLAY on the row: the choice flipped (saved at once, built at boot), or why not (nothing changed).
uint32_t memory_row(const Page& page, bool read);
const char* flip_memory(Page& page, bool read);
uint32_t chosen(const Page& page, bool extensions);
// Why Build cannot start, or 0.
const char* build_refusal(const Page& page);
// The toggles differ from the saved configuration (flag_saved, saved_missing; or the memory choice).
bool changed(const Page& page);
// Why the toggles cannot be built (build_refusal when any mod is on), or 0. #197: they are saved all the same.
const char* save_refusal(const Page& page);
// mods.apply's request without its SHA-256: base NUL profile NUL generation NUL machines NUL
// extensions NUL name NUL u32 flags (bit 0 unverified, bit 1 expanded). The packages whose flags have which:
// flag_on (the toggles) or flag_saved (the saved selection, built). Bytes, 0 when it does not fit. The name
// is "Mods: <count>".
uint32_t request(const Page& page, const char* base, bool unverified, bool expanded, uint8_t which, char* name,
                 uint32_t name_capacity, uint8_t* out, uint32_t capacity);
// The result line of a start refusal (mods.apply status and missing input, or missing_ids_taken) or of an
// ended job (phase done 8, failed 9, cancelled 10; error and status as job.status; done: the job committed
// library entry name, its content not installed). out: page.text.
void start_refused(Page& page, uint32_t status, uint32_t missing);
// #291: STOP in the library commit, while the sequence installs content or while it saves (stage 1, 2): these go on
// to the plan's end (stopping there would leave a build the record does not name), then the menu, no boot. Said
// (progress.note, on the progress screen); progress.cancel set.
void stop_later(Progress& progress);
void job_ended(Page& page, const char* name, uint32_t phase, uint32_t error, uint32_t status, uint32_t debris);
void say(Page& page, Line line, const char* a, const char* b = "", const char* c = "");
void reading_line(Page& page, uint32_t at); // "Reading mod packages: <at> of <count>..."
// The running step's bar for the fields above at ms (since the sequence started; #418: each plan step its own bar, from
// 0, the screen puts it in the whole plan's: plan_bar). A build: stage i (0..7 the job's phases, 8 the library commit)
// fills its share by its own done of total, and within one step by the time it has taken against the stage's typical
// time (approaching, never reaching, the step's end). A count (files, bytes): exactly its done of total, as the screen
// shows it; a job of several passes over one file (passes): each pass its share of the step's bar. No count yet (its
// total not known, a moment between counts): the bar holds. Never moves back within a step (a total that grows, a
// later job in the same step: the bar holds until the count passes it). Returns progress.bar.
static const uint32_t bar_full = 1000000, bar_stages = 9;
uint32_t progress(Progress& progress, uint32_t ms);
// #418: how the running step's bar measures it: by its count (done of total: files, or bytes in MiB; the screen shows
// it and the bar follows it), else (a build) by the build's stages. #418: nothing by time: every step has a count.
enum Measure : uint32_t { measure_count = 1, measure_stages };
Measure measure(const Progress& progress);
// The bar of the whole plan (0..bar_full): the steps before the running one, then its own bar's share (#418: each
// step's share its expected time's, plan_weight of plan_total, when they are known).
uint32_t plan_bar(const Progress& progress);
// #418: every step of the plan done (its last step's work ended): the whole bar, kept until the next sequence.
void plan_complete(Progress& progress);
// Stage i's share of the bar (of bar_full) and its typical time on the device (ms): the one table.
uint32_t stage_share(uint32_t stage);
uint32_t stage_ms(uint32_t stage);
// Decimal text of v at out (no division); returns the digits written.
uint32_t decimal(char* out, uint32_t v);
const char* phase_text(uint32_t phase);
}}
#endif
