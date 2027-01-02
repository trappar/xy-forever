// The USB service's calls for the menu, the boot and the other modules (usb_menu.hpp includes it): the device and
// the simulator only. Defined by the service's units (target/menu/usb_menu_*.cpp).
#ifndef XYF_USB_MENU_SERVICE_HPP
#define XYF_USB_MENU_SERVICE_HPP
#include "menu/usb_menu.hpp"
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
#include "ui/ble_sender.hpp"
#endif
namespace xy_forever { namespace mods_io {
struct Buffers;
}}
namespace xy_forever { namespace usb_menu {
#if defined(__bfin__) || defined(XYF_SIM)
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
const char* bluetooth_check(bool confirm); // the simulator's owner model
#endif
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
// The sender's pages (ui/ble_sender.hpp). bluetooth_ask, for the first page of a start that shows the chip's version:
// looks for the files and asks the chip once (chip()), without a file only if always. False: something else works now,
// call again. True: done, also when there was nothing to ask for. bluetooth_sender: a look at target, then with confirm
// one attempt to install it.
bool bluetooth_ask(bool always);
void bluetooth_turn(); // idle: the file from the stock updater's folder (usb_menu_bluetooth_sender.ipp)
// Whether an uninstall may begin: s_ok, s_refused, or s_busy to ask again. running: its check works, so no question now.
uint32_t bluetooth_uninstall(bool running);
xyf::ble_sender::Said bluetooth_sender(xyf_core::ble::App target, bool confirm, bool& verify);
void bluetooth_ran(); // it ended: what the host asked meanwhile is refused
#endif
uint32_t presence(); // 0 none, 1 stock USB running, 3 after an XY Forever REBOOT
// Role 0: set the library default to the entry whose id hashes to hash (the
// only write; xyf::state_write + cold_storage write_state_slot). Records
// result.a_state_write. Uses the file server's read-only mount (one per boot).
void a_set_default(cold_storage::Stock121ReadOnlySession& storage, const xyf::library::Library& library, uint32_t hash);
// Dry-run boot (product build): CONTINUE with payload u32 1. b tells
// a (dry_run_item); both run the whole file/library boot (scan, transfer,
// admit, commit, hand-off copy) and then, instead of starting the OS, b saves
// its file_boot result at dry_run_area {magic, bytes, block} and both reset;
// b's reboot marker brings the service back and STATUS returns the block.
// No OS runs and nothing is written to storage.
static const uint32_t dry_run_item = 9, dry_run_area = 0x8bffe000u, dry_run_magic = 0x59524458u; // "XDRY"
static const uint32_t dry_run_max_bytes = 0x800u;
bool dry_run_requested();
void a_dry_run(); // role 0: b sent dry_run_item
// Saves block (b only), sets b's reboot marker, resets. Never returns.
void dry_run_finish(const void* block, uint32_t bytes);
// b: the menu has USB (menu_start_usb); menu_release() stops USB before any boot.
bool menu_requested();
void menu_release();
// b: progress lines on the service screen (drawn only if a host said HELLO this boot).
void progress(const char* a, const char* b);
void stack_watch(uint32_t painted_begin); // b's painted stack floor; STATUS reports stack_used live
// b: one link session; the menu is home and answers every USB command.
void rpc_reset(uint32_t item);
bool home_active();
bool home_begin();
// what home_begin found, for the menu log: the reboot marker's reason in words (0: no marker).
const char* home_why();
void home_start();
// b, right before a file boot starts the OS (image: its LDR, bytes long, at the RAM-boot source). dev
// (xyf_boot::choose_dev): the marker as "menu" (marker_reboot | marker_menu, 0 crash restarts), so the OS's own restart
// (its reboot SysEx, `xyf menu`) opens the menu again. Otherwise "OS started" (marker_os) when the image holds a
// known greet site, else cleared. A power-off clears SDRAM: a plain power-on is unchanged.
void home_os_start(bool dev, const uint8_t* image, uint32_t bytes);
// the greet flag's address when the image holds a known greet site with the flag 0 at load, else 0.
uint32_t greet_flag(const uint8_t* image, uint32_t bytes);
uint32_t home_pump();
// the menu loop's pause after a pass (us): 5 ms, shorter while MTP traffic is active; 0 while a job works.
uint32_t menu_pause_us();
#if defined(XYF_FRAME_LOG)
// the menu log's clock (ms since this boot's service began), for key_ui's frame log (measuring builds).
uint32_t clock_ms();
#endif
// A valid request (any but battery.get, hello and diag.status too) came within host_activity_ms: the screen saver counts
// it as activity (key_ui), so it never spends the menu loop's time on frames while a host talks to the device.
bool host_requested();
// Nothing uses USB, so it may go for a moment (battery.hpp's 0x96): no transfer, install, job, boot, open or closing
// write window, save waiting or question on screen, and for host_quiet_ms no MTP command and no serial request but
// those the website repeats by itself while it only shows the device (battery.get, config.get, settings.get).
static const uint32_t host_quiet_ms = 10000;
bool usb_quiet();
// b: the menu has USB on. A lost link then keeps the menu: USB still answers (commands
// that need a get link) until a power cycle; b never resets itself on it.
bool home_usb();
// b: what the menu shows of the host (key_ui draw_screen). host_seen: a valid frame arrived within
// host_seen_ms (the USB mark: steady under scripts/device/keepalive.sh, one status call about every 2.5 s, and out
// within 5 s of the host's last frame). host_activity: while a job started over USB runs ("USB: building
// Open-XY", "USB: changing content"), or within host_activity_ms of a request that changes something
// ("USB: installing XY Forever", "USB: setting the startup firmware", ...; never a file write), that line; else
// null. After a good install its line stays until the restart, another change or host_seen_ms without the host.
// First of all, while replies cannot be written (Result reply_out_ms): "USB: replies are not getting out. Reconnect the cable.", so a USB link that stopped answering while the menu runs is never silent.
// version_label: "v" and the release version HELLO reports (XYF_VERSION), the home page's corner.
// image_label: "image " and the image HELLO reports (8 hex digits; "..." until known; "unknown"); another
// pointer once the hash settles (image_step, about 0.5 s after the menu starts), so a drawn About page can tell.
// host_greeted: a client said hello since this start (a cable alone, or a damaged frame, does not count).
bool host_greeted();
static const uint32_t host_seen_ms = 5000, host_activity_ms = 2000;
bool host_seen();
#if defined(XYF_MTP_USB)
// The screen's MTP mark: the composite is up and a transfer runs, or an MTP command arrived or an operation ended within
// mtp_seen_ms (5 s).
bool mtp_seen();
#endif
// the marks the screen shows: bit 0 host_seen (USB), bit 1 mtp_seen (MTP; 0 without the composite), bit 2 the USB
// mark hollow, bit 3 the MTP mark hollow while a transfer runs (the same pulse rule) (usb_pulse.hpp: it turns while
// a host's write advances, and stays hollow when one is stuck).
uint32_t host_marks();
static const uint32_t idle_pause_us = 5000; // menu_pause_us when nothing runs
bool files_moving(); // a computer sends or reads files now, over serial or MTP (what moves on the screen waits)
// from the boot's key to the OS start, nothing new over USB. boot_claim: the menu left for a boot (on), or opened
// again (off: a choice that could not boot); boot_running: that, or a plan that ends in a boot runs (mods_io booting).
// Meanwhile every serial request answers booting (busy before) but those that read RAM only, from a computer
// already trusted (a host that started the boot follows it: status, job.status, menu.converge's report, the menu log,
// the screen; a key for STOP), and every MTP operation but GetDeviceInfo answers Device_Busy, an open session ending
// (the responder's refuse).
// The boot itself waits for a transfer already running (menu_busy, page_busy), so the plan and a host never write
// at once. The progress screen draws no USB mark.
void boot_claim(bool on);
bool boot_running();
const char* host_activity();
bool host_alarm(const char* activity); // that line is one not to miss: before everything else on every page
// b: what the menu's first screen says of this start, once (key_ui: home's line), or null. passes: only for
// information (menu.hpp pass_line). install_note: an install or uninstall just failed, the version before intact (once).
const char* start_note(bool& passes);
const char* install_note();
const char* version_label();
const char* image_label();
// b: the menu's state (mods_io.cpp). job_view: the running or last job as job.status sees it (state 0 none,
// 1 running, 2 ended; a content switch, the config job, an adoption, a workspace swap, the uninstall). page_serving: is A
// XY Forever's file engine (s_ok, else s_link; one request). page_mount: B's op-8 state, for the menu's reads.
// page_busy: a job owns the slot or its write window is closing: the menu sends no storage request then (no request;
// A's handles are gone after the window). It only asks (the menu polls it every frame); page_claim asks as work
// about to use storage does, and first stops the idle blob collector.
struct JobView {
    uint32_t state, id, phase, done, total, error, status;
};
void job_view(JobView& view);
// the boot plan is unfinished (converge.hpp plan_running_text in the fingerprint's place; one read).
bool plan_running();
uint32_t page_serving();
volatile uint32_t& page_mount();
bool page_busy();
bool page_claim();
// page_held: the Sound packs page's own change is out on A (content_holds): A serves XY Forever, and answers another
// request only once that change is done, maybe after a claim's bound. Work saved later needs no answer from A then.
bool page_held();
// page_busy only for work that ends by itself, which a boot can wait for: a record write (the config job: a
// setting or a pack saved at its quiet moment) or a write window closing. A build, a content switch, an adoption, an
// import, a host's transfer: not.
bool page_finishing();
// One turn of scratch for the menu's record reader (config.json), after page_busy() clears.
void* mods_metadata_work();
mods_io::Buffers& init_mods_buffers();
static const uint32_t mods_metadata_bytes = 0x10000u;
// No whole version is left on the flash (an install or uninstall that replaced it did not check): no restart and no OS
// start until one checks. 0: one is there; else the status that says which to repeat, and its line, which every page
// shows before any other (host_activity).
uint32_t must_repeat();
const char* again_text(bool titled = false); // titled: beside "uninstall failed", which it then leaves out
// What helps once the menu is gone (a crash, a fault): power off and on, or with no whole version left the bootloader's
// own recovery.
const char* power_cycle_text();
// the menu's Continue, Discard, Boot once and Set default while a job owns the write
// window: this line instead of the action (null: none runs; injected keys see it too).
inline const char* menu_busy() {
    return must_repeat() ? again_text() : page_claim() ? "Busy: another change is running." : nullptr;
}
// b: the content switch (content_job.hpp), a job of B's menu loop. content_line: the menu's status line
// while a switch runs and once it ended; 0 when unchanged (kind: line_progress while it runs, line_stays its end: blank
// after a success, the menu showing the result itself, else a failure, or an offer). content_offer: that line offers to undo a change whose
// source is missing (the journal's previous entry); content_undo: the menu's PLAY on the first row then, the
// switch back to it, the default written when it succeeds (the status line: started, or why not; 0: no offer).
// the menu's log (menu_log.hpp; usb_menu_menu_log.cpp), readable live (diag.menu_log) and durable in
// /yaffs2/xy-forever/log/menu.txt. menu_log_begin: this boot's lines start (role1_menu_boot, before its decision's
// line). menu_log_event: a line (the boot decision, a job, a restart). menu_log_shown: a line the screen shows, at most
// once per text and 30 s (the first part is the text; digits do not count). menu_log_leave: before a boot into a
// firmware (its RAM is lost), its line, then the file written and A's window closed (bounded; best effort).
// menu_log_waited: a wait that took over where::long_ms, with its code (key_ui_where.ipp).
// menu_log_restart: before a restart into the menu, its line only: the RAM log survives the reset (SDRAM) and the next
// boot carries it on (menu_log_begin), so a restart adds no storage write.
void menu_log_begin();
void menu_log_event(const char* a, const char* b, const char* c, const char* d);
void menu_log_event(const char* a, const char* b, const char* c);
void menu_log_event(const char* a, const char* b = "");
void menu_log_shown(const char* a, const char* b = "", const char* c = "", const char* d = "");
void menu_log_waited(uint32_t code, uint32_t ms);
void menu_log_leave(const char* a, const char* b = "");
void menu_log_restart(const char* a, const char* b = "");
// The boot plan's write window: kept open from one job to the next (window_keep, every pass), then closed
// (window_release; page_busy until A answered).
void window_keep();
bool window_held();
void window_release();
enum LineKind : uint32_t { line_progress = 0, line_stays };
const char* content_line(uint32_t& kind);
bool content_offer();
const char* content_undo();
// b: the save sequence's storage steps (mods_io; config.hpp). content_switch: the switch to
// library entry id as a job, without writing the default (status as content_undo's start: s_ok started,
// s_busy, s_link, s_bad_request). config_store: the config job (job_view: phase 0 running, 8 done, 9 failed;
// error as a switch's): the record written (replaced by renames), A's window closed, then the default set to
// default_id unless it is that already ("" or 0: not changed).
uint32_t content_switch(const char* id);
uint32_t factory_adopt();
uint32_t check_recovery();
// content_switch whose journal ends when it succeeds, with no default written: the switch before a boot once of
// id, and the switch back to the default when no setup is saved (nothing writes a record to end it).
uint32_t content_switch_once(const char* id);
// A content journal is open (job.json: a switch to finish or undo) or not read yet: a boot once waits for the menu's own
// replay (or its Continue) first.
bool content_unfinished();
// library entry id from the stock updater's own os.ldr (usb_menu_adopt.cpp; mode adopt_default: it is there,
// only the default), then id as the default; a job (job_view; error as a switch's; status as content_switch's start).
// mode adopt_content: OS 1.2.1 entry id's content set (firmware.version, content.sha256) from the live
// /yaffs2/content/ as found (its official paths, whatever their bytes; an op1_factory.json Open-XY added to put
// back, else as found); the default unchanged; nothing removed. Errors (status s_refused): e_info (9) id is not an
// OS 1.2.1 entry, e_content (15) the content is not in the official state (another firmware's content installed or a switch
// unfinished). Done at once when the entry has its content.sha256.
// mode adopt_previous: library entry id ("previous") from /yaffs2/previous-os.ldr, the os.ldr the device ran
// before XY Forever (the install page moved it there), with the files of /yaffs2/content/ that are not official
// content and op1_factory.json as its own content (files.sha256's content/ lines), then id as the default. error 4: no
// such file, 9: the stock 1.2.1 image or an XY Forever image (no entry), else as the adoption's.
// mode adopt_found: the first start's content: adopt_content's set for the OS 1.2.1 entry (when there is one), and
// when the previous entry is there, its content as installed: content-official/ (the set, the official op1_factory.json
// put back or as found), content-state.json installed for it; xy-forever/found.json (whether the set differs from official).
// adopt_uninstall_tidy: check the original or restored 1.2.1 set and remove Open-XY's leftovers before uninstall.
// Refuse missing official paths or a catalog that cannot be put back. Writes no note.
// mode adopt_upgrade: library entry id ("upgrade") from upgrade/'s os.ldr when it is not stock 1.2.1 (copied, upgrade/
// left as it is): "OP-XY <version>" from upgrade/'s os.version, else "Official firmware"; no content set (as any base but
// OS 1.2.1); never the default. error 4: no such file, 9: stock 1.2.1 or an XY Forever image (no entry), else as the
// adoption's.
enum AdoptMode : uint32_t {
    adopt_default = 0,
    adopt_copy = 1,
    adopt_content = 2,
    adopt_previous = 3,
    adopt_uninstall_tidy = 4,
    adopt_found = 5,
    adopt_upgrade = 6
};
uint32_t adopt_start(const char* id, uint32_t mode);
// STOP while adopt_content reads the content (nothing written yet): it ends now, error 19 (status s_cancelled);
// s_state past the reading (its writes go on to their end); s_not_found: no content set runs.
uint32_t adopt_stop();
// can base id have its content set? s_ok: it has one, or the live content looks official (the official state,
// the 1.2.1 catalog) so adopt_content can make it; s_refused with why (a sentence); else the status (busy, link,
// storage). Reads only.
uint32_t content_set_check(const char* id, const char*& why);
// XY Forever's official copy (content-official/op1_factory.json) is missing and the content state is official,
// so adopt_content saves it from the stock set (when the live catalog is its list's). Reads only; false when unsure.
bool official_copy_due();
// The save-time log (save_log.hpp). save_log_begin: the Save key (the times start; the switch and the record add
// theirs; the record's job writes the line); save_log_lap: the part from now (xyf::save_log::Part); save_log_drop: the
// Save failed (no line).
void save_log_begin();
void save_log_lap(uint32_t part);
void save_log_drop();
uint32_t config_store(const char* text, uint32_t length, const char* default_id);
// the fingerprint (converge.hpp mark_path) replaced as config.json is, by the config job (no default change).
uint32_t mark_store(const char* text, uint32_t length);
// /yaffs2/firmware.version (converge.hpp os_version). os_version_due: it says another version than text (false too when
// A does not answer). os_version_store: replaced as the fingerprint is.
bool os_version_due(const char* text);
uint32_t os_version_store(const char* text);
// the first start's setup record (converge.hpp setup_path): "state=running", or with done "state=done",
// replaced as config.json is (the config job, no default change; status as config_store).
uint32_t setup_store(bool done);
// per-firmware workspace swapping (usb_menu_workspace.cpp). workspace_swap starts the swap job for target;
// workspace_needs_swap checks if workspaces is enabled and workspace-state.json does not match id.
uint32_t workspace_swap(const char* target);
bool workspace_needs_swap(const char* id);
// the mods of a build tried once (usb_menu_test_mods.cpp). test_mods_in: they are in the place of the owner's.
// test_mods_swap starts the job that puts the owner's back, then with test the test's in; not_found: nothing to do.
bool test_mods_in();
uint32_t test_mods_swap(bool test);
// the boot plan (xyf_mods_io's converge sequence). plan_progress: its step (1-based) of steps and the step's
// label, which every job.status reply carries (0, 0, "": no plan runs). The pack steps (pack_plan.hpp;
// usb_menu_pack_plan.cpp): pack_scan reads the packs on the device into a (s_ok, or the failed request's status;
// s_busy until it is read, a step a call: call again with the same a; pack_scan_now: all of it at once);
// pack_job_start starts one step (op of pack p; link: an import then links it): s_ok, s_busy (ask again) or why not;
// pack_job_view follows it (state 1 running, 2 ended; error 0 or a switch's e_content with status its cause; done,
// total: the import's files; folder: the pack's folder, an import's once it is published).
void plan_progress(uint32_t step, uint32_t steps, const char* label);
struct PackJobView {
    uint32_t state, id, error, status, done, total, members; // members: an import's, extracted this run
    const char* folder;
};
// pack p's name as the Sound packs page shows it into out (room bytes): an imported pack's manifest name, a .tfw's
// from its kept peek (inbox-packs.json). False: not known (out "").
bool pack_title(const xyf::packs::Pack& p, char* out, uint32_t room);
// a .tfw pack's size in bytes (its import's expected time), 0 when not known (or not a .tfw).
uint32_t pack_bytes(const xyf::packs::Pack& p);
// an imported pack's files (its record's "files": deleting it or turning it on or off), 0 when not known.
uint32_t pack_files(const xyf::packs::Pack& p);
uint32_t pack_scan(xyf::packs::Actual& a);
uint32_t pack_scan_now(xyf::packs::Actual& a);
// Whether pack id's records are there (asked when its folder is gone: its delete was cut or failed and is not over).
bool pack_records_left(const char* id);
// Whether tmp/ holds an import that a STOP or a cut left to be resumed.
bool import_paused();
// A deleted pack's cleanup left to the idle menu (usb_menu_job_slot.cpp). cleanup_defers: a delete may leave it (enough
// space stays free); cleanup_pending: some is left and a plan's collect (its link set) can do it now; cleanup_asked
// (take: once): the free space got low meanwhile. input_seen: a key or a knob, which goes before it.
bool cleanup_defers();
bool cleanup_pending();
bool cleanup_asked(bool take);
void input_seen();
// Whether a write is still closing, after which the menu lists the library again.
bool library_settling();
uint32_t pack_job_start(uint32_t op, const xyf::packs::Pack& p, uint32_t link);
void pack_job_view(PackJobView& v);
// a firmware .tfw the plan refused, out of the queue: inbox/NAME.tfw.failed. s_ok, s_busy (ask again) or why not.
uint32_t firmware_set_aside(const char* name);
// STOP in a pack step: an import pauses (what is extracted stays, the next import of it resumes), a delete's
// tree removal or a collection ends now (the step's status s_cancelled): s_ok. s_state: a one-request step, which ends
// at its next pass; s_not_found: no step runs.
uint32_t pack_job_stop();
// the Sound packs page's reading (usb_menu_pack_list.cpp), off the page too: the packs on the device (0 until read;
// names: each one's name as the page shows it, by its index) and why the next boot's imports do not fit (0: they fit,
// or the sizes are not known yet).
const xyf::packs::Actual* content_packs(const char* const*& names);
bool content_reading(); // not read yet, nor failed (content_packs is 0 for both)
const char* disk_refusal(bool now = false); // (0 too while a deleted pack's cleanup is due, but for now: disk_short)
bool disk_short(); // they do not fit in the space free now, read anew
// Library entry id's os.ldr read once, to its end, against its manifest.json's CRC-32, as its start does: s_ok the same;
// s_busy: ask again.
uint32_t image_check(const char* id);
// The packs read again at the next chance (a host's config.set save may name a .tfw it put in the inbox after
// the last reading; its change and Home's pending state follow once read).
void content_stale();
bool content_unread(); // asked and not read yet
// A file put in the inbox (an MTP copy, a streamed write; path: its full path): a delete mark on its name goes (the
// new copy is not the one marked).
void inbox_put(const char* path);
void inbox_put_name(const char* name); // (its name in the inbox)
// settings.json (settings.hpp). settings_load: once A serves, one bounded read (settings.json, else
// settings.json.old; absent: the defaults, unreadable: xs::unreadable); true when done (call each menu pass until then).
// settings: the record (the defaults until loaded). settings_store: the record replaced as config.json is (the
// config job with settings' paths, no default change; status as config_store).
bool settings_load();
xyf::settings::Record& settings();
uint32_t settings_store();
// settings_set, a value's knob on the Settings pages: B's copy takes value at once, or the line why not
// (0: done; still reading, a newer record: never changed). Settings.set calls it too
// (usb_menu_settings.cpp).
// settings_view, each menu pass: settings_load, the settings' values into the menu state; a change's write of the
// whole record (settings_store) at a quiet moment, settings.hpp quiet_ms after the last change (quick changes:
// one write), or the pass after the pages are left; the line about its end in line (0: none). True: draw again. A
// failed write is tried again on the next change, or on leaving. A power cut before the write loses only that change.
// serial_off, mtp_off: USB mode as set (the composite always carries both): "mtp" turns serial off (every
// request but hello answers serial_off; hello serial=off), "serial" turns MTP off.
const char* settings_set(uint32_t row, uint32_t value);
// the Uninstall page's confirmed hold (menu_uninstall: the line, the same job as boot.uninstall_start); while that
// job runs or its end shows, uninstall_key takes every key (m1, PLAY or STOP dismisses the end) and uninstall_message is the
// line on screen (0: none).
const char* menu_uninstall();
// Looks what can be restored when the page opens. Values as in State::uninstall_os.
uint32_t uninstall_check(bool shown);
const char* uninstall_check_note(); // why the uninstall came back to the page (0: it did not)
// Why that check failed and what to do next (0: it did not; next 0: the line every page has, again_text).
const char* uninstall_check_end(const char*& next);
bool uninstall_key(uint32_t key, bool pressed);
const char* uninstall_message();
// the failed uninstall's screen (or one that left files after the OS was installed); next 0: as above. False: none.
bool uninstall_end(const char*& title, const char*& end, const char*& next);
// the uninstall's progress screen while it runs (its end: uninstall_message alone): its stage (1-based, in
// step_times.hpp uninstall_ms's order; 0: none runs) and how far that is, done of total (0: not known yet) in unit:
// 2 bytes, 1 files (a content switch's, XY Forever's files removed), 0 a moment with no count to show.
uint32_t uninstall_progress(uint32_t& done, uint32_t& total, uint32_t& unit);
bool settings_view(xyf::menu::State& state, const char*& line);
// a change not saved yet, its write still waiting for its quiet moment: a boot asks for it now (settings_now: the
// next menu pass starts it, as when the page is left) and waits for it (page_finishing), so it is part of that boot.
bool settings_waiting();
void settings_now();
// The same before a restart, which leaves no pass for it: written before this returns, config.json's change too
// (mods_io.hpp unsaved). One whose write fails is lost; the restart goes on.
void settings_flush();
// The Mods page (usb_menu_open_xy.cpp): Open-XY's mods as read (0 until then); mod_undo: row's on/off as an undo puts it,
// saved as a turn of its knob (0, or why not); mod_keep: its file is not deleted (switched: nor is a switch made that waited beside it);
// mods_switch: a computer's (config.set), s_busy until they are read, or s_refused and why.
const xyf::open_xy::Table* open_xy_mods();
const char* mod_undo(uint32_t row, bool on);
const char* mod_keep(uint32_t row, bool switched);
uint32_t mods_switch(const char* switches, const char*& reason);
// The boot plan's part of the saved switches (mods_io mod_switches). mods_plan: how many mods it has to change, how many
// of them it deletes, their files and
// settings.json read for that (s_busy: call again). mods_store: settings.json with them, its write begun (the config
// job; then mods_stored); once it has them the files to delete go, one a call (s_busy: call again; mods_marked: any are
// left); s_not_found: nothing is left to do, or (why) files that can't be deleted, still marked; s_too_large and why: more mods on than
// Open-XY reads (those to turn on are dropped).
uint32_t mods_plan(uint32_t& count, uint32_t& deletes);
uint32_t mods_store(const char*& why);
void mods_stored();
bool mods_marked();
bool mods_kept(); // any that could not be deleted
// the setup ended (mods_io setup_ended): its record "done" (setup_store) once no job runs. Until then the menu
// opens at every start and the setup runs again. No question: power-on stays as settings.json says (absent:
// PLAY held for the menu).
void setup_end();
bool setup_ending(); // that record is not seen written yet
bool serial_off();
bool mtp_off();
// A key event (key_ui on_key; injected: the host's KEY command). While the trust question is open it takes every key
// (true: not for the menu); only a real PLAY / STOP answers it (settings.hpp gate_key).
bool confirm_key(uint32_t key, uint32_t pressed, bool injected);
// (usb_menu_entry.cpp): the device asks "Let this computer control your OP-XY?" (key_ui draws it in
// place of the page). confirm_on: Ask before USB control as settings.json holds it (settings_load first; 1 until it
// is read): HELLO confirm=. trust_word: HELLO trust= (none, asking, allowed, refused).
bool trust_prompt();
// Every key is taken from its request on, but none answers until its picture was on the display for a while (settings.hpp
// Gate). unseen: no picture of it was sent yet; sent: key_ui started sending one. While it waits, each key poll asks
// settled before (sending: a picture is on its way) and, if so, says asks after: the next poll's keys count.
bool question_unseen();
void question_sent();
bool question_waits();
bool question_settled(bool sending);
void question_asks();
// The USB bus resets so far (0 on the stock serial fallback, which tells none): a new count is a new connection.
uint32_t usb_resets();
uint32_t confirm_on();
const char* trust_word();
// the menu starts USB itself.
void menu_start_usb();
// 097: why menu_start_usb left USB off (stock code check failed), or 0.
const char* usb_notice();
// Both roles: stock processor reset (RCU), never returns.
void reset_self();
#endif
}}
#endif
