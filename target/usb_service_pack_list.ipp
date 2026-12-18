// Part of usb_service_settings.ipp (the product): the Content page (#292; xyf_menu.hpp Screen::content, Screen::pack).
// Every pack on the device as one list, toggled as the Mods page toggles: a .tfw in the inbox and an imported pack
// look the same (a .tfw shows its pack's real name once read). Opening the page reads what is on the device
// (pack_scan, the boot plan's own reading: bounded requests, #416 a step a pass, the page drawn first) and the free
// disk (statfs); then, one pack per pass, its facts: an imported pack's manifest.json (name, version, author) and
// record (bytes=, runs_on=); a .tfw's from the import's admission alone (pack_import_start's peek: the ZIP directory
// at its tail and the manifest member), in the background. A key's change is a save (mods_io pack_save: on, off or
// the delete mark), applied by the next boot's plan; the row's on/off and the disk figure follow at once. #413: a pack
// marked for deletion stays listed, marked, until the next boot deletes it; m4 again (or its Changes row) undoes it.
// #425: one pack is one row, by its folder (the manifest's). A .tfw whose pack is on the device already (imported,
// unrecorded in content/dlc, or another .tfw's: xpk::duplicate) has no row: the menu removes it quietly when idle.
// What a .tfw holds is read once: its peek's facts are kept on the device (inbox-packs.json, by the identity its
// header declares and its size), so no boot reads the inbox's archives again. #424: a pack in content/dlc without our
// records is on until turned off (saved in the off list: the next boot takes it over, then turns it off) and can be
// deleted as any pack.
namespace xmenu = xyf::menu;
struct ContentRow {
    char name[32], version[12], author[24];
    char folder[xpk::name_bytes]; // a .tfw's pack folder, once read ("" not known)
    U32 bytes, file; // unpacked size (its record's bytes=, or the .tfw's members), the .tfw's own size; 0 unknown
    uint8_t read;  // its facts: 0 not read yet, 1 read, 2 cannot be read
    uint8_t keyed; // a .tfw's identity: 0 not read yet, 1 read (key), 2 none (no content pack header)
    uint8_t key[8]; // the first 8 bytes of the ciphertext SHA-256 its header declares (xpk::tfw_identity)
};
// #425: a .tfw's facts as its peek read them (bytes 0: it cannot be read), by its identity and size. inbox-packs.json
// (docs/storage/native-json/device-records.md) keeps them for the .tfw files in the inbox.
struct InboxFact {
    uint8_t key[8];
    U32 file, bytes;
    char folder[xpk::name_bytes], name[32], version[12], author[24];
};
static const U32 inbox_slots = 8, inbox_text_bytes = 2304, inbox_pool = 6 + 9 * inbox_slots;
static const char inbox_path[] = "/yaffs2/xy-forever/inbox-packs.json";
static const char inbox_old[] = "/yaffs2/xy-forever/inbox-packs.json.old";
static const char inbox_part[] = "/yaffs2/xy-forever/inbox-packs.json.part";
struct ContentPage {
    xpk::Actual lists[2]; // pack_scan's: the one shown (front) and, #416: the next one while it is read in steps
    U32 front;
    ContentRow rows[xpk::max_packs];
    const char* folders[xpk::max_packs]; // #425: rows[i].folder by the scan's index (xpk::duplicate)
    bool gone[xpk::max_packs];           // marked for deletion, by the scan's index (content_rows)
    U32 shown[xmenu::max_packs]; // the menu's row i: actual.packs[shown[i]] (no duplicate)
    const char* names[xmenu::max_packs];
    uint8_t flags[xmenu::max_packs];
    const char* facts[xmenu::pack_facts_count];
    char size[16], disk[40], refusal[56];
    const char* by_pack[xpk::max_packs]; // #293: rows[i].name by the scan's index (the changes list's names)
    U32 free_kib, peek_row, peek_ms, busy_passes, peek_file, kept, kept_next, drops;
    bool scanned, free_known, peeking, failed, stale;
    uint8_t inbox;      // inbox-packs.json: 0 not read yet, 1 read (kept), 2 a fact to write, 3 its write runs
    uint8_t waiting;    // #425: A's answer awaited (content_window): 1 its write window opened, 2 a removal
    U32 dropping;       // the removal's row
    uint8_t peek_key[8], peek_keyed;
    U32 inbox_job;
    InboxFact kept_facts[inbox_slots];
};
static ContentPage content __attribute__((section(".data"))) = {};
__attribute__((always_inline)) inline xpk::Actual& shown_packs() { return content.lists[content.front]; }

static void content_copy(char* out, const char* in, U32 room) {
    U32 n = 0;
    for (; in[n] && n + 1 < room; ++n) out[n] = in[n];
    out[n] = 0;
}
static bool content_same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
static bool key_same(const uint8_t* a, const uint8_t* b) {
    for (U32 i = 0; i != 8; ++i)
        if (a[i] != b[i]) return false;
    return true;
}
// #416: a rescan (after any write on the device) keeps what each row showed of a pack still listed, its name rather
// than its file's, while its facts are read again (one row each 500 ms): the rows of the last reading moved to where
// their packs are now. The last reading's rows on the stack (as inbox_load's text): not inlined, so the frame is gone
// before the scan's next request. Byte by byte: no memcpy in the module.
__attribute__((noinline)) static void content_carry(const xpk::Actual& was, const xpk::Actual& now) {
    ContentPage& c = content;
    ContentRow old[xpk::max_packs];
    const U32 n = was.count < xpk::max_packs ? was.count : xpk::max_packs;
    for (U32 j = 0; j != n; ++j) {
        const uint8_t* from = reinterpret_cast<const uint8_t*>(&c.rows[j]);
        uint8_t* to = reinterpret_cast<uint8_t*>(&old[j]);
        for (U32 b = 0; b != sizeof(ContentRow); ++b) to[b] = from[b];
    }
    for (U32 i = 0; i != now.count; ++i) {
        const xpk::Pack& p = now.packs[i];
        ContentRow& r = c.rows[i];
        // The same file, or the same folder (a pack turned on or off moves between retained and enabled).
        const bool file = p.kind == xpk::k_archive || p.kind == xpk::k_firmware;
        U32 j = 0;
        while (j != n && !(file == (was.packs[j].kind == xpk::k_archive || was.packs[j].kind == xpk::k_firmware) &&
                           content_same(was.packs[j].id, p.id)))
            ++j;
        if (j != n && old[j].read == 1) {
            const uint8_t* from = reinterpret_cast<const uint8_t*>(&old[j]);
            uint8_t* to = reinterpret_cast<uint8_t*>(&r);
            for (U32 b = 0; b != sizeof(ContentRow); ++b) to[b] = from[b];
        } else {
            content_copy(r.name, p.id, sizeof(r.name));
            r.version[0] = r.author[0] = r.folder[0] = 0;
            r.bytes = r.file = 0;
        }
        r.keyed = 0;
        // never listed: a firmware; #425 a .tfw imported already (a duplicate: nothing to read)
        r.read = p.kind == xpk::k_firmware || (p.kind == xpk::k_archive && xpk::imported(now, p.id)) ? 1 : 0;
    }
}
// The packs read (pack_scan, a step a pass: false until it ends; the last reading stays shown until then), the rows set.
static bool content_scan(xmenu::State& s) {
    ContentPage& c = content;
    const U32 code = pack_scan(c.lists[c.front ^ 1u]);
    if (code == P::s_busy) return false;
    c.front ^= 1u;
    xpk::Actual& actual = shown_packs();
    c.scanned = true;
    c.failed = code != 0;
    s.pack_ready = true;
    s.pack_note = code ? "Can't read content packs." : 0;
    if (code) actual.count = 0;
    else xy_forever::mods_io::pack_marks_tidy(actual); // a mark whose pack is gone goes
    for (U32 i = 0; i != xpk::max_packs; ++i) {
        c.by_pack[i] = c.rows[i].name;
        c.folders[i] = c.rows[i].folder;
    }
    content_carry(c.lists[c.front ^ 1u], actual);
    uint8_t space[file_client::space_bytes]; // the free disk now (storage.space's figure)
    const auto r = file_client::statfs("/yaffs2", space);
    c.free_known = !r.outcome && !r.value && P::get32(space);
    if (c.free_known) {
        U32 hi = 0, lo = 0;
        storage_space_product(P::get32(space), P::get32(space + 8), hi, lo);
        c.free_kib = hi >= 0x400u ? 0xffffffffu : (lo >> 10) | (hi << 22);
    }
    return true;
}
// An imported pack's facts: its manifest (what teenage engineering's sound packs carry) and its record.
static void content_read_pack(U32 i) {
    ContentPage& c = content;
    const xpk::Pack& p = shown_packs().packs[i];
    ContentRow& r = c.rows[i];
    char path[file_engine::max_path], json[512], source[xpk::name_bytes];
    uint32_t got = 0;
    r.read = 1;
    if (join(path, p.kind == xpk::k_retained ? kept_packs : live_packs, "/", p.id) &&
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
// #425: inbox-packs.json read into kept_facts (absent or unreadable: none kept). s_ok, else s_link or s_busy: again.
static U32 inbox_load() {
    namespace json = xyf_core::json;
    ContentPage& c = content;
    char text[inbox_text_bytes + 1];
    uint32_t got = 0;
    U32 code =
        file_client::read_file(inbox_path, 0, false, reinterpret_cast<uint8_t*>(text), inbox_text_bytes, got, mounted);
    if (code == P::s_not_found)
        code = file_client::read_file(inbox_old, 0, false, reinterpret_cast<uint8_t*>(text), inbox_text_bytes, got,
                                      mounted);
    if (code == P::s_link || code == P::s_busy) return code;
    c.kept = c.kept_next = 0;
    c.inbox = 1;
    if (code != P::s_ok) return P::s_ok;
    json_t pool[inbox_pool];
    const json::Document d = json::parse_in_place(text, got, pool, inbox_pool, json::inbox_packs_schema);
    const json_t* list = d.status == json::ok ? json::get(d.root, "packs") : 0;
    if (!list || json_getType(list) != JSON_ARRAY) return P::s_ok;
    for (const json_t* e = json_getChild(list); e && c.kept != inbox_slots; e = json_getSibling(e)) {
        InboxFact& f = c.kept_facts[c.kept];
        const char* id = json::text_field(e, "id", 16);
        uint32_t file = 0, bytes = 0;
        if (!id || !json::unsigned_value(json::get(e, "size"), file) ||
            !json::unsigned_value(json::get(e, "bytes"), bytes))
            continue;
        U32 n = 0;
        for (; n != 16; ++n) {
            const int h = hex_digit(uint8_t(id[n]));
            if (h < 0) break;
            f.key[n >> 1] = uint8_t(n & 1 ? f.key[n >> 1] | h : h << 4);
        }
        if (n != 16 || id[16]) continue;
        const char* const fields[4] = {"folder", "name", "version", "author"};
        char* const outs[4] = {f.folder, f.name, f.version, f.author};
        const U32 rooms[4] = {sizeof(f.folder), sizeof(f.name), sizeof(f.version), sizeof(f.author)};
        for (U32 k = 0; k != 4; ++k) {
            const char* v = json::text_field(e, fields[k], rooms[k] - 1);
            content_copy(outs[k], v ? v : "", rooms[k]);
        }
        f.file = file;
        f.bytes = bytes;
        ++c.kept;
    }
    return P::s_ok;
}
// The kept facts of the .tfw with this identity and size, or 0.
static InboxFact* inbox_find(const uint8_t* key, U32 file) {
    ContentPage& c = content;
    for (U32 k = 0; k != c.kept; ++k)
        if (c.kept_facts[k].file == file && key_same(c.kept_facts[k].key, key)) return &c.kept_facts[k];
    return 0;
}
// #418: a .tfw's pack name from its kept facts (inbox-packs.json, read first if the page has not), for the boot plan's
// step label (usb_service.hpp pack_title): its size and identity read as content_read_tfw reads them. False: no kept
// name (not peeked yet, or unreadable), out "".
bool inbox_name(const char* tfw, char* out, U32 room) {
    ContentPage& c = content;
    out[0] = 0;
    if (!c.inbox && inbox_load() != P::s_ok) return false;
    char path[file_engine::max_path];
    uint8_t record[file_client::record_bytes], head[xpk::identity_head], digest[32];
    uint32_t got = 0;
    if (!join(path, inbox_packs, "/", tfw)) return false;
    if (file_client::mount_ready(mounted) != P::s_ok) return false; // (stat is a raw request)
    const file_client::Reply st = file_client::stat(path, record);
    if (st.outcome || st.value || file_client::read_file(path, 0, true, head, sizeof(head), got, mounted) != P::s_ok ||
        !xpk::tfw_identity(head, got, digest))
        return false;
    const InboxFact* f = inbox_find(digest, P::get32(record + 0x1c));
    if (!f || !f->name[0]) return false;
    content_copy(out, f->name, room);
    return true;
}
// #425: the kept facts written (the config job: inbox-packs.json whole, .part and .old as every record), only those of
// the .tfw files the page lists now (the others are gone). s_busy: a job runs, again later.
static U32 inbox_store() {
    ContentPage& c = content;
    const xpk::Actual& a = shown_packs();
    InboxFact* const f = c.kept_facts;
    U32 n = 0;
    for (U32 k = 0; k != c.kept; ++k) { // the listed .tfw files' facts only
        bool listed = false;
        for (U32 i = 0; i != a.count && !listed; ++i)
            listed = a.packs[i].kind == xpk::k_archive && c.rows[i].keyed == 1 && c.rows[i].file == f[k].file &&
                     key_same(c.rows[i].key, f[k].key);
        if (!listed) continue;
        if (n != k) f[n] = f[k];
        ++n;
    }
    char text[inbox_text_bytes];
    xyf_core::json::Writer w;
    w.begin(text, sizeof(text), xyf_core::json::inbox_packs_schema);
    w.raw(",\"packs\":[");
    for (U32 k = 0; k != n; ++k) {
        char id[17];
        for (U32 i = 0; i != 8; ++i) {
            id[2 * i] = "0123456789abcdef"[f[k].key[i] >> 4];
            id[2 * i + 1] = "0123456789abcdef"[f[k].key[i] & 15];
        }
        id[16] = 0;
        w.raw(k ? ",{\"id\":\"" : "{\"id\":\"");
        w.raw(id);
        w.raw("\"");
        w.number("size", f[k].file);
        w.text("folder", f[k].folder);
        w.text("name", f[k].name);
        w.text("version", f[k].version);
        w.text("author", f[k].author);
        w.number("bytes", f[k].bytes);
        w.raw("}");
    }
    w.raw("]");
    const U32 bytes = w.end();
    if (!bytes) return P::s_too_large;
    const U32 code = config_begin(text, bytes, "", inbox_path, inbox_old, inbox_part);
    if (code == P::s_ok) {
        c.kept = c.kept_next = n;
        JobView v;
        job_view(v);
        c.inbox_job = v.id;
    }
    return code;
}
static void content_fill(ContentRow& r, const InboxFact& f, const char* id) {
    content_copy(r.name, f.name[0] ? f.name : id, sizeof(r.name));
    content_copy(r.version, f.version, sizeof(r.version));
    content_copy(r.author, f.author, sizeof(r.author));
    content_copy(r.folder, f.folder, sizeof(r.folder));
    r.bytes = f.bytes;
    r.read = f.bytes ? 1 : 2;
}
// A .tfw's facts: kept (inbox-packs.json), else its peek started (in the background). True when the row changed.
static bool content_read_tfw(U32 i) {
    ContentPage& c = content;
    const xpk::Pack& p = shown_packs().packs[i];
    ContentRow& r = c.rows[i];
    if (!r.keyed) { // its own size and its identity (the kept facts' key): a stat and its header's first bytes
        char path[file_engine::max_path];
        uint8_t record[file_client::record_bytes], head[xpk::identity_head];
        uint32_t got = 0;
        if (!join(path, inbox_packs, "/", p.id)) {
            r.read = 2;
            return true;
        }
        const file_client::Reply st = file_client::stat(path, record);
        if (st.outcome || st.value ||
            file_client::read_file(path, 0, true, head, sizeof(head), got, mounted) != P::s_ok) {
            r.read = 2;
            return true;
        }
        uint8_t digest[32];
        r.file = P::get32(record + 0x1c);
        r.keyed = xpk::tfw_identity(head, got, digest) ? 1 : 2;
        for (U32 k = 0; k != 8; ++k) r.key[k] = digest[k];
        return false; // the lookup or the peek: the next pass
    }
    if (r.keyed == 1)
        if (const InboxFact* f = inbox_find(r.key, r.file)) {
            content_fill(r, *f, p.id);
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
    c.peek_file = r.file;
    c.peek_keyed = r.keyed;
    for (U32 k = 0; k != 8; ++k) c.peek_key[k] = r.key[k];
    return false;
}
// The peek ended: its facts kept (a .tfw it cannot read too, as unreadable: not read again), written when the page
// is idle (inbox-packs.json). A peek that did not end with the archive's own answer (the link, a busy window) keeps
// nothing: the next reading peeks it again.
static void content_peeked() {
    ContentPage& c = content;
    c.peeking = false;
    const U32 status = pack_peek.done ? pack_peek.status : U32(P::s_link);
    const bool ok = !status, kept = ok || status == P::s_image || status == P::s_crc || status == P::s_unsupported;
    const xpk::Actual& a = shown_packs();
    const bool same = c.peek_row < a.count && content_same(a.packs[c.peek_row].id, pack_peek.tfw);
    if (kept && c.peek_keyed == 1) {
        InboxFact* f = inbox_find(c.peek_key, c.peek_file);
        if (!f) { // a free slot, else the next one in turn
            const U32 k = c.kept < inbox_slots ? c.kept++ : c.kept_next;
            c.kept_next = k + 1 == inbox_slots ? 0 : k + 1;
            f = &c.kept_facts[k];
        }
        for (U32 k = 0; k != 8; ++k) f->key[k] = c.peek_key[k];
        f->file = c.peek_file;
        content_copy(f->folder, ok ? pack_peek.folder : "", sizeof(f->folder));
        content_copy(f->name, ok ? pack_peek.name : "", sizeof(f->name));
        content_copy(f->version, ok ? pack_peek.version : "", sizeof(f->version));
        content_copy(f->author, ok ? pack_peek.author : "", sizeof(f->author));
        f->bytes = ok ? pack_peek.bytes : 0;
        if (c.inbox == 1) c.inbox = 2;
        if (same) content_fill(c.rows[c.peek_row], *f, pack_peek.tfw);
    } else if (same) c.rows[c.peek_row].read = 2;
#if defined(XYF_MENU_LOG)
    menu_log_event("content: read", pack_peek.tfw, ok ? pack_peek.folder : "cannot");
#endif
}
// The rows as the menu shows them (every pass: a save shows at once), the selected pack's facts, the disk figure.
static bool content_rows(xmenu::State& s) {
    namespace mi = xy_forever::mods_io;
    ContentPage& c = content;
    xpk::Cost costs[xpk::max_packs];
    U32 count = 0, n = 0;
    bool changed = false;
    for (U32 i = 0; i != shown_packs().count; ++i) {
        const xpk::Pack& p = shown_packs().packs[i];
        c.gone[i] = p.kind != xpk::k_firmware && (mi::pack_marked(p.id) || (p.source[0] && mi::pack_marked(p.source)));
    }
    for (U32 i = 0; i != shown_packs().count; ++i) {
        const xpk::Pack& p = shown_packs().packs[i];
        if (p.kind == xpk::k_firmware) continue;
        // #425: a .tfw whose pack is here already: no row, and its file goes (content_drop: the disk figure frees it)
        const bool duplicate = xpk::duplicate(shown_packs(), i, c.folders, c.gone);
        const bool on = p.kind == xpk::k_foreign ? !mi::pack_found_off(p.id) : // #424: on until turned off
                                                   mi::pack_wanted(p.id, p.source, p.kind == xpk::k_enabled);
        costs[n].kind = p.kind;
        costs[n].on = on;
        costs[n].marked = c.gone[i] || duplicate;
        costs[n].bytes = c.rows[i].bytes;
        costs[n].file = c.rows[i].file;
        ++n;
        if (duplicate || count == xmenu::max_packs) continue;
        const uint8_t f = uint8_t((c.gone[i] ? xmenu::pf_marked :
                                   on        ? xmenu::pf_on :
                                               0) |
                                  (xpk::runs(p) ? 0 : xmenu::pf_unavailable) |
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
    if (count) { // the selected pack's facts
        const U32 i = c.shown[s.pack_selected];
        const ContentRow& r = c.rows[i];
        const xpk::Pack& p = shown_packs().packs[i];
        if (r.bytes) xpk::size_text(c.size, xpk::kib(r.bytes));
        else content_copy(c.size, r.read ? "unknown" : "reading...", sizeof(c.size));
        c.facts[0] = c.size;
        c.facts[1] = xpk::runs(p) ? "official firmware" : "unknown";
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
// A key's save (State::pack_op): knob 2's on/off, SHIFT + m3's every pack, m4's delete mark (or its undo: keep, by
// either name, as the Changes row's undo).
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
            const xpk::Pack& p = shown_packs().packs[c.shown[r]];
            code = mi::pack_save(all ? mi::pack_off : mi::pack_on, p.id, p.kind == xpk::k_foreign);
        }
    } else if (s.pack_selected < s.pack_count) {
        const uint8_t f = s.pack_flags[s.pack_selected];
        const xpk::Pack& p = shown_packs().packs[c.shown[s.pack_selected]];
        const U32 what = op == xmenu::pack_op_delete ? U32(mi::pack_delete) :
                         op == xmenu::pack_op_keep   ? U32(mi::pack_keep) :
                         (f & xmenu::pf_on)          ? U32(mi::pack_off) :
                                                       U32(mi::pack_on);
        code = mi::pack_save(what, p.id, p.kind == xpk::k_foreign);
        if (!code && what == mi::pack_keep && p.source[0] && mi::pack_marked(p.source))
            code = mi::pack_save(what, p.source);
#if defined(XYF_MENU_LOG)
        if (!code)
            menu_log_event(what == mi::pack_delete ? "content: delete" :
                           what == mi::pack_keep   ? "content: keep" :
                           what == mi::pack_on     ? "content: on" :
                                                     "content: off",
                           p.id);
#endif
    }
    if (code == P::s_busy && ++c.busy_passes < 400) return false; // the record not read yet: the next passes
    c.busy_passes = 0;
    s.pack_op = xmenu::pack_op_none;
    s.pack_result = code == P::s_ok ? nullptr : // #413: the rows and the header show what changed
                        code == P::s_busy  ? "Busy: try again." :
                    code == P::s_state     ? "No firmware to save it for." :
                    code == P::s_too_large ? "Too many packs to save." :
                                             "Can't save the pack change.";
    return true;
}
// #425: a .tfw whose pack is on the device already (xpk::duplicate) removed, one per call, as the reading's requests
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
    while (i != a.count && !xpk::duplicate(a, i, c.folders, c.gone)) ++i;
    return i;
}
// A's write window entered for the facts' write or a removal (writes_due: closed after it).
static bool content_writes() {
    if (file_client::mount_ready(mounted) != P::s_ok || enter_writes() != P::s_ok) return false;
    storage_used = 1;
    writes_due = 1;
    writes_ms = now();
    return true;
}
// The removal's end: A's answer (r), the window closed (the inbox only: no catalog fetch), the rows read again.
static void content_dropped(const file_client::Reply& r) {
    ContentPage& c = content;
    const bool failed = r.outcome || r.value < 0;
    if (failed) ++c.drops;
    const xpk::Actual& a = shown_packs();
    const U32 same = failed ? a.count : xpk::duplicate_of(a, c.dropping, c.folders, c.gone);
    if (same != a.count)
        xy_forever::mods_io::pack_found_as(a.packs[c.dropping].id, a.packs[same].id); // #470: the upload asked it on
#if defined(XYF_MENU_LOG)
    menu_log_event("content: removed", shown_packs().packs[c.dropping].id, failed ? "failed" : "");
#endif
    settle_quiet = 1;
    settle_begin();
    c.stale = true;
}
// #425: the unlink left out (A frees a large file's chunks, 148 ms for 226 MB, and its first change opens its write
// window, 160 ms), so the menu loop goes on meanwhile; content_window collects A's answer.
static void content_drop(U32 i) {
    ContentPage& c = content;
    char path[file_engine::max_path];
    c.dropping = i;
    if (!join(path, inbox_packs, "/", shown_packs().packs[i].id) || !content_writes()) {
        content_dropped({file_client::refused, 0, 0});
        return;
    }
    const file_client::Reply r = file_client::unlink_start(path);
    if (r.outcome) content_dropped(r);
    else c.waiting = 2;
}
// #425: the facts' write starts with A's write window opened without waiting in it (A's first change opens it, 160 ms
// in one menu loop pass; the content switch's way, 193), then the config job writes once A answered.
static void content_open() {
    ContentPage& c = content;
    if (!content_writes()) {
        c.inbox = 1; // the facts stay in RAM (the next boot reads the .tfw again)
        return;
    }
    if (file_client::mkdir_start(window_folder).outcome) {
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
// One pass (settings_view's): the page's reading and saves while it is on screen; a peek's end at any time. True when
// anything shown changed.
static bool content_step(xmenu::State& s) {
    ContentPage& c = content;
    bool changed = false;
    if (c.peeking && !pack_import_active) { // a .tfw's facts came in (also once the page was left)
        content_peeked();
        changed = true;
    }
    if (c.waiting) {
        content_window();
        c.peek_ms = now();
        return changed || (c.scanned && content_rows(s));
    }
    // #293: off the page too, the packs are read once (and again after a boot plan ran) for the changes list and the
    // disk refusal: at home and on Changes, a request at most every 500 ms, never while a plan runs.
    const bool page = s.screen == xmenu::Screen::content || s.screen == xmenu::Screen::pack;
    if (xy_forever::mods_io::converging()) {
        c.stale = true;
        return changed;
    }
    const bool running = pack_scanning.into == &c.lists[c.front ^ 1u]; // #416: a scan's next step
    if (!page && ((s.screen != xmenu::Screen::main && s.screen != xmenu::Screen::changes) ||
                  (s.storage != xmenu::storage_ready && s.storage != xmenu::storage_unknown) ||
                  (now() - c.peek_ms < 500u && !running)))
        return changed || (c.scanned && content_rows(s));
    if (s.pack_reload) {
        s.pack_reload = false;
        if (s.pack_ready && c.scanned) c.stale = true; // a rescan: its rows stay until they are read again
        else { // the page opened: it says "reading"
            c.scanned = s.pack_ready = false;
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
            s.pack_note = "Storage unavailable.";
            return true;
        }
        if (content_scan(s)) {
            c.stale = false;
            changed = true;
        } else if (!c.scanned) return changed; // reading (the last reading, when there is one, stays and takes keys)
    } else {
        // One pack's facts per pass. a_serving() asks A back with a command item: only when a row is left to read,
        // no peek runs or waits and no job owns A (a write entry's command, sent just before, would be undone by it).
        // #425: inbox-packs.json read first (once a boot); once every row is read, a new fact written, then a
        // duplicate .tfw removed.
        U32 i = 0;
        while (i != shown_packs().count && c.rows[i].read) ++i;
        if (c.inbox == 3) { // the write's end (failed: the facts stay in RAM; the next boot peeks again)
            JobView v;
            job_view(v);
            if (v.id != c.inbox_job || v.state != 1) c.inbox = 1;
        }
        const U32 count = shown_packs().count;
        const U32 dup = i == count && c.inbox != 2 ? content_duplicate() : count;
        if (!c.peeking && !pack_import_active && now() - c.peek_ms >= 500u && menu_link::usb_idle() && !closing &&
            !page_busy() && (i != count || c.inbox == 2 || dup != count) && a_serving()) {
            if (!c.inbox) {
                inbox_load();
                c.peek_ms = now();
            } else if (i != count) {
                if (shown_packs().packs[i].kind != xpk::k_archive) {
                    content_read_pack(i);
                    changed = true;
                } else if (content_read_tfw(i)) changed = true;
            } else if (c.inbox == 2) {
                content_open();
                c.peek_ms = now();
            } else {
                content_drop(dup);
                c.peek_ms = now();
            }
        }
    }
    if (page && content_save(s)) changed = true;
    if (content_rows(s)) changed = true;
    return changed;
}
const xpk::Actual* content_packs(const char* const*& names) {
    names = content.by_pack;
    return content.scanned && !content.failed ? &shown_packs() : nullptr;
}
const char* disk_refusal() { return content.scanned && content.refusal[0] ? content.refusal : nullptr; }
void content_stale() { content.stale = true; }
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
    if (join(path, inbox_packs, "/", name)) inbox_put(path);
}
