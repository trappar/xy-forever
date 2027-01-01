// Saving a standalone image must not stamp unapplied choices as complete. Compare the same
// configuration bytes and default as a cold start, before reading the record.
bool startup_applied(const uint8_t* raw, uint32_t length) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || c->default_index >= c->count) return false;
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest digest;
    char want[xc::mark_max], version[xc::os_version_max];
    uint8_t stored[xc::mark_max + 1];
    uint32_t got = 0;
    if (!h.update(raw, length) || !h.finish(digest)) return false;
    const uint32_t n = xc::mark_text(want, sizeof(want), digest.bytes, c->items[c->default_index].id,
                                     version_text(c->default_index, version));
    const uint32_t code = fc::read_file(xc::mark_path, 0, false, stored, sizeof(stored), got, usb_menu::page_mount());
    if (!length && code == xyf::usbp::s_not_found) return true;
    return n && code == s_ok && xc::mark_same(want, n, stored, got);
}

static const char unread_settings[] = "Can't read the saved settings.";
uint32_t read_record(uint32_t& bytes, bool require_applied) {
    namespace P = xyf::usbp;
    auto& work = *static_cast<MetadataWork*>(usb_menu::mods_metadata_work());
    const uint32_t code = config_io::read(io.config_scan, work.raw, bytes, usb_menu::page_mount());
    if (code == P::s_busy || code == P::s_link) return code; // (no answer in time: nothing known about the file)
    io.config_error = nullptr;
    if (require_applied && (code == s_ok || code == P::s_not_found) &&
        !startup_applied(work.raw, code == s_ok ? bytes : 0)) {
        io.config_error = "Boot first: changes are waiting.";
        return P::s_refused;
    }
    if (code == P::s_not_found) {
        xg::clear(rec, xg::none);
        bytes = 0;
        pack_capture(nullptr);     // no record, no saved pack inputs
        switches_capture(nullptr);
    } else if (code != s_ok) {
        io.config_error = unread_settings;
        xg::clear(rec, xg::failed);
        return code;
    } else {
        const json::Document doc = json::parse_in_place(reinterpret_cast<char*>(work.raw), bytes, work.pool,
                                                        json::config_count, json::config_schema);
        json::ConfigRecord saved;
        const json::Status status = json::config_read(doc, saved);
        if (status != json::ok) {
            io.config_error = status == json::version ? "The saved settings need a newer XY Forever." :
                                                        "The saved settings are damaged.";
            xg::clear(rec, xg::failed);
            return status == json::version ? P::s_unsupported : P::s_refused;
        }
        xg::clear(rec, xg::present);
        copy(rec.base, saved.base, sizeof(rec.base));
        if (ppick.stage != 1 && ppick.written == ppick.flips) startup_next[0] = 0; // the pick read back
        pack_capture(&saved);   // the saved pack inputs
        switches_capture(&saved);
    }
    return s_ok;
}

// Encode the saved inputs into the document buffer. Return zero if the record does not fit.
uint32_t encode_config(const xg::Record& record) {
    auto& b = buffers();
    const json::Config fields = {record.base, "", "",      false,          false,
                                 false,       "", nullptr, &b.choice.list, b.switches_view};
    auto& work = *static_cast<MetadataWork*>(usb_menu::mods_metadata_work());
    char* const raw = reinterpret_cast<char*>(work.raw);
    uint32_t n = 0;
    json::ConfigRecord check;
    // Convergence keeps the prepared record in document while the content job owns the shared workspace.
    if (json::config_document(fields, reinterpret_cast<char*>(b.document), sizeof(b.document), n) != json::ok) return 0;
    for (uint32_t i = 0; i != n; ++i) raw[i] = char(b.document[i]);
    if (json::config_read(json::parse_in_place(raw, n, work.pool, json::config_count, json::config_schema), check) !=
        json::ok)
        return 0;
    return n;
}
