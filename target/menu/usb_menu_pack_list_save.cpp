// XY Forever USB service (usb_menu.hpp): the Sound packs page: its save, drops and steps; the inbox.
#include "menu/usb_menu_pack_list_save.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_pack_list.hpp"
namespace xy_forever { namespace usb_menu {
// A key's save (State::pack_op): m3's on/off, SHIFT + m3's every pack, m2's delete mark (or its undo: keep, by
// either name, as Review's undo).
static bool content_save(xmenu::State& s) {
    namespace mi = xy_forever::mods_io;
    ContentPage& c = content;
    const U32 op = s.pack_op;
    if (!op || !s.pack_ready) return false;
    U32 code = P::s_ok;
    if (op == xmenu::pack_op_all) { // every pack on (that runs here), or off when all are on
        bool all = true;
        for (U32 r = 0; r != s.pack_count; ++r)
            if (!(s.pack_flags[r] & (xmenu::pf_on | xmenu::pf_unavailable | xmenu::pf_marked))) all = false;
        for (U32 r = 0; r != s.pack_count && !code; ++r) {
            const uint8_t f = s.pack_flags[r];
            if (f & xmenu::pf_marked) continue; // deleted at the next boot
            if (all ? !(f & xmenu::pf_on) : (f & (xmenu::pf_on | xmenu::pf_unavailable)) != 0) continue;
            const xpk::Pack& p = shown_packs().packs[tables().shown[r]];
            code = mi::pack_save(all ? mi::pack_off : mi::pack_on, p.id, p.kind == xpk::k_foreign);
        }
    } else if (s.pack_selected < s.pack_count) {
        const uint8_t f = s.pack_flags[s.pack_selected];
        const xpk::Pack& p = shown_packs().packs[tables().shown[s.pack_selected]];
        const U32 what = op == xmenu::pack_op_delete ? U32(mi::pack_delete) :
                         op == xmenu::pack_op_keep   ? U32(mi::pack_keep) :
                         (f & xmenu::pf_on)          ? U32(mi::pack_off) :
                                                       U32(mi::pack_on);
        code = mi::pack_save(what, p.id, p.kind == xpk::k_foreign);
        if (!code && what == mi::pack_keep && p.source[0] && mi::pack_marked(p.source))
            code = mi::pack_save(what, p.source);
        if (!code)
            menu_log_event(what == mi::pack_delete ? "content: delete" :
                           what == mi::pack_keep   ? "content: keep" :
                           what == mi::pack_on     ? "content: on" :
                                                     "content: off",
                           p.id);
    }
    if (code == P::s_busy && ++c.busy_passes < 400) return false; // the record not read yet: the next passes
    c.busy_passes = 0;
    s.pack_op = xmenu::pack_op_none;
    s.pack_result = code == P::s_ok ? nullptr : // the rows and the header show what changed
                        code == P::s_busy  ? "Busy: try again." :
                    code == P::s_state     ? "No firmware to save it for." :
                    code == P::s_too_large ? "Too many packs to save." :
                                             pack_not_saved;
    return true;
}
// a .tfw whose pack is on the device already (xpk::duplicates) removed, one per call, as the reading's requests
// (the page or the background list, never while a plan, a job, USB traffic or a transfer runs): no step, no message,
// only the menu log's line. True when one was. A removal that fails is tried again at most drop_tries times a boot.
static const U32 drop_tries = 4;
// The duplicate to remove now (its index), or the count: none, or not now.
static U32 content_duplicate() {
    ContentPage& c = content;
    const xpk::Actual& a = shown_packs();
    if (c.drops >= drop_tries || job_running() || pack_job_running() || uploading() || file_client::left_out())
        return a.count;
    U32 i = 0;
    while (i != a.count && tables().same[i] == a.count) ++i;
    return i;
}
// A's write window entered for the facts' write or a removal (writes_due: closed after it).
static bool content_writes() {
    if (file_client::mount_ready(mounted) != P::s_ok || enter_writes() != P::s_ok) return false;
    return true;
}
// The removal's end: A's answer (r), the window closed (the inbox only: no catalog fetch), the rows read again.
static void content_dropped(const file_client::Reply& r) {
    ContentPage& c = content;
    const bool failed = r.outcome || r.value < 0;
    if (failed) ++c.drops;
    const xpk::Actual& a = shown_packs();
    const U32 same = failed ? a.count : tables().same[c.dropping];
    if (same != a.count)
        xy_forever::mods_io::pack_found_as(a.packs[c.dropping].id, a.packs[same].id); // the upload asked it on
    menu_log_event("content: removed", shown_packs().packs[c.dropping].id, failed ? "failed" : "");
    settle_quiet = 1;
    settle_begin();
    c.stale = true;
}
// the unlink left out (A frees a large file's chunks, 148 ms for 226 MB, and its first change opens its write
// window, 160 ms), so the menu loop goes on meanwhile; content_window collects A's answer.
static void content_drop(U32 i) {
    ContentPage& c = content;
    char path[file_engine::max_path];
    c.dropping = i;
    if (!join_name(path, inbox_packs, shown_packs().packs[i].id) || !content_writes()) {
        content_dropped({file_client::refused, 0, 0});
        return;
    }
    const file_client::Reply r = file_client::unlink_start(path);
    if (r.outcome) content_dropped(r);
    else c.waiting = 2;
}
// the facts' write starts with A's write window opened without waiting in it (A's first change opens it, 160 ms
// in one menu loop pass; the content switch's way), then the config job writes once A answered.
static void content_open() {
    ContentPage& c = content;
    if (!content_writes()) {
        c.inbox = 1; // the facts stay in RAM (the next boot reads the .tfw again)
        return;
    }
    if (file_client::mkdir_start(scratch_folder).outcome) {
        settle_quiet = 1;
        settle_begin(); // not sent: again later
    } else c.waiting = 1;
}
// A's answer to the left-out request, once it came: then the write, or the removal's end.
static void content_window() {
    ContentPage& c = content;
    const file_client::Reply r = file_client::unmount_poll();
    if (r.outcome == file_client::busy) return;
    if (r.outcome == file_client::link) mounted = file_client::mounted_stale; // past its bound: still out
    const uint8_t was = c.waiting;
    c.waiting = 0;
    if (was == 2) {
        content_dropped(r);
        return;
    }
    const U32 code = r.outcome ? U32(P::s_link) : inbox_store();
    if (code != P::s_busy) c.inbox = code ? 1 : 3;
    if (code) {
        settle_quiet = 1;
        settle_begin();
    }
}
// The page's own scan is between two steps (a boot plan's is not it).
static bool content_scanning() { return pack_scanning.into == &content.lists[content.front ^ 1u]; }
// Facts come in many a second, and each showing looks at every row: they wait this long for each other (ms).
static const U32 facts_wait = 100;
// One pass (settings_view's): the page's reading and saves while it is on screen; a peek's end at any time. True when
// anything shown changed.
bool content_step(xmenu::State& s) {
    ContentPage& c = content;
    if (!c.lists) {
        c.lists = slot().pack_lists;
        // The job region survives a menu restart. Nothing to carry into the first scan.
        // pack_scan initializes the other list before filling it.
        c.lists[c.front].count = 0;
    }
    bool changed = false;
    // A key's change first, on the rows it was made on and whatever page shows now (it holds a boot: key_ui
    // action_step). Not while A owes an answer (waiting): the first save asks A for the packs.
    if (s.pack_op && c.scanned && !c.waiting && !xy_forever::mods_io::converging() && content_save(s)) {
        c.rows_due = true;
        content_rows(s);
        changed = true;
    }
    if (c.peeking && !pack_import_active) { // a .tfw's facts came in (also once the page was left)
        content_peeked();
        c.rows_due = changed = true;
    }
    if (c.waiting) {
        content_window();
        c.peek_ms = now();
        return changed || (c.scanned && content_rows(s));
    }
    // off the page too, the packs are read once (and again after a boot plan ran) for the changes list and the
    // disk refusal: at home and on Review, a request at most every 500 ms, never while a plan runs; at once at
    // the end of one that stays in the menu (settling).
    const bool page = s.screen == xmenu::Screen::content;
    if (xy_forever::mods_io::converging() && !xy_forever::mods_io::settling()) {
        c.stale = true;
        return changed;
    }
    const bool running = content_scanning(); // a scan's next step
    if (!page && ((s.screen != xmenu::Screen::main && s.screen != xmenu::Screen::changes) ||
                  (s.storage != xmenu::storage_ready && s.storage != xmenu::storage_unknown) ||
                  (!c.scanned && !xy_forever::mods_io::start_looked()) || // its marks as saved: a reading tidies them
                  (c.peek_ms && now() - c.peek_ms < 500u && !running && !xy_forever::mods_io::settling())))
        return changed || (c.scanned && content_rows(s));
    if (s.pack_reload) {
        s.pack_reload = false;
        if (s.pack_ready && c.scanned) c.stale = true; // a rescan: its rows stay until they are read again
        else { // the page opened: it says "reading"
            c.scanned = s.pack_ready = s.pack_failed = s.pack_more = false;
            c.tries = 0;
            s.pack_note = 0;
            changed = true;
        }
    }
    // stale: a plan or a host save (content_stale) changed the packs: read them again, the last reading kept until then
    if (!c.scanned || c.stale) {
        if (!menu_link::usb_idle() || page_busy() || closing) return changed;
        if (!page && !running) c.peek_ms = now(); // (the background's pace: its start)
        if (!running && !a_serving()) {
            if (!page) return changed;
            s.pack_ready = true;
            s.pack_failed = !c.scanned;
            s.pack_note = "Storage doesn't answer.";
            return true;
        }
        if (content_scan(s)) {
            c.stale = false;
            c.rows_due = changed = true;
        } else if (!c.scanned) return changed; // reading (the last reading, when there is one, stays and takes keys)
    } else {
        // One pack's facts per pass. a_serving() asks A back with a command item: only when a row is left to read,
        // no peek runs or waits and no job owns A (a write entry's command, sent just before, would be undone by it).
        // inbox-packs.json read first (once a boot); once every row is read, a new fact written, then a
        // duplicate .tfw removed.
        U32 i = 0;
        while (i != shown_packs().count && shown_rows()[i].read) ++i;
        if (c.facts_due && (i == shown_packs().count || now() - c.rows_ms >= facts_wait)) c.rows_due = changed = true;
        if (c.inbox == 3) { // the write's end (failed: the facts stay in RAM; the next boot peeks again)
            JobView v;
            job_view(v);
            if (v.id != c.inbox_job || v.state != 1) c.inbox = 1;
        }
        const U32 count = shown_packs().count;
        const U32 dup = i == count && c.inbox != 2 ? content_duplicate() : count;
        // Not written during an upload: the write window's close ends the upload's open file too.
        const bool store = c.inbox == 2 && !uploading();
        if (!c.peeking && !pack_import_active && now() - c.peek_ms >= 500u && menu_link::usb_idle() && !closing &&
            !page_busy() && (i != count || store || dup != count) && a_serving()) {
            if (!c.inbox) {
                inbox_load();
                c.peek_ms = now();
            } else if (i != count) {
                if (shown_packs().packs[i].kind != xpk::k_archive) {
                    content_read_pack(i);
                    c.facts_due = true;
                } else if (content_read_tfw(i)) c.rows_due = changed = true;
            } else if (store) {
                content_open();
                c.peek_ms = now();
            } else {
                content_drop(dup);
                c.peek_ms = now();
            }
        }
    }
    if (content_rows(s)) changed = true;
    return changed;
}
bool content_reading() { return !content.scanned; }
const xpk::Actual* content_packs(const char* const*& names) {
    names = tables().by_pack;
    return content.scanned && !content.failed ? &shown_packs() : nullptr;
}
const char* disk_refusal(bool now) {
    return content.scanned && content.refusal[0] && (now || !cleanup_due) ? content.refusal : nullptr;
}
bool disk_short() {
    ContentPage& c = content;
    U32 kib;
    if (!c.scanned || !c.short_kib) return false;
    if (file_client::mount_ready(mounted) == P::s_ok && !system_free(kib) && kib > c.free_kib) {
        const U32 more = kib - c.free_kib;
        c.free_kib = kib;
        c.short_kib = c.short_kib > more ? c.short_kib - more : 0u;
        c.refusal[0] = 0;
        c.rows_due = true;
        if (c.short_kib) short_text(c.short_kib);
    }
    return c.short_kib != 0;
}
// A scan that runs may be past what changed, and its end clears stale: it starts again from the top.
void content_stale() {
    if (content_scanning()) pack_scan_end();
    content.stale = true;
}
bool content_unread() { return content.stale; }
void inbox_put(const char* path) {
    U32 n = 0;
    while (inbox_packs[n] && path[n] == inbox_packs[n]) ++n;
    if (inbox_packs[n] || path[n] != '/') return;
    const char* name = path + n + 1;
    for (const char* c = name; *c; ++c)
        if (*c == '/') return;
    xy_forever::mods_io::pack_unmark(name);
}
void inbox_put_name(const char* name) {
    char path[file_engine::max_path];
    if (join_name(path, inbox_packs, name)) inbox_put(path);
}
}}
