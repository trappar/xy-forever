// Part of usb_service_settings.ipp (the product): the Content page (#292; xyf_menu.hpp Screen::content, Screen::pack).
// Every pack of ours on the device as one list, toggled as the Mods page toggles: a .tfw in the inbox and an imported
// pack look the same (a .tfw shows its pack's real name once read). Opening the page reads what is on the device
// (pack_scan, the boot plan's own reading: a few bounded requests) and the free disk (statfs); then, one pack per pass,
// its facts: an imported pack's manifest.json (name, version, author) and record (bytes=, runs_on=); a .tfw's from
// the import's admission alone (pack_import_start's peek: the ZIP directory at its tail and the manifest member),
// in the background, kept in the cache for the rest of the boot. A key's change is a save (mods_io pack_save: on,
// off or the delete mark), applied by the next boot's plan; the row's on/off and the disk figure follow at once.
// Teenage engineering's own packs (content/dlc without our records) are not listed: nothing here changes them.
namespace xmenu = xyf::menu;
struct ContentRow {
    char name[32], version[12], author[24];
    U32 bytes, file; // unpacked size (its record's bytes=, or the .tfw's members), the .tfw's own size; 0 unknown
    uint8_t read; // its facts: 0 not read yet, 1 read, 2 cannot be read
};
// A .tfw's facts as read, by its name and size: the page reads each .tfw once per boot.
struct PeekCached {
    char tfw[xpk::name_bytes], name[32], version[12], author[24];
    U32 file, bytes;
};
static const U32 peek_slots = 6;
struct ContentPage {
    xpk::Actual actual; // pack_scan's
    ContentRow rows[xpk::max_packs];
    U32 shown[xmenu::max_packs]; // the menu's row i: actual.packs[shown[i]] (not marked for deletion)
    const char* names[xmenu::max_packs];
    uint8_t flags[xmenu::max_packs];
    const char* facts[xmenu::pack_facts_count];
    char size[16], frees[16], disk[40], refusal[56];
    const char* by_pack[xpk::max_packs]; // #293: rows[i].name by the scan's index (the changes list's names)
    U32 free_kib, peek_row, peek_ms, busy_passes, cache_next;
    bool scanned, free_known, peeking, failed, stale;
    PeekCached cache[peek_slots];
};
static ContentPage content __attribute__((section(".data"))) = {};

static void content_copy(char* out, const char* in, U32 room) {
    U32 n = 0;
    for (; in[n] && n + 1 < room; ++n) out[n] = in[n];
    out[n] = 0;
}
static bool content_same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
static void content_scan(xmenu::State& s) {
    ContentPage& c = content;
    const U32 code = pack_scan(c.actual);
    c.scanned = true;
    c.failed = code != 0;
    s.pack_ready = true;
    s.pack_note = code ? "Cannot read content packs." : 0;
    if (code) c.actual.count = 0;
    for (U32 i = 0; i != xpk::max_packs; ++i) c.by_pack[i] = c.rows[i].name;
    for (U32 i = 0; i != c.actual.count; ++i) {
        ContentRow& r = c.rows[i];
        content_copy(r.name, c.actual.packs[i].id, sizeof(r.name));
        r.version[0] = r.author[0] = 0;
        r.bytes = r.file = 0;
        r.read = c.actual.packs[i].kind == xpk::k_firmware ? 1 : 0; // never listed
    }
    uint8_t space[file_client::space_bytes]; // the free disk now (storage.space's figure)
    const auto r = file_client::statfs("/yaffs2", space);
    c.free_known = !r.outcome && !r.value && P::get32(space);
    if (c.free_known) {
        U32 hi = 0, lo = 0;
        storage_space_product(P::get32(space), P::get32(space + 8), hi, lo);
        c.free_kib = hi >= 0x400u ? 0xffffffffu : (lo >> 10) | (hi << 22);
    }
}
// An imported pack's facts: its manifest (what teenage engineering's sound packs carry) and its record.
static void content_read_pack(U32 i) {
    ContentPage& c = content;
    const xpk::Pack& p = c.actual.packs[i];
    ContentRow& r = c.rows[i];
    char path[file_engine::max_path], json[512], source[xpk::name_bytes];
    uint32_t got = 0;
    r.read = 1;
    if (join(path, p.kind == xpk::k_enabled ? live_packs : kept_packs, "/", p.id) &&
        join(path, path, "/", "manifest.json") &&
        file_client::read_file(path, 0, false, reinterpret_cast<uint8_t*>(json), sizeof(json), got, mounted) ==
            P::s_ok) {
        char name[32];
        if (xpk::manifest_text(json, got, "name", name, sizeof(name)) && name[0])
            content_copy(r.name, name, sizeof(name));
        xpk::manifest_text(json, got, "version", r.version, sizeof(r.version));
        xpk::manifest_text(json, got, "author", r.author, sizeof(r.author));
    }
    uint8_t runs = 0;
    pack_record_read(p.id, source, runs, &r.bytes);
}
// A .tfw's facts: from the cache, else its peek started (in the background). True when the row changed.
static bool content_read_tfw(U32 i) {
    ContentPage& c = content;
    const xpk::Pack& p = c.actual.packs[i];
    ContentRow& r = c.rows[i];
    if (!r.file) { // its own size (the cache's key with its name)
        char path[file_engine::max_path];
        uint8_t record[file_client::record_bytes];
        if (!join(path, inbox_packs, "/", p.id)) {
            r.read = 2;
            return true;
        }
        const file_client::Reply st = file_client::stat(path, record);
        if (st.outcome || st.value) {
            r.read = 2;
            return true;
        }
        r.file = P::get32(record + 0x1c);
    }
    for (U32 k = 0; k != peek_slots; ++k) {
        const PeekCached& e = c.cache[k];
        if (e.file != r.file || !content_same(e.tfw, p.id)) continue;
        content_copy(r.name, e.name[0] ? e.name : p.id, sizeof(r.name));
        content_copy(r.version, e.version, sizeof(r.version));
        content_copy(r.author, e.author, sizeof(r.author));
        r.bytes = e.bytes;
        r.read = e.bytes ? 1 : 2;
        return true;
    }
    if (c.peeking || pack_import_active) return false; // one at a time
    c.peek_ms = now();
    const U32 code = pack_import_start(p.id, true);
    if (code == P::s_busy || code == P::s_link) return false;
    if (code) {
        r.read = 2;
        return true;
    }
    c.peeking = true;
    c.peek_row = i;
    return false;
}
// The peek ended: its facts kept (a .tfw it cannot read too, as unreadable: not read again this boot).
static void content_peeked() {
    ContentPage& c = content;
    c.peeking = false;
    PeekCached& e = c.cache[c.cache_next];
    c.cache_next = c.cache_next + 1 == peek_slots ? 0 : c.cache_next + 1;
    const bool ok = pack_peek.done && !pack_peek.status;
    content_copy(e.tfw, pack_peek.tfw, sizeof(e.tfw));
    e.file = c.peek_row < c.actual.count ? c.rows[c.peek_row].file : 0;
    content_copy(e.name, ok ? pack_peek.name : "", sizeof(e.name));
    content_copy(e.version, ok ? pack_peek.version : "", sizeof(e.version));
    content_copy(e.author, ok ? pack_peek.author : "", sizeof(e.author));
    e.bytes = ok ? pack_peek.bytes : 0;
    if (c.peek_row < c.actual.count && content_same(c.actual.packs[c.peek_row].id, pack_peek.tfw))
        content_read_tfw(c.peek_row);
#if defined(XYF_MENU_LOG)
    menu_log_event("content: read", pack_peek.tfw, ok ? "" : "cannot");
#endif
}
// The rows as the menu shows them (every pass: a save shows at once), the selected pack's facts, the disk figure.
static bool content_rows(xmenu::State& s) {
    namespace mi = xy_forever::mods_io;
    ContentPage& c = content;
    const bool official = mi::pack_base_official();
    xpk::Cost costs[xpk::max_packs];
    U32 count = 0, n = 0;
    bool changed = false;
    for (U32 i = 0; i != c.actual.count; ++i) {
        const xpk::Pack& p = c.actual.packs[i];
        if (p.kind == xpk::k_firmware) continue;
        const bool marked = mi::pack_marked(p.id) || (p.source[0] && mi::pack_marked(p.source));
        const bool on = mi::pack_wanted(p.id, p.source, p.kind == xpk::k_enabled);
        // A .tfw here is a teenage engineering sound pack (pack_scan sets firmware apart): every official firmware's.
        const bool runs = p.kind == xpk::k_archive || p.runs_official;
        costs[n].kind = p.kind;
        costs[n].on = on;
        costs[n].marked = marked;
        costs[n].bytes = c.rows[i].bytes;
        costs[n].file = c.rows[i].file;
        ++n;
        if (marked || count == xmenu::max_packs) continue;
        const uint8_t f =
            uint8_t((on ? xmenu::pf_on : 0) | xmenu::pf_ours | (runs && official ? 0 : xmenu::pf_unavailable) |
                    (mi::pack_changing(i) ? xmenu::pf_changes : 0)); // #293: the changes list's row
        if (c.shown[count] != i || c.flags[count] != f) changed = true;
        c.shown[count] = i;
        c.flags[count] = f;
        c.names[count] = c.rows[i].name;
        ++count;
    }
    if (count != s.pack_count || !s.pack_ready) changed = true;
    s.pack_count = count;
    s.pack_ready = true; // read (a library read, menu::start, clears it: home's value comes back with the rows)
    if (s.pack_selected >= count) s.pack_selected = count ? count - 1 : 0;
    s.pack_names = c.names;
    s.pack_flags = c.flags;
    s.pack_facts = c.facts;
    s.pack_frees = 0;
    if (count) { // the selected pack's facts, and the space its delete frees (a .tfw's own, else its unpacked size)
        const U32 i = c.shown[s.pack_selected];
        const ContentRow& r = c.rows[i];
        const xpk::Pack& p = c.actual.packs[i];
        if (r.bytes) xpk::size_text(c.size, xpk::kib(r.bytes));
        else content_copy(c.size, r.read ? "unknown" : "reading...", sizeof(c.size));
        const U32 frees = p.kind == xpk::k_archive ? r.file : r.bytes;
        if (frees) {
            xpk::size_text(c.frees, xpk::kib(frees));
            s.pack_frees = c.frees;
        }
        c.facts[0] = c.size;
        c.facts[1] = p.kind == xpk::k_archive || p.runs_official ? "official firmware" : "unknown";
        c.facts[2] = r.version[0] ? r.version : "-";
        c.facts[3] = r.author[0] ? r.author : "-";
    }
    char disk[sizeof(c.disk)]; // "2087.4 MiB free" (after the next boot)
    disk[0] = 0;
    c.refusal[0] = 0;
    if (c.free_known) {
        const uint32_t short_kib = xpk::disk_short(c.free_kib, costs, n);
        xpk::size_text(disk, xpk::disk_after(c.free_kib, costs, n));
        if (short_kib) { // #293 (B7): "Too little space for the packs: 120.0 MiB short."
            char size[16];
            xpk::size_text(size, short_kib);
            const char* const parts[3] = {"Too little space for the packs: ", size, " short."};
            U32 at = 0;
            for (U32 k = 0; k != 3; ++k)
                for (const char* t = parts[k]; *t && at + 1 < sizeof(c.refusal); ++t) c.refusal[at++] = *t;
            c.refusal[at] = 0;
        }
        U32 at = text_bytes(disk);
        for (const char* t = " free"; *t && at + 1 < sizeof(disk); ++t) disk[at++] = *t;
        disk[at] = 0;
    }
    if (!content_same(disk, c.disk)) {
        content_copy(c.disk, disk, sizeof(c.disk));
        changed = true;
    }
    s.disk_text = c.disk;
    s.disk_short = c.refusal[0] != 0;
    return changed;
}
// A key's save (State::pack_op): knob 2's on/off, SHIFT + m3's every pack, a hold's delete mark.
static bool content_save(xmenu::State& s) {
    namespace mi = xy_forever::mods_io;
    ContentPage& c = content;
    const U32 op = s.pack_op;
    if (!op || !s.pack_ready) return false;
    U32 code = P::s_ok;
    const char* done = 0;
    if (op == xmenu::pack_op_all) { // every pack on (that runs here), or off when all are on
        bool all = true;
        for (U32 r = 0; r != s.pack_count; ++r)
            if (!(s.pack_flags[r] & (xmenu::pf_on | xmenu::pf_unavailable))) all = false;
        for (U32 r = 0; r != s.pack_count && !code; ++r) {
            const uint8_t f = s.pack_flags[r];
            if (all ? !(f & xmenu::pf_on) : (f & (xmenu::pf_on | xmenu::pf_unavailable)) != 0) continue;
            code = mi::pack_save(all ? mi::pack_off : mi::pack_on, c.actual.packs[c.shown[r]].id);
        }
        done = all ? "All off from the next boot." : "All on from the next boot.";
    } else if (s.pack_selected < s.pack_count) {
        const uint8_t f = s.pack_flags[s.pack_selected];
        const char* id = c.actual.packs[c.shown[s.pack_selected]].id;
        const U32 what = op == xmenu::pack_op_delete ? U32(mi::pack_delete) :
                         (f & xmenu::pf_on)          ? U32(mi::pack_off) :
                                                       U32(mi::pack_on);
        code = mi::pack_save(what, id);
        done = what == mi::pack_delete ? "Deleted at the next boot." : 0;
#if defined(XYF_MENU_LOG)
        if (!code)
            menu_log_event(what == mi::pack_delete ? "content: delete" :
                           what == mi::pack_on     ? "content: on" :
                                                     "content: off",
                           id);
#endif
    }
    if (code == P::s_busy && ++c.busy_passes < 400) return false; // the record not read yet: the next passes
    c.busy_passes = 0;
    s.pack_op = xmenu::pack_op_none;
    s.pack_result = code == P::s_ok        ? done :
                    code == P::s_busy      ? "Busy: try again." :
                    code == P::s_state     ? "No firmware to save it for." :
                    code == P::s_too_large ? "Too many packs to save." :
                                             "Cannot save the pack change.";
    return true;
}
// One pass (settings_view's): the page's reading and saves while it is on screen; a peek's end at any time. True when
// anything shown changed.
static bool content_step(xmenu::State& s) {
    ContentPage& c = content;
    bool changed = false;
    if (c.peeking && !pack_import_active) { // a .tfw's facts came in (also once the page was left)
        content_peeked();
        changed = true;
    }
    // #293: off the page too, the packs are read once (and again after a boot plan ran) for the changes list and the
    // disk refusal: at home and on Changes, a request at most every 500 ms, never while a plan runs.
    const bool page = s.screen == xmenu::Screen::content || s.screen == xmenu::Screen::pack;
    if (xy_forever::mods_io::converging()) {
        c.stale = true;
        return changed;
    }
    if (!page &&
        ((s.screen != xmenu::Screen::main && s.screen != xmenu::Screen::changes) ||
         (s.storage != xmenu::storage_ready && s.storage != xmenu::storage_unknown) || now() - c.peek_ms < 500u))
        return changed || (c.scanned && content_rows(s));
    if (s.pack_reload) {
        s.pack_reload = false;
        c.scanned = s.pack_ready = false;
        s.pack_note = 0; // the page says "reading"
        changed = true;
    }
    // stale: a plan or a host save (content_stale) changed the packs: read them again, the last reading kept until then
    if (!c.scanned || c.stale) {
        if (!menu_link::usb_idle() || page_busy() || closing) return changed;
        if (!page) c.peek_ms = now(); // (the background's pace)
        if (!a_serving()) {
            if (!page) return changed;
            s.pack_ready = true;
            s.pack_note = "Storage unavailable.";
            return true;
        }
        c.stale = false;
        content_scan(s);
        changed = true;
    } else {
        // One pack's facts per pass. a_serving() asks A back with a command item: only when a row is left to read,
        // no peek runs or waits and no job owns A (a write entry's command, sent just before, would be undone by it).
        U32 i = 0;
        while (i != c.actual.count && c.rows[i].read) ++i;
        if (i != c.actual.count && !c.peeking && !pack_import_active && now() - c.peek_ms >= 500u &&
            menu_link::usb_idle() && !closing && !page_busy() && a_serving()) {
            if (c.actual.packs[i].kind != xpk::k_archive) {
                content_read_pack(i);
                changed = true;
            } else if (content_read_tfw(i)) changed = true;
        }
    }
    if (page && content_save(s)) changed = true;
    if (content_rows(s)) changed = true;
    return changed;
}
const xpk::Actual* content_packs(const char* const*& names) {
    names = content.by_pack;
    return content.scanned && !content.failed ? &content.actual : nullptr;
}
const char* disk_refusal() { return content.scanned && content.refusal[0] ? content.refusal : nullptr; }
void content_stale() { content.stale = true; }
