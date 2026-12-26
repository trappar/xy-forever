// XY Forever USB service (usb_menu.hpp): the Mods page: Open-XY's mods read, a change saved in its settings.json.
#include "menu/usb_menu_open_xy.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "content/open_xy_mods.hpp"
#include "ui/frame.hpp"
namespace xy_forever { namespace usb_menu {
// Read once in the background while home shows (a file's head a pass, so no key waits), and again after a write in
// /yaffs2/open-xy/ (file_client::mods_touched). The keys turn a mod in the table; the change is written as a setting is
// (usb_menu_settings.cpp): a quiet moment after the last one, when the page is left, or before a boot, by the config job.
// settings.json (or, with it missing or damaged, the copy an interrupted send left) is read anew for each write, so what
// a host changed meanwhile stays. Nothing else in that folder is ever written, and nothing deleted.
namespace ox = xyf::open_xy;
namespace {
const char folder[] = "/yaffs2/open-xy/modules";
const char* const audio_path = "/yaffs2/open-xy/logs/status-audio.json";
const char* const gui_path = "/yaffs2/open-xy/logs/status-gui.json";
const char* const state_path = "/yaffs2/open-xy/state.json";
const char* const starting_path = "/yaffs2/open-xy/logs/starting.json"; // the audio processor's
const char* const starting_gui_path = "/yaffs2/open-xy/logs/starting-gui.json";
const char* const crash_path = "/yaffs2/open-xy/crash.json";
const char note_failed[] = "Mods not saved: turn one again to try again.";
const char note_many[] = "Too many mods on: turn others off first.";
// The memory (cold_layout.hpp): the table, the page's cells, then one text: a file as read, or for a save
// settings.json as it is in the first half and as it will be in the second.
const U32 cells_at = (sizeof(ox::Table) + 63u) & ~63u;
const U32 text_at = (cells_at + xmenu::mods_columns * ox::max_files * U32(sizeof(xyf::ui::Cell)) + 63u) & ~63u;
const U32 text_bytes = XYF_MODS_LIST_END - XYF_MODS_LIST_BEGIN - text_at, half = (text_bytes / 2) & ~63u;
static_assert(half > ox::max_settings + 1024, "room for settings.json and one more entry");
const U32 load_piece = 0x4000, head_piece = file_client::piece_max, slice_ms = 12, again_ms = 500, tries = 3;
ox::Table& table() { return *XYF_PTR(ox::Table*, XYF_MODS_LIST_BEGIN); }
char* text() { return XYF_PTR(char*, XYF_MODS_LIST_BEGIN + text_at); }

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
    U32 starts; // a processor's starting file keeps every mod off
    U32 due, since, fails, job, asked, on_page; // the save, as the settings' (usb_menu_settings.cpp)
};
Page page XYF_DATA = {};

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
// One file's header and manifest: nearly always its first piece holds both. False: again later.
bool read_head(ox::Row& r) {
    char path[file_engine::max_path], name[sizeof(r.id) + 8];
    uint8_t* const p = reinterpret_cast<uint8_t*>(text());
    uint32_t got = 0, at = 0, bytes = 0;
    if (!join(name, r.id, ".xymod", "") || !join(path, folder, "/", name)) return ox::unread(r), true;
    U32 code = file_client::read_file(path, 0, true, p, head_piece, got, mounted);
    if (code == P::s_ok) {
        if (ox::head(r, p, got, at, bytes)) return true;
        code = file_client::read_file(path, at, true, p, bytes, got, mounted);
        if (code == P::s_ok) return ox::manifest(r, reinterpret_cast<const char*>(p), got), true;
    }
    if (code == P::s_link || code == P::s_busy) return false;
    ox::unread(r);
    return true;
}
// Every file read: the rows sorted and filtered, the selection kept on its mod.
void publish(xmenu::State& s) {
    ox::Table& t = table();
    const U32 was = page.ready && s.mods_selected < t.shown ? t.list[s.mods_selected] : ox::no_row;
    ox::sort(t);
    U32 at = 0;
    while (at != t.shown && t.list[at] != was) ++at;
    s.mods_selected = at != t.shown ? at : 0;
    if (at == t.shown && s.screen == xmenu::Screen::mod) s.screen = s.mods_back; // its file is gone, or of another kind
    if (!t.files && s.screen == xmenu::Screen::mod_kind) s.screen = xmenu::Screen::mods;
    s.mod_fact = 0; // (its version row may be gone)
    page.ready = 1;
    menu_log_event("mods: read");
#if defined(XYF_SIM)
    ::xyf_sim::log("mods: %u read", unsigned(t.files));
#endif
}
// The reading's next step; false: storage did not answer, again later.
bool read_step(xmenu::State& s) {
    ox::Table& t = table();
    if (page.stage == rd_list) {
        bool again = false;
        if (list_page(again)) page.stage = rd_audio, page.at = 0;
        return !again;
    }
    if (page.stage == rd_heads) {
        while (page.at != t.count && (!(t.rows[page.at].flags & ox::f_file) || (t.rows[page.at].flags & ox::f_head)))
            ++page.at;
        if (page.at != t.count) return read_head(t.rows[page.at]);
        page.stage = rd_done;
        publish(s);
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
    else if (page.stage == rd_starting) page.starts = l != ld_none && ox::starts_held(text(), n);
    else if (page.stage == rd_starting_gui) page.starts |= U32(l != ld_none && ox::starts_held(text(), n));
    else if (page.stage == rd_crash) t.held = page.starts || ox::crashes_held(text(), n);
    else {
        ox::read_status(t, page.stage - rd_audio, text(), n);
        if (page.stage == rd_gui) ox::status_end(t);
    }
    ++page.stage;
    return true;
}
const char* save_failed() {
    page.since = now();
    page.due = ++page.fails < tries ? 1u : 2u;
    return page.due == 1 ? 0 : note_failed;
}
// settings.json read anew, the changes made in it, its write begun. A line why not, or 0.
const char* save_begin() {
    ox::Table& t = table();
    char* const in = text();
    uint32_t n = 0, why = 0;
    U32 code = file_client::read_file(ox::settings_path, 0, false, reinterpret_cast<uint8_t*>(in), half, n, mounted);
    if (code == P::s_not_found || (code == P::s_ok && !ox::settings_whole(in, n))) { // go on from its copy, if any
        const bool damaged = code == P::s_ok && n;
        code = file_client::read_file(ox::previous_path, 0, false, reinterpret_cast<uint8_t*>(in), half, n, mounted);
        if (code != P::s_link && code != P::s_busy && (code != P::s_ok || !ox::settings_whole(in, n)))
            code = P::s_ok, in[0] = '{', n = damaged;
    }
    if (code == P::s_link || code == P::s_busy) return save_failed();
    if (code != P::s_ok) ox::settings_unread(t);
    else ox::read_settings(t, in, n);
    page.due = 0;
    if (!ox::unsaved(t)) return 0; // turned back, or a newer file: its line is the page's
    const U32 bytes = ox::edit_settings(t, in, n, in + half, half, why);
    if (!bytes) { // Open-XY would not read it: the mods turned on go off again, the rest is saved at the next pass
        ox::put_back(t, true);
        page.due = page.asked = ox::unsaved(t) ? 1u : 0u;
        return note_many;
    }
    const U32 begun = config_begin_large(reinterpret_cast<const uint8_t*>(in + half), bytes, ox::settings_path);
    if (begun == P::s_busy) return page.due = 1, nullptr;
    if (begun != P::s_ok) return save_failed();
    JobView v;
    job_view(v);
    page.job = v.id;
    page.asked = 0;
    return 0;
}
// The write's end, or its start once it is due. A line, or 0.
const char* save_step(bool left) {
    if (page.job) {
        JobView v;
        job_view(v);
        if (v.id == page.job && v.state == 1) return 0;
        const bool ok = v.id == page.job && v.state == 2 && v.phase == U32(xc::phase_done);
        page.job = 0;
        file_client::mods_touched = 0; // the menu's own write
        if (!ok) return save_failed();
        ox::saved(table());
        page.fails = 0;
        menu_log_event("mods: saved");
        return 0;
    }
    if (left) page.asked = 1;
    if (!page.due || (!page.asked && (page.due == 2 || now() - page.since < xyf::settings::quiet_ms))) return 0;
    if (page.fails && now() - page.since < again_ms) return 0;
    return storage_free() ? save_begin() : nullptr;
}
}

bool open_xy_step(xmenu::State& s, const char*& line) {
    if (!page.begun) {
        ox::clear(table());
        page.begun = 1;
    }
    const bool on_page = xmenu::on_mods(s.screen);
    const bool left = page.on_page && !on_page;
    page.on_page = on_page;
    bool changed = false;
    if (s.mods_edited) {
        s.mods_edited = false;
        page.due = 1;
        page.fails = 0;
        page.since = now();
        s.mods_note = 0;
    }
    if (file_client::mods_touched && !page.job) {
        file_client::mods_touched = 0;
        page.stale = 1;
        page.stale_ms = now();
    }
    if (const char* note = save_step(left)) {
        s.mods_note = note;
        if (!on_page) line = note;
        changed = true;
    }
    if (page.stage == rd_done && page.stale && now() - page.stale_ms >= xyf::settings::quiet_ms) {
        page.stage = rd_settings;
        page.stale = page.at = 0;
    }
    const bool here = on_page || s.screen == xmenu::Screen::main || s.screen == xmenu::Screen::changes;
    if (page.stage != rd_done && here && !page.job && !page.due &&
        (!page.wait_ms || now() - page.wait_ms >= again_ms) &&
        (s.storage == xmenu::storage_ready || s.storage == xmenu::storage_unknown) && !mods_io::converging() &&
        storage_free()) {
        const U32 start = now();
        do page.wait_ms = read_step(s) ? 0u : now() | 1u;
        while (on_page && !page.wait_ms && page.stage != rd_done && now() - start < slice_ms);
        changed = changed || page.stage == rd_done;
    }
    s.mods = page.ready ? &table() : 0;
    s.mods_cells = XYF_PTR(void*, XYF_MODS_LIST_BEGIN + cells_at);
    return changed;
}
bool open_xy_waiting() { return page.ready && !page.job && page.due != 2 && (page.due || ox::unsaved(table())); }
void open_xy_now() { page.asked = 1; }
const ox::Table* open_xy_mods() { return page.ready ? &table() : 0; }
void mod_undo(uint32_t row, bool on) {
    ox::Table& t = table();
    if (row >= t.count) return;
    ox::turn(t.rows[row], on);
    page.due = 1;
    page.fails = 0;
    page.since = now();
}
}}
