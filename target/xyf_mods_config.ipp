void restart_config_lookup() { io.config_scan.skip = io.config_scan.choice = 0; }

// Saving a standalone image must not stamp unapplied choices as complete. Compare the same
// configuration bytes, default and mods switch as a cold start, before decoding the text view.
bool startup_applied(const uint8_t* raw, uint32_t length) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || c->default_index >= c->count) return false;
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest digest;
    char want[xc::mark_max];
    uint8_t stored[xc::mark_max + 1];
    uint32_t got = 0;
    if (!h.update(raw, length) || !h.finish(digest)) return false;
    const uint32_t n = xc::mark_text(want, sizeof(want), digest.bytes, c->items[c->default_index].id, !xyf::mods_on());
    const uint32_t code =
        fc::read_file(xc::mark_path, 0, false, stored, sizeof(stored), got, usb_service::page_mount());
    if (!length && code == xyf::usbp::s_not_found) return true;
    return n && code == s_ok && xc::mark_same(want, n, stored, got);
}

uint32_t read_record(bool toggles, uint32_t& bytes, bool require_applied) {
    namespace P = xyf::usbp;
    auto& work = *static_cast<MetadataWork*>(usb_service::mods_metadata_work());
    const uint32_t code = config_io::read(io.config_scan, work.raw, bytes, usb_service::page_mount());
    if (code == P::s_busy) return code;
    io.config_error = nullptr;
    if (require_applied && (code == s_ok || code == P::s_not_found) &&
        !startup_applied(work.raw, code == s_ok ? bytes : 0)) {
        io.config_error = "Boot the saved setup to apply pending changes first.";
        return P::s_refused;
    }
    if (code == P::s_not_found) {
        xg::clear(rec, xg::none);
        bytes = 0;
        pack_capture(nullptr, 0);   // #290: no record, no saved pack inputs
    } else if (code != s_ok) {
        io.config_error = "Could not read the saved configuration.";
        xg::clear(rec, xg::failed);
        return code;
    } else {
        const json::Document doc =
            json::parse(reinterpret_cast<const char*>(work.raw), bytes, work.parse.json, json::config_schema);
        const json::Status status = json::config_text(doc, reinterpret_cast<char*>(io.buffer), read_bytes, bytes);
        if (status != json::ok) {
            io.config_error = status == json::version ? "Saved configuration needs a newer XY Forever." :
                                                        "Invalid saved configuration in config.json or its backup.";
            xg::clear(rec, xg::failed);
            return status == json::version ? P::s_unsupported : P::s_refused;
        }
        xg::parse(reinterpret_cast<const char*>(io.buffer), bytes, rec);
        if (ppick.stage != 1 && ppick.written == ppick.flips) base_next[0] = 0; // #407: the pick read back
        pack_capture(reinterpret_cast<const char*>(io.buffer), bytes);   // #290: the saved pack inputs
    }
    uint32_t n = 0;
    const char* list =
        rec.state == xg::present ? xg::value(reinterpret_cast<const char*>(io.buffer), bytes, "mods", n) : 0;
    rec_set = 0;
    for (uint32_t at = 0; list && at < n;) {
        uint32_t end = at;
        while (end < n && list[end] != ',') ++end;
        if (end > at) rec_set += xyf::crc::update(0, reinterpret_cast<const uint8_t*>(list + at), end - at);
        at = end + 1;
    }
    m::Page& p = the_page;
    uint32_t marked = 0;
    for (uint32_t r = 0; r != p.shown; ++r) {
        m::Package& k = p.packages[p.rows[r]];
        const bool on =
            rec.state == xg::present && xg::listed(reinterpret_cast<const char*>(io.buffer), bytes,
                                                   k.kind == m::kind_extension ? "ext-" : "", m::text_at(p, k.id));
        k.flags = uint8_t((k.flags & ~m::flag_saved) | (on ? m::flag_saved : 0));
        if (toggles) k.flags = uint8_t((k.flags & ~m::flag_on) | (on ? m::flag_on : 0));
        marked += on ? 1u : 0u;
    }
    p.saved_missing = rec.count > marked ? rec.count - marked : 0u;
    if (pick.stage == 2) pick.stage = 0;
    // The saved memory layout; the pending choice follows it unless the user changed it (Settings may
    // come before the list is read)
    const bool kept = p.expanded != p.expanded_saved;
    p.expanded_saved = rec.state == xg::present && rec.expanded;
    if (!kept) p.expanded = p.expanded_saved;
    return s_ok;
}

bool config_build(const xg::Record& record, json::ConfigBuild& build) {
    if (!record.slot[0] || !record.stamp[0] || !record.built[0]) return false;
    const char* p = record.built;
    char* const names[] = {build.base, build.generation};
    for (char* name : names) {
        uint32_t n = 0;
        while (*p && *p != ' ' && n != 31) name[n++] = *p++;
        if (!n || *p != ' ') return false;
        name[n] = 0;
        ++p;
    }
    build.set = 0;
    for (uint32_t i = 0; i != 8; ++i) {
        const char c = *p++;
        if (c >= '0' && c <= '9') build.set = (build.set << 4) | uint32_t(c - '0');
        else if (c >= 'a' && c <= 'f') build.set = (build.set << 4) | uint32_t(c - 'a' + 10);
        else return false;
    }
    if (*p++ != ' ' || *p < '0' || *p > '9') return false;
    build.count = 0;
    do {
        build.count = build.count * 10 + uint32_t(*p++ - '0');
        if (build.count > json::list_count) return false;
    } while (*p >= '0' && *p <= '9');
    build.expanded = xg::same(p, " expanded");
    if (*p && !build.expanded) return false;
    build.slot = record.slot;
    build.sha256 = record.stamp;
    return true;
}

uint32_t encode_config(const xg::Record& record, const char* mods, bool require_build) {
    json::ConfigBuild build;
    const bool has_build = config_build(record, build);
    if (require_build && !has_build) return 0;
    const json::Config fields = {record.base,
                                 record.profile,
                                 record.generation,
                                 record.expanded != 0,
                                 record.unverified != 0,
                                 record.safe != 0,
                                 mods,
                                 has_build ? &build : nullptr,
                                 pack_view,
                                 pack_deleted(),
                                 pack_off_list()};
    auto& work = *static_cast<MetadataWork*>(usb_service::mods_metadata_work());
    char* const raw = reinterpret_cast<char*>(work.raw);
    uint32_t n = 0, view_bytes = 0;
    if (json::config_document(fields, raw, sizeof(work.raw), n) != json::ok) return 0;
    const json::Document doc = json::parse(raw, n, work.parse.json, json::config_schema);
    if (json::config_text(doc, work.text, read_bytes, view_bytes) != json::ok) return 0;
    // Convergence keeps the prepared record here while the content job owns the shared workspace.
    for (uint32_t i = 0; i != n; ++i) io.buffer[i] = work.raw[i];
    return n;
}

uint32_t record_text(const xg::Record& record, uint8_t which) {
    const m::Page& page = the_page;
    char* const mods = reinterpret_cast<char*>(io.buffer);
    xg::Out selection = {mods, mods + read_bytes - 1, true};
    for (uint32_t pass = 0; pass != 2; ++pass)
        for (uint32_t k = 0; k != page.shown; ++k) {
            const m::Package& q = page.packages[page.rows[k]];
            if (!(q.flags & which) || (q.kind == m::kind_extension) != (pass == 1)) continue;
            if (selection.at != mods) xg::put(selection, ",");
            if (pass) xg::put(selection, "ext-");
            xg::put(selection, m::text_at(page, q.id));
        }
    if (!selection.ok) return 0;
    *selection.at = 0;
    return encode_config(record, mods, which == m::flag_saved);
}
