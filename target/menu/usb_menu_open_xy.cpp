// XY Forever USB service (usb_menu.hpp): the Mods page: Open-XY's mods read, those switched saved in its settings.json by the boot plan.
#include "menu/usb_menu_open_xy.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "content/open_xy_mods.hpp"
#include "ui/frame.hpp"
namespace xy_forever { namespace usb_menu {
// Read once in the background while home shows (a file's head a pass, so no key waits), and again after a write in
// /yaffs2/open-xy/ (file_client::mods_touched). The keys turn a mod in the table; the switches (the mods that differ from
// settings.json) are saved in config.json as a pack's on/off is (mods_io mod_switches_save), and the boot plan makes them
// (mods_plan, mods_store). settings.json (or, with it missing or damaged, the copy an interrupted send left) is read anew
// for that, so what a host changed meanwhile stays, and a switch it made itself is none any more. Of the rest only
// Open-XY's records that pause its mods are touched: m4's resume deletes them (resume_step). m2 marks a mod's file for
// deletion: that waits with the switches, and the plan deletes it once settings.json has the mod off (remove_next). The
// mod's options, and its number in state.json, stay.
namespace ox = xyf::open_xy;
namespace {
const char folder[] = "/yaffs2/open-xy/modules";
const char* const audio_path = "/yaffs2/open-xy/logs/status-audio.json";
const char* const gui_path = "/yaffs2/open-xy/logs/status-gui.json";
const char* const state_path = "/yaffs2/open-xy/state.json";
const char* const starting_path = "/yaffs2/open-xy/logs/starting.json"; // the audio processor's
const char* const starting_gui_path = "/yaffs2/open-xy/logs/starting-gui.json";
const char* const crash_path = "/yaffs2/open-xy/crash.json";
const char note_failed[] = "Can't save the change.";
const char note_kept[] = "Can't delete a mod: undo it on Review.";
const char note_many[] = "Too many mods on: turn others off first.";
// The memory (cold_layout.hpp): the table, the switches' text, a mod's description, then one text: a file as read, or for a
// save settings.json as it is in the first half and as it will be in the second.
const U32 switches_at = (sizeof(ox::Table) + 63u) & ~63u;
const U32 about_at = switches_at + ox::switches_bytes;
const U32 text_at = (about_at + ox::about_bytes + ox::guide_bytes + 63u) & ~63u;
const U32 text_bytes = XYF_MODS_LIST_END - XYF_MODS_LIST_BEGIN - text_at, half = (text_bytes / 2) & ~63u;
static_assert(half > ox::max_settings + 1024, "room for settings.json and one more entry");
const U32 load_piece = 0x4000, head_piece = file_client::piece_max, slice_ms = 12, again_ms = 500, tries = 3,
          rest_ms = 100;
ox::Table& table() { return *XYF_PTR(ox::Table*, XYF_MODS_LIST_BEGIN); }
char* text() { return XYF_PTR(char*, XYF_MODS_LIST_BEGIN + text_at); }
char* about_text() { return XYF_PTR(char*, XYF_MODS_LIST_BEGIN + about_at); }
char* switches_text() { return XYF_PTR(char*, XYF_MODS_LIST_BEGIN + switches_at); }

enum Stage : U32 {
    rd_settings = 0,
    rd_previous, // its copy, only when it is missing or damaged
    rd_list,
    rd_audio,
    rd_gui,
    rd_state,
    rd_starting,
    rd_starting_gui,
    rd_crash,
    rd_heads,
    rd_done
};
struct Page {
    U32 begun, ready, stage, at; // ready: read once; at: the stage's bytes, entries or row so far
    U32 stale, stale_ms, wait_ms; // read again: since when; wait_ms: a request failed then
    U32 damaged; // settings.json is there, and damaged
    U32 starts; // what the processors' starting files say (ox::Held)
    U32 resume; // the next of the records that pause the mods (State::mods_resume)
    U32 switched; // the saved switches are in the table
    U32 asked; // a computer's switch waits for the reading, on any page
    U32 due, since; // a mod was turned: whether Open-XY can read them all on is checked once it is quiet
    U32 fails; // the plan's reads that failed in a row
    U32 picked, rest; // the selected mod's row + 1 (0: none), since when
    U32 about; // the row + 1 that about_text is of (0: none)
    U32 told; // the menu has said what the last start left
    U32 removed; // files are gone that the page still lists
};
Page page XYF_BOOT_ZERO = {};

bool storage_free() { return menu_link::usb_idle() && !content_holds() && !page_claim() && a_serving(); }
enum Loaded : U32 { ld_more = 0, ld_done, ld_none, ld_failed, ld_again };
// The file at path into the text, a piece a call (page.at: its bytes). ld_none: no file, 0 bytes.
Loaded load(const char* path) {
    uint32_t got = 0;
    const U32 code = file_client::read_file(path, page.at, true, reinterpret_cast<uint8_t*>(text()) + page.at,
                                            load_piece, got, mounted);
    if (code == P::s_not_found) return page.at = 0, ld_none;
    if (code == P::s_link || code == P::s_busy) return page.at = 0, ld_again;
    page.at += got;
    if (code != P::s_ok) return ld_failed;
    if (got != load_piece) return ld_done;
    return page.at + load_piece > text_bytes ? ld_failed : ld_more;
}
// The next page of the folder. True once it is listed (or there is none).
bool list_page(bool& again) {
    uint8_t* const p = reinterpret_cast<uint8_t*>(text());
    uint32_t count = 0, more = 0, bytes = 0;
    if (!page.at) ox::list_begin(table());
    const U32 code = file_client::list(folder, page.at, p, file_engine::list_bytes, count, more, bytes, mounted);
    if (code != P::s_ok && code != P::s_not_found) return page.at = 0, again = true, false; // never "0 on" for it
    for (U32 at = 0; code == P::s_ok && at + 6 <= bytes; at += 6u + p[at + 5])
        if (!p[at]) ox::list_file(table(), reinterpret_cast<const char*>(p) + at + 6, p[at + 5], P::get32(p + at + 1));
    page.at += count;
    if (code == P::s_ok && more && count) return false;
    ox::list_end(table());
    return true;
}
bool file_path(const ox::Row& r, char* path) {
    char name[sizeof(r.id) + 8];
    return join(name, r.id, ".xymod", "") && join(path, folder, "/", name);
}
// Which file path is now (open_xy_mods.hpp print_of; 0: it can't be told), and its first piece into the text, got bytes.
U32 read_print(const char* path, uint32_t& print, uint32_t& got) {
    uint8_t record[file_client::record_bytes];
    uint8_t* const p = reinterpret_cast<uint8_t*>(text());
    print = got = 0;
    U32 code = file_client::mount_ready(mounted); // (stat is a raw request)
    if (code != P::s_ok) return code;
    const file_client::Reply st = file_client::stat(path, record);
    if (st.outcome) return P::s_link;
    if (st.value) return st.error == file_client::enoent ? P::s_not_found : P::s_storage;
    code = file_client::read_file(path, 0, true, p, head_piece, got, mounted);
    if (code != P::s_ok) got = 0; // (a file that can't be read: by its inode and size)
    if (code != P::s_link && code != P::s_busy && code != P::s_not_found)
        print = ox::print_of(P::get32(record + 4), P::get32(record + 0x1c), p, got);
    return code;
}
// One file's header and manifest: nearly always its first piece holds both. False: again later. about: its description
// too, into about_bytes (none for a file whose manifest can't be read).
bool read_head(ox::Row& r, char* about = 0) {
    char path[file_engine::max_path];
    uint8_t* const p = reinterpret_cast<uint8_t*>(text());
    uint32_t got = 0, at = 0, bytes = 0;
    if (!file_path(r, path)) return ox::unread(r), true;
    U32 code =
        about ? file_client::read_file(path, 0, true, p, head_piece, got, mounted) : read_print(path, r.print, got);
    if (code == P::s_ok) {
        const bool done = ox::head(r, p, got, at, bytes);
        if (!done) {
            code = file_client::read_file(path, at, true, p, bytes, got, mounted);
            if (code == P::s_ok) ox::manifest(r, reinterpret_cast<const char*>(p), bytes = got);
            at = 0;
        }
        if (code == P::s_ok) {
            const bool whole = bytes && (r.problem == ox::p_none || r.problem == ox::p_misnamed);
            if (about && whole) {
                const char* const data = reinterpret_cast<const char*>(p) + at;
                ox::about(data, bytes, about, ox::about_bytes);
                ox::about(data, bytes, about + ox::about_bytes, ox::guide_bytes, true);
            }
            return true;
        }
    }
    if (code == P::s_link || code == P::s_busy) return false;
    ox::unread(r);
    return true;
}
// Every file read: the rows sorted and filtered, the selection kept on its mod.
void publish(xmenu::State& s) {
    ox::Table& t = table();
    const U32 was = page.ready && s.mods_selected < t.shown ? t.list[s.mods_selected] : ox::no_row;
    const U32 old = s.mods_selected;
    ox::sort(t);
    U32 at = 0;
    while (at != t.shown && t.list[at] != was) ++at;
    s.mods_selected = at != t.shown ? at : old < t.shown ? old : t.shown ? t.shown - 1u : 0u; // (deleted: the next one)
    page.ready = 1;
    page.removed = 0;
    page.about = 0; // (its file may be another now)
    s.guide_pending = false;
    menu_log_event("mods: read");
#if defined(XYF_SIM)
    ::xyf_sim::log("mods: %u read", unsigned(t.files));
#endif
}
// The reading's next step; false: storage did not answer, again later.
const char* switches_out();
bool read_step(xmenu::State* s) {
    ox::Table& t = table();
    if (page.stage == rd_list) {
        bool again = false;
        if (!list_page(again)) return !again;
        page.stage = rd_audio;
        page.at = 0;
        if (t.settings == ox::s_unread) page.switched = 0; // (put in again once they can be read)
        if (page.switched) switches_out(); // (a computer made one itself, or deleted its mod)
        return true;
    }
    if (page.stage == rd_heads) {
        while (page.at != t.count && (!(t.rows[page.at].flags & ox::f_file) || (t.rows[page.at].flags & ox::f_head)))
            ++page.at;
        if (page.at != t.count) return read_head(t.rows[page.at]);
        page.stage = rd_done;
        if (ox::drop_marks(t)) switches_out();
        publish(*s);
        return true;
    }
    if (page.stage == rd_state && !page.at && !ox::wants_state(t)) return page.stage = rd_starting, true;
    const Loaded l = load(page.stage == rd_settings     ? ox::settings_path :
                          page.stage == rd_previous     ? ox::previous_path :
                          page.stage == rd_audio        ? audio_path :
                          page.stage == rd_gui          ? gui_path :
                          page.stage == rd_state        ? state_path :
                          page.stage == rd_starting     ? starting_path :
                          page.stage == rd_starting_gui ? starting_gui_path :
                                                          crash_path);
    if (l == ld_more) return true;
    if (l == ld_again) return false;
    const U32 n = l == ld_done ? page.at : 0u;
    page.at = 0;
    if (page.stage == rd_settings) {
        page.damaged = n != 0;
        if (l != ld_failed && !ox::settings_whole(text(), n)) return page.stage = rd_previous, true;
        if (l == ld_failed) ox::settings_unread(t);
        else ox::read_settings(t, text(), n);
        page.stage = rd_previous;
    } else if (page.stage == rd_previous) {
        if (ox::settings_whole(text(), n)) ox::read_settings(t, text(), n);
        else ox::read_settings(t, "{", page.damaged);
    } else if (page.stage == rd_state) ox::read_state(t, text(), n);
    else if (page.stage == rd_starting) page.starts = l == ld_none ? 0u : U32(ox::starts_held(text(), n));
    else if (page.stage == rd_starting_gui) {
        const U32 held = l == ld_none ? 0u : U32(ox::starts_held(text(), n));
        if (held > page.starts) page.starts = held;
    } else if (page.stage == rd_crash) t.held = page.starts ? uint8_t(page.starts) : ox::crashes_held(text(), n);
    else {
        ox::read_status(t, page.stage - rd_audio, text(), n);
        if (page.stage == rd_gui) ox::status_end(t);
    }
    ++page.stage;
    return true;
}
// The saved switches (config.json) in the table, once both are read; none for settings that nothing changes. Those a cut
// left made already go.
void switches_in() {
    if (page.switched || page.stage <= rd_list || !mods_io::mod_switches_known()) return;
    if (table().settings == ox::s_unread) return;
    if (!ox::fixed(table())) ox::switch_mods(table(), mods_io::mod_switches(), true);
    page.switched = 1;
    switches_out();
}
// The table's switches saved as a pack change is (mods_io.hpp mod_switches_save). 0, or why not: they are as saved again.
const char* switches_out() {
    ox::Table& t = table();
    if (t.settings == ox::s_unread) { // they wait as saved
        page.switched = 0;
        return 0;
    }
    if (page.switched && ox::switches(t, switches_text()) && mods_io::mod_switches_save(switches_text())) return 0;
    ox::put_back(t, false);
    if (page.switched) ox::switch_mods(t, mods_io::mod_switches(), true);
    return note_failed;
}
// settings.json read anew, and with every switch made in it in the text's second half: bytes of it, 0 when none is left
// to make (or why).
U32 settings_with_switches(uint32_t& bytes, uint32_t& why) {
    ox::Table& t = table();
    char* const in = text();
    uint32_t n = 0;
    bytes = why = 0;
    U32 code = file_client::read_file(ox::settings_path, 0, false, reinterpret_cast<uint8_t*>(in), half, n, mounted);
    if (code == P::s_not_found || (code == P::s_ok && !ox::settings_whole(in, n))) { // go on from its copy, if any
        const bool damaged = code == P::s_ok && n;
        code = file_client::read_file(ox::previous_path, 0, false, reinterpret_cast<uint8_t*>(in), half, n, mounted);
        if (code != P::s_link && code != P::s_busy && (code != P::s_ok || !ox::settings_whole(in, n)))
            code = P::s_ok, in[0] = '{', n = damaged;
    }
    if (code == P::s_link || code == P::s_busy) return code;
    if (code != P::s_ok) ox::settings_unread(t);
    else ox::read_settings(t, in, n);
    if (ox::unsaved(t)) bytes = ox::edit_settings(t, in, n, in + half, half, why);
    return P::s_ok;
}
// The mods whose files the plan deletes, one step a call; s_not_found: none is left. check: before settings.json turns
// them off, whether each is still the file that was marked. Else the next one is deleted, looked at once more. A file
// put in its place, or one that can't be told, stays, and is a mod like any other. One that can't be deleted keeps its
// mark: the next plan tries again.
U32 remove_next(bool check) {
    ox::Table& t = table();
    for (U32 i = 0; i != t.count; ++i) {
        ox::Row& r = t.rows[i];
        if (!ox::gone(r) || (check ? !(r.mark & ox::m_look) : r.mark & ox::m_failed)) continue;
        char path[file_engine::max_path];
        uint32_t got = 0, print = 0;
        U32 code = file_path(r, path) ? read_print(path, print, got) : U32(P::s_storage);
        if (code == P::s_link || code == P::s_busy) return code;
        r.mark &= uint8_t(~ox::m_look);
        if (code == P::s_not_found) ox::file_gone(r);
        else if (code != P::s_ok || print != r.marked) {
            if (code == P::s_ok) r.print = print;
            ox::unmark(r);
            menu_log_event("mods: kept, another file", r.id);
        } else if (!check) {
            const U32 touched = file_client::mods_touched;
            code = tree_change(0x25u, path); // unlink
            if (code == P::s_link || code == P::s_busy) return code;
            file_client::mods_touched = touched; // (the plan's own)
            if (code != P::s_ok && code != P::s_not_found) {
                r.mark |= ox::m_failed;
                menu_log_event("mods: can't delete", r.id);
                return P::s_ok;
            }
            ox::file_gone(r);
            page.removed = 1;
            menu_log_event("mods: deleted", r.id);
        }
        return P::s_ok;
    }
    return P::s_not_found;
}
// Why files that were to be deleted are still there; 0: none is.
const char* kept() {
    const ox::Table& t = table();
    for (U32 i = 0; i != t.count; ++i)
        if (ox::gone(t.rows[i]) && t.rows[i].mark & ox::m_failed) return note_kept;
    return 0;
}
// More mods on than Open-XY reads: those turned on go off again, the rest stays. The line.
const char* too_many() {
    ox::put_back(table(), true);
    switches_out();
    return note_many;
}
}

// The records that pause the mods deleted, one a call, each read again first: one that doesn't pause them now stays.
// Open-XY's next start then loads the mods that are on. True: there is something to draw.
static bool resume_step(xmenu::State& s) {
    if (!s.mods_resume || page.stage != rd_done || mods_io::converging() || !storage_free() ||
        (page.wait_ms && now() - page.wait_ms < again_ms))
        return false;
    static const char* const paths[3] = {starting_path, starting_gui_path, crash_path};
    const char* const path = paths[page.resume];
    page.at = page.wait_ms = 0;
    Loaded l;
    do l = load(path);
    while (l == ld_more);
    const U32 n = l == ld_done ? page.at : 0u;
    page.at = 0;
    U32 code = l == ld_again ? U32(P::s_busy) : U32(P::s_ok);
    if (l != ld_again && l != ld_none && (page.resume == 2 ? ox::crashes_held(text(), n) : ox::starts_held(text(), n)))
        code = tree_change(0x25u, path); // unlink
    if (code == P::s_link || code == P::s_busy) {
        page.wait_ms = now() | 1u;
        if (++page.fails != tries) return false;
    }
    page.fails = 0;
    const bool failed = code != P::s_ok && code != P::s_not_found;
    if (!failed && ++page.resume != 3) return false;
    page.resume = 0;
    s.mods_resume = false;
    if (failed) s.mods_note = "Can't resume: try again.";
    else table().held = ox::held_none;
    menu_log_event(failed ? s.mods_note : "mods: resumed");
    return true;
}
static void begin() {
    if (page.begun) return;
    ox::clear(table());
    page.begun = 1;
}
static void turned() {
    page.due = 1;
    page.since = now();
}
// The selected mod's description, read once the selection rests: a knob that turns never waits for storage. True: there
// is one to draw.
static bool about_step(const xmenu::State& s) {
    const ox::Table& t = table();
    const bool any = xmenu::on_mods(s.screen) && page.stage == rd_done && s.mods_selected < t.shown;
    const U32 row = any ? t.list[s.mods_selected] + 1u : 0u;
    if (row != page.picked) {
        page.picked = row;
        page.rest = now();
    }
    if (!row || page.about == row || now() - page.rest < rest_ms || mods_io::converging() || !storage_free())
        return false;
    page.about = 0;
    about_text()[0] = about_text()[ox::about_bytes] = 0;
    if (!read_head(table().rows[row - 1], about_text())) return page.rest = now(), false; // later
    page.about = row;
    return *about_text() || about_text()[ox::about_bytes];
}
bool open_xy_step(xmenu::State& s, const char*& line) {
    begin();
    const bool on_page = xmenu::on_mods(s.screen);
    bool changed = false;
    switches_in();
    if (s.mods_edited) {
        s.mods_edited = false;
        s.mods_note = switches_out();
        changed = s.mods_note != 0;
        turned();
    }
    if (file_client::mods_touched && !mods_io::converging()) { // (not the plan's own write: mods_stored)
        file_client::mods_touched = 0;
        page.stale = 1;
        page.stale_ms = now();
    }
    if (resume_step(s)) changed = true;
    if (page.due && page.stage == rd_done && now() - page.since >= xyf::settings::quiet_ms && !mods_io::converging() &&
        storage_free()) {
        uint32_t bytes = 0, why = 0;
        const U32 code = settings_with_switches(bytes, why);
        page.due = 0;
        if (code != P::s_ok) turned(); // later
        else if (why == ox::e_too_many || why == ox::e_room) {
            s.mods_note = too_many();
            if (!on_page) line = s.mods_note;
            changed = true;
        }
    }
    if (page.stage == rd_done && page.stale && now() - page.stale_ms >= xyf::settings::quiet_ms) {
        page.stage = rd_settings;
        page.stale = page.at = 0;
    }
    if (page.stage == rd_done) page.asked = 0;
    if (page.ready && page.switched && !page.told) { // the last start could not delete one: said once
        page.told = 1;
        if (const char* const why = kept()) {
            line = why;
            changed = true;
        }
    }
    const bool here = on_page || page.asked || s.screen == xmenu::Screen::main || s.screen == xmenu::Screen::changes;
    if (page.stage != rd_done && here && (!page.wait_ms || now() - page.wait_ms >= again_ms) &&
        (s.storage == xmenu::storage_ready || s.storage == xmenu::storage_unknown) && !mods_io::converging() &&
        storage_free()) {
        const U32 start = now();
        do page.wait_ms = read_step(&s) ? 0u : now() | 1u;
        while (on_page && !page.wait_ms && page.stage != rd_done && now() - start < slice_ms);
        changed = changed || page.stage == rd_done;
    }
    s.mods = page.ready ? &table() : 0;
    if (page.removed && page.ready) {
        publish(s);
        changed = true;
    }
    if (about_step(s)) changed = true;
    s.mods_about = page.about ? about_text() : 0;
    s.mods_about_row = page.about;
    s.mods_guide = page.about ? about_text() + ox::about_bytes : 0;
    if (!xmenu::selected_guide(s)) s.guide_open = false;
    if (xmenu::guide_step(s)) changed = true;
    return changed;
}
const ox::Table* open_xy_mods() { return page.ready ? &table() : 0; }
uint32_t mods_switch(const char* switches, const char*& reason) {
    const bool read = page.ready && !page.stale && !file_client::mods_touched && page.stage > rd_list;
    if (!read || (!page.switched && !ox::fixed(table()))) {
        page.asked = 1; // (a mod it just added is not in the table yet)
        return P::s_busy;
    }
    ox::Table& t = table();
    if (ox::fixed(t)) return reason = xmenu::mods_fixed_line(t), uint32_t(P::s_refused);
    ox::switch_mods(t, switches, false);
    turned();
    const char* const why = switches_out();
    if (why) reason = why;
    return why ? P::s_refused : P::s_ok;
}
const char* mod_undo(uint32_t row, bool on) {
    ox::Table& t = table();
    if (row < t.count) ox::turn(t.rows[row], on);
    return switches_out();
}
const char* mod_keep(uint32_t row, bool switched) {
    ox::Table& t = table();
    if (row < t.count) {
        // (not as settings.json has it: a plan may have turned it off for this)
        if (switched) ox::turn(t.rows[row], (t.rows[row].mark & ox::m_was) != 0);
        ox::unmark(t.rows[row]);
    }
    return switches_out();
}
bool mods_marked() {
    for (U32 i = 0; page.begun && i != table().count; ++i)
        if (ox::gone(table().rows[i])) return true;
    return false;
}
bool mods_kept() { return page.begun && kept(); }
uint32_t mods_plan(uint32_t& count, uint32_t& deletes) {
    count = deletes = 0;
    if (!*mods_io::mod_switches()) return P::s_ok;
    begin();
    if (page.stage == rd_done && (page.stale || file_client::mods_touched)) {
        page.stage = rd_settings;
        page.stale = page.at = file_client::mods_touched = 0;
    }
    if (page.stage <= rd_list) { // the settings and the files alone: what a file says of itself comes later
        if (page.wait_ms && now() - page.wait_ms < again_ms) return P::s_busy;
        const bool read = read_step(0);
        page.wait_ms = read ? 0u : now() | 1u;
        page.fails = read ? 0u : page.fails + 1u;
        if (page.fails == tries) return page.fails = 0, P::s_link;
        if (page.stage <= rd_list) return P::s_busy;
    }
    switches_in();
    ox::Table& t = table();
    for (U32 i = 0; i != t.count; ++i) {
        ox::Row& r = t.rows[i];
        deletes += ox::gone(r);
        count += ox::gone(r) || ox::edited(r);
        if (ox::gone(r)) r.mark = uint8_t((r.mark & ~ox::m_failed) | ox::m_look);
    }
    return P::s_ok;
}
uint32_t mods_store(const char*& why) {
    uint32_t bytes = 0, error = 0;
    why = 0;
    U32 code = remove_next(true);
    if (code != P::s_not_found) return code == P::s_ok ? U32(P::s_busy) : code;
    code = settings_with_switches(bytes, error);
    if (code != P::s_ok) return code;
    if (error == ox::e_too_many || error == ox::e_room) return why = too_many(), uint32_t(P::s_too_large);
    if (!bytes) { // settings.json has them all: the files next
        code = remove_next(false);
        if (code == P::s_ok) return P::s_busy;
        if (code == P::s_not_found) why = kept();
        return switches_out(), code;
    }
    return config_begin_large(reinterpret_cast<const uint8_t*>(text() + half), bytes, ox::settings_path);
}
void mods_stored() {
    file_client::mods_touched = 0; // the plan's own write
    ox::saved(table());
    switches_out();
    menu_log_event("mods: saved");
}
}}
