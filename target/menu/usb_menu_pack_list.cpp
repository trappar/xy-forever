// XY Forever USB service (usb_menu.hpp): the Sound packs page: its rows and scan.
#include "menu/usb_menu_pack_list.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_reports.hpp"
namespace xy_forever { namespace usb_menu {
// Every pack on the device as one list, each toggled on or off: a .tfw in the inbox and an imported pack
// look the same (a .tfw shows its pack's real name once read). Opening the page reads what is on the device
// (pack_scan, the boot plan's own reading: bounded requests, a step a pass, the page drawn first) and the free
// disk (statfs); then, one pack per pass, its facts: an imported pack's manifest.json (name, version, author) and
// record (bytes=, runs_on=); a .tfw's from the import's admission alone (pack_import_start's peek: the ZIP directory
// at its tail and the manifest member), in the background. A key's change is a save (mods_io pack_save: on, off or
// the delete mark), applied by the next boot's plan; the row's on/off and the disk figure follow at once. A pack
// marked for deletion stays listed, marked, until the next boot deletes it; m2 again (or its row on Review) undoes it.
// one pack is one row, by its folder (the manifest's). A .tfw whose pack is on the device already (imported,
// unrecorded in content/dlc, or another .tfw's: xpk::duplicate) has no row: the menu removes it quietly when idle.
// What a .tfw holds is read once: its peek's facts are kept on the device (inbox-packs.json, by the identity its
// header declares and its size), so no boot reads the inbox's archives again. A pack in content/dlc without our
// records is on until turned off (saved in the off list: the next boot takes it over, then turns it off) and can be
// deleted as any pack.

static const char inbox_path[] = "/yaffs2/xy-forever/inbox-packs.json";
static const char inbox_old[] = "/yaffs2/xy-forever/inbox-packs.json.old";
ContentPage content XYF_DATA = {};

static void content_copy(char* out, const char* in, U32 room) {
    U32 n = 0;
    for (; in[n] && n + 1 < room; ++n) out[n] = in[n];
    out[n] = 0;
}
static bool key_same(const uint8_t* a, const uint8_t* b) {
    for (U32 i = 0; i != 8; ++i)
        if (a[i] != b[i]) return false;
    return true;
}
// a rescan (after any write on the device) keeps what each row showed of a pack still listed, its name rather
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
                           xt::same(was.packs[j].id, p.id)))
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
        // never listed: a firmware; a .tfw imported already (a duplicate: nothing to read)
        r.read = p.kind == xpk::k_firmware || (p.kind == xpk::k_archive && xpk::imported(now, p.id)) ? 1 : 0;
    }
}
// The packs read (pack_scan, a step a pass: false until it ends; the last reading stays shown until then), the rows set.
// A reading that failed says nothing about the packs: c.failed, never a list of none.
static const U32 scan_tries = 3;
bool content_scan(xmenu::State& s) {
    ContentPage& c = content;
    const U32 code = pack_scan(c.lists[c.front ^ 1u]);
    if (code == P::s_busy) return false;
    if (code && ++c.tries < scan_tries) return false; // A may only have been slow: read again, nothing said yet
    c.tries = 0;
    c.free_known = !system_free(c.free_kib); // the free disk now (storage.space's figure); no wait after the switch:
                                             // a key in it would find the old rows over the new packs
    c.follow = s.pack_ready && s.pack_selected < s.pack_count ? &shown_packs().packs[c.shown[s.pack_selected]] : 0;
    c.front ^= 1u;
    xpk::Actual& actual = shown_packs();
    c.scanned = true;
    c.failed = code != 0;
    s.pack_ready = true;
    s.pack_note = code ? "Can't read the sound packs." : 0;
    if (code) actual.count = 0;
    else xy_forever::mods_io::pack_marks_tidy(actual); // a mark whose pack is gone goes
    for (U32 i = 0; i != xpk::max_packs; ++i) {
        c.by_pack[i] = c.rows[i].name;
        c.folders[i] = c.rows[i].folder;
    }
    content_carry(c.lists[c.front ^ 1u], actual);
    return true;
}
// An imported pack's facts: its manifest (what teenage engineering's sound packs carry) and its record.
void content_read_pack(U32 i) {
    ContentPage& c = content;
    const xpk::Pack& p = shown_packs().packs[i];
    ContentRow& r = c.rows[i];
    char path[file_engine::max_path], json[512];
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
    PackRecord record;
    pack_record_read(p.id, record);
    r.bytes = record.bytes;
}
// inbox-packs.json read into kept_facts (absent or unreadable: none kept). s_ok, else s_link or s_busy: again.
U32 inbox_load() {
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
        if (!xt::hex_bytes(id, xt::length(id), f.key, 8)) continue;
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
// a .tfw's pack name from its kept facts (inbox-packs.json, read first if the page has not), for the boot plan's
// step label (usb_menu.hpp pack_title): its size and identity read as content_read_tfw reads them. False: no kept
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
// the kept facts written (the config job: inbox-packs.json whole), only those of
// the .tfw files the page lists now (the others are gone). s_busy: a job runs, again later.
U32 inbox_store() {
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
        xt::hex_text(id, f[k].key, 8);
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
    const U32 code = config_begin(text, bytes, "", inbox_path);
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
bool content_read_tfw(U32 i) {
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
        if (file_client::mount_ready(mounted) != P::s_ok) { // (stat is a raw request) after a write: again later
            c.peek_ms = now();
            return false;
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
void content_peeked() {
    ContentPage& c = content;
    c.peeking = false;
    const U32 status = pack_peek.done ? pack_peek.status : U32(P::s_link);
    const bool ok = !status, kept = ok || status == P::s_image || status == P::s_crc || status == P::s_unsupported;
    const xpk::Actual& a = shown_packs();
    const bool same = c.peek_row < a.count && xt::same(a.packs[c.peek_row].id, pack_peek.tfw);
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
    menu_log_event("content: read", pack_peek.tfw, ok ? pack_peek.folder : "cannot");
}
// "Not enough space: free 120 MiB more."
void short_text(U32 short_kib) {
    ContentPage& c = content;
    char size[16];
    xpk::size_text_up(size, short_kib);
    const char* const parts[3] = {"Not enough space: free ", size, " more."};
    U32 at = 0;
    for (U32 k = 0; k != 3; ++k)
        for (const char* t = parts[k]; *t && at + 1 < sizeof(c.refusal); ++t) c.refusal[at++] = *t;
    c.refusal[at] = 0;
}
// The rows as the menu shows them (every pass: a save shows at once), the disk figure. The selection stays on its pack
// (gone: the row now there, and a change not saved yet is not made to that one).
bool content_rows(xmenu::State& s) {
    namespace mi = xy_forever::mods_io;
    ContentPage& c = content;
    xpk::Cost costs[xpk::max_packs];
    U32 count = 0, n = 0, at_id = ~0u, at_source = ~0u;
    bool changed = false;
    const xpk::Pack* const selected = c.follow ? c.follow :
                                      s.pack_ready && s.pack_selected < s.pack_count ?
                                                 &shown_packs().packs[c.shown[s.pack_selected]] :
                                                 0;
    c.follow = 0;
    for (U32 i = 0; i != shown_packs().count; ++i) {
        const xpk::Pack& p = shown_packs().packs[i];
        c.gone[i] = p.kind != xpk::k_firmware && (mi::pack_marked(p.id) || (p.source[0] && mi::pack_marked(p.source)));
    }
    for (U32 i = 0; i != shown_packs().count; ++i) {
        const xpk::Pack& p = shown_packs().packs[i];
        if (p.kind == xpk::k_firmware) continue;
        // a .tfw whose pack is here already: no row, and its file goes (content_drop: the disk figure frees it)
        const bool duplicate = xpk::duplicate(shown_packs(), i, c.folders, c.gone);
        const bool on = p.kind == xpk::k_foreign ? !mi::pack_found_off(p.id) : // on until turned off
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
                                  (mi::pack_changing(i) ? xmenu::pf_changes : 0)); // the changes list's row
        const uint32_t kib = xpk::kib(c.rows[i].bytes);
        if (c.shown[count] != i || c.flags[count] != f || c.kib[count] != kib) changed = true;
        c.kib[count] = kib;
        c.shown[count] = i;
        c.flags[count] = f;
        c.names[count] = c.rows[i].name;
        if (selected && xt::same(selected->id, p.id)) at_id = count;
        else if (selected && (xt::same(selected->id, p.source) || xt::same(selected->source, p.id)))
            at_source = count; // imported since
        ++count;
    }
    if (count != s.pack_count || !s.pack_ready || s.pack_failed != c.failed) changed = true;
    s.pack_count = count;
    s.pack_failed = c.failed;
    s.pack_ready = true;
    const U32 to = at_id != ~0u ? at_id : at_source;
    if (to != ~0u) {
        if (s.pack_selected != to) changed = true;
        s.pack_selected = to;
    } else if (selected && s.pack_op && s.pack_op != xmenu::pack_op_all) {
        s.pack_op = xmenu::pack_op_none;
        s.pack_result = pack_not_saved;
    }
    if (s.pack_selected >= count) s.pack_selected = count ? count - 1 : 0;
    s.pack_names = c.names;
    s.pack_flags = c.flags;
    s.pack_kib = c.kib;
    char disk[sizeof(c.disk)]; // "1.8 GiB free" (after the next boot), "22 MiB short"
    disk[0] = 0;
    c.refusal[0] = 0;
    c.short_kib = 0;
    if (c.free_known) {
        const uint32_t short_kib = xpk::disk_short(c.free_kib, costs, n);
        if (short_kib) xpk::size_text_up(disk, short_kib);
        else xpk::size_text(disk, xpk::disk_after(c.free_kib, costs, n));
        c.short_kib = short_kib;
        if (short_kib) short_text(short_kib);
        U32 at = xt::length(disk);
        for (const char* t = short_kib ? " short" : " free"; *t && at + 1 < sizeof(disk); ++t) disk[at++] = *t;
        disk[at] = 0;
        if (short_kib && !disk_refusal()) disk[0] = 0; // deleted packs still free space: not known until they are gone
    }
    if (!xt::same(disk, c.disk)) {
        content_copy(c.disk, disk, sizeof(c.disk));
        changed = true;
    }
    s.disk_text = c.disk;
    s.disk_short = disk_refusal() != nullptr; // (as m4 is refused)
    return changed;
}
}}
