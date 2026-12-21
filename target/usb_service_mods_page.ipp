// Part of usb_service.cpp, included there at this point: not compiled alone.
uint32_t page_serving() { return a_serving() ? uint32_t(P::s_ok) : uint32_t(P::s_link); }
volatile uint32_t& page_mount() { return mounted; }
// #379: page_busy only asks; the idle blob collector is not "busy" (it yields to whoever needs storage). page_claim
// is the ask of work about to use storage: it stops the collector first, then asks.
bool page_busy() {
    return boot_probe_active() || rehearsal_active() || recovery_pending || job_running_not_gc() ||
           closing XYF_OR_MTP_BUSY;
}
bool page_claim() {
    stop_idle_gc();
    return page_busy();
}
bool page_finishing() {
    const bool other = boot_probe_active() || rehearsal_active() || recovery_pending || pack_import_active ||
                       package_active || reporting || pack_holding || (false XYF_OR_MTP_BUSY);
    return page_busy() && !other && (job_state != job_busy || job_kind == 2);
}
void* mods_metadata_work() {
    stop_idle_gc(); // its scratch is the collector's index
    return reinterpret_cast<void*>(job_work_end - mods_metadata_bytes);
}
void save_log_begin() {
    xl::begin(save_times, xl::k_save, now(), xl::p_list);
    save_active = 1;
}
void save_log_selection(uint32_t mods, bool expanded, uint32_t added, uint32_t removed) {
    if (!save_active) return;
    save_times.mods = mods;
    save_times.expanded = expanded ? 1u : 0u;
    save_times.added = added;
    save_times.removed = removed;
}
void save_log_lap(uint32_t part) {
    if (save_active) save_lap(part);
}
void save_log_drop() {
    if (save_active) {
        save_times.kind = xl::k_none;
        save_active = 0;
    }
}
uint32_t mods_start(const uint8_t* payload, uint32_t length, uint32_t& job, uint32_t& missing) {
    U32 id = 0, why = 0, taken = 0;
    job = 0;
    missing = 0;
    if (job_blocks(P::t_mods_apply)) return P::s_busy;                  // as mods.apply (a job, the close)
    const U32 code = mods_begin(payload, length, id, why, taken, true); // #291: resumable
    job = id;
    missing = taken ? mods_ids_taken : why;                 // the page says why
    return code;
}
void job_view(JobView& v) {                                             // as job_status (the commit too)
#if defined(XYF_CONTENT_SWITCH)
    if (job_kind == uninstall_kind) return uninstall_view(v);
    if (job_kind == 2) {                                                 // the config job
        const ConfigSlot& g = gslot();
        v.state = job_state;
        v.id = g.id;
        v.phase = g.step != cg_ended ? 0u : g.error ? U32(xc::phase_failed) : U32(xc::phase_done);
        v.done = g.step;
        v.total = cg_ended;
        v.error = g.step == cg_ended ? g.error : 0u;
        v.status = g.code;
        v.debris = 0;
        v.commit = 0;
        return;
    }
    if (job_kind == 3) return adopt_view(v);                             // #178: the stock entry's adoption
    if (job_kind == 4) return workspace_view(v);                         // #508: workspace swapper
    if (job_kind) {                                                      // a content switch (its own id)
        const ContentSlot& c = cslot();
        v.state = job_state;
        v.id = c.id;
        v.phase = content_phase(c);
        v.done = c.job.done;
        v.total = c.job.total;
        v.error = c.stage == cs_ended ? c.job.error : 0u;
        v.status = c.job.code;
        v.debris = 0;
        v.commit = 0;
        return;
    }
#endif
    if (!xyf::mods_on()) { // #414: no mod job without mods
        v.state = job_none;
        v.id = v.phase = v.done = v.total = v.error = v.status = v.debris = v.commit = 0;
        return;
    }
    JobSlot& s = slot();
    mj::Progress g;
    mj::progress(s.job, g);
    const bool committing = job_state == job_busy && s.stage >= js_away && s.stage != js_wipe;
    const bool caching = committing && s.stage >= js_cache; // as job.status counts it: the cached outputs
    v.state = job_state;
    v.id = s.id;
    v.phase = s.commit_error ? U32(mj::Phase::failed) : committing ? U32(mj::Phase::finish) : U32(g.phase);
    v.done = caching ? s.cache_index : committing ? s.stage - js_away + 1 : g.done;
    v.total = caching ? s.job.builder.listed_count : committing ? 3u : g.total;
    v.error = s.commit_error ? s.commit_error : s.link && g.phase == mj::Phase::failed ? job_link_error : U32(g.error);
    v.status = s.commit_error ? s.commit_code : g.status;
    v.debris = s.debris;
    v.commit = committing ? 1u : 0u;
}
uint32_t job_stop() {                                                   // #291: a pause (not in the commit)
    if (job_state != job_busy || job_kind || !xyf::mods_on())
        return P::s_not_found; // a content switch is not a mod job
    JobSlot& s = slot();
    if (s.stage >= js_away) return P::s_state;
    mj::pause(s.job);
    s.paused = 1;
    job_finish(s);
    return P::s_ok;
}
#if defined(XYF_CONTENT_SWITCH)
bool content_offer() { return recovery_offer == 1; }
const char* content_undo() {                                             // the menu's PLAY on the first row
    if (recovery_offer != 1) return 0;
    if (!menu_usb) return "Content switch: needs USB on in the menu.";
    // the previous entry back, as the default (a boot once's journal: no default, #406)
    const U32 code = content_begin(recovery_record.previous, true, recovery_record.write_default != 0);
    return code == P::s_ok   ? "Installing content..." :
           code == P::s_busy ? "Busy: a job is running." :
           code == P::s_link ? "Storage link lost." :
                               "Content switch: could not start.";
}
uint32_t content_switch(const char* id) { return content_begin(id, true, false); }
bool content_unfinished() { return journal_present || recovery_pending || recovery_offer; }
uint32_t content_switch_once(const char* id) {
    const U32 code = content_begin(id, true, false);
    if (code == P::s_ok) cslot().once = 1;
    return code;
}
uint32_t adopt_start(const char* id, uint32_t mode) { return adopt_begin(id, mode); }
// #291: STOP while the base's content set is read (adopt_content, nothing written yet): it ends now (error 19, as a
// cancelled build's; the next start reads it again: one pass hashes the whole content, so it has nothing to resume).
// Past the reading (its writes, a few requests) it goes on to its end: s_state.
uint32_t adopt_stop() {
    AdoptSlot& a = aslot();
    if (job_state != job_busy || job_kind != 3 || (a.copy != adopt_content && a.copy != adopt_found))
        return P::s_not_found;
    if (a.step < cs_entry || a.step >= cs_window) return P::s_state;
    adopt_fail(a, U32(mj::Error::cancelled), P::s_cancelled);
    return P::s_ok;
}
uint32_t content_set_check(const char* id, const char*& why) {
    why = 0;
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    bool found = false;
    if (!official_121(id, found)) {
        why = "The base is not OP-XY 1.2.1, and has no content set.";
        return found ? P::s_refused : P::s_not_found;
    }
    char path[file_engine::max_path];
    join(path, xa::firmware, "/", id);
    join(path, path, "/content.sha256");
    const char* const probes[2] = {path, xa::state_old};
    for (U32 k = 0; k != 2; ++k) {
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(probes[k], record);
        if (r.outcome) {
            if (r.outcome == file_client::link) mounted = file_client::mounted_stale;
            return file_client::status(r.outcome);
        }
        if (k == 0 && r.value == 0) return P::s_ok;                        // the base has its content set
        if (k == 1 && r.value == 0) why = "Mods' content is installed, and the base has no content set.";
    }
    ContentSetWork& w = cwork();                                         // no job: its work area is free
    uint32_t got = 0;
    code = file_client::read_file(xyf::content::record_path, 0, true, w.page, xyf::content::head_bytes, got, mounted);
    if (code == P::s_ok) {
        xyf::content::State st;
        xyf::content::parse(w.page, got, st);
        if (st.kind != xyf::content::official) why = "Mods' content is installed, and the base has no content set.";
    } else if (code != P::s_not_found) return code;
    return why ? P::s_refused : P::s_ok; // #407: the content as it is (the build reads it all)
}
bool official_copy_due() {
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading() || !a_serving()) return false;
    if (file_client::mount_ready(mounted) != P::s_ok) return false;
    const char* const probes[2] = {xyf::content::saved_catalog, xa::state_old};
    for (U32 k = 0; k != 2; ++k) {
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(probes[k], record);
        if (r.outcome || r.value == 0 || r.error != file_client::enoent) return false;
    }
    uint32_t got = 0;
    const U32 code = file_client::read_file(xyf::content::record_path, 0, true, cwork().page, xyf::content::head_bytes,
                                            got, mounted);
    xyf::content::State st;
    st.kind = xyf::content::official;
    if (code == P::s_ok) xyf::content::parse(cwork().page, got, st);
    else if (code != P::s_not_found) return false;
    return st.kind == xyf::content::official;
}
uint32_t config_store(const char* text, uint32_t length, const char* default_id) {
    return config_begin(text, length, default_id);
}
uint32_t mark_store(const char* text, uint32_t length) {
    return config_begin(text, length, "", xyf::converge::mark_path, xyf::converge::mark_old, xyf::converge::mark_part);
}
uint32_t applied_store(const char* text, uint32_t length) {
    return config_begin(text, length, "", xyf::converge::applied_path, xyf::converge::applied_old,
                        xyf::converge::applied_part);
}
bool plan_running() {
    namespace cv = xyf::converge;
    uint8_t text[sizeof(cv::plan_running_text)];
    uint32_t got = 0;
    U32 code = file_client::read_file(cv::mark_path, 0, false, text, sizeof(text), got, mounted);
    if (code == P::s_not_found) code = file_client::read_file(cv::mark_old, 0, false, text, sizeof(text), got, mounted);
    return code == P::s_ok && cv::plan_running(text, got);
}
const char* job_target() { return slot().target; }
void plan_progress(uint32_t step, uint32_t steps, const char* label) {
    plan_step_now = step;
    plan_steps_now = steps;
    U32 i = 0;
    for (; label && label[i] && i + 1 < sizeof(plan_label_now); ++i) plan_label_now[i] = label[i];
    for (; i != sizeof(plan_label_now); ++i) plan_label_now[i] = 0;
}
#if defined(XYF_TFW_CHECK)
uint32_t pack_scan(xyf::packs::Actual& a) { return ::pack_scan(a); }
uint32_t pack_scan_now(xyf::packs::Actual& a) {
    U32 code = P::s_busy;
    for (U32 guard = 0; code == P::s_busy && guard != 4096; ++guard) code = ::pack_scan(a);
    return code;
}
uint32_t pack_job_start(uint32_t op, const xyf::packs::Pack& p, uint32_t link) { return ::pack_job_start(op, p, link); }
#if defined(XYF_CONTENT_SWITCH)
bool inbox_name(const char* tfw, char* out, U32 room); // usb_service_pack_list.ipp
#endif
uint32_t pack_bytes(const xyf::packs::Pack& p) {
    char path[file_engine::max_path];
    uint8_t record[file_client::record_bytes];
    if (p.kind != xyf::packs::k_archive || !join(path, inbox_packs, "/", p.id)) return 0;
    if (file_client::mount_ready(mounted) != P::s_ok) return 0; // (stat is a raw request)
    const file_client::Reply st = file_client::stat(path, record);
    return st.outcome || st.value ? 0u : P::get32(record + 0x1c);
}
uint32_t pack_files(const xyf::packs::Pack& p) {
    char source[xyf::packs::name_bytes];
    uint8_t runs = 0;
    U32 files = 0;
    if (p.kind != xyf::packs::k_retained && p.kind != xyf::packs::k_enabled) return 0;
    if (file_client::mount_ready(mounted) != P::s_ok) return 0;
    return pack_record_read(p.id, source, runs, 0, &files) ? files : 0u;
}
bool pack_title(const xyf::packs::Pack& p, char* out, uint32_t room) {
    namespace xpk = xyf::packs;
    out[0] = 0;
    if (p.kind == xpk::k_archive) {
#if defined(XYF_CONTENT_SWITCH)
        return inbox_name(p.id, out, room);
#else
        return false;
#endif
    }
    if (p.kind != xpk::k_retained && p.kind != xpk::k_enabled && p.kind != xpk::k_foreign) return false;
    char path[file_engine::max_path], json[512];
    uint32_t got = 0;
    return join(path, p.kind == xpk::k_retained ? kept_packs : live_packs, "/", p.id) &&
           join(path, path, "/", "manifest.json") &&
           file_client::read_file(path, 0, false, reinterpret_cast<uint8_t*>(json), sizeof(json), got, mounted) ==
               P::s_ok &&
           xpk::manifest_text(json, got, "name", out, room) && out[0];
}
void pack_job_view(PackJobView& v) {
    const PackJob& j = pack_job;
    v.state = j.stage == pj_idle ? 0u : j.stage == pj_ended ? 2u : 1u;
    v.id = j.id;
    v.error = j.error;
    v.status = j.code;
    // #413: an import's files (then, linked and its .tfw removed, all of them); #418: a pack turned on or off its files
    // (one rename), a deleted one's as removed, a .tfw deleted one file, freeing space the blobs found and removed
    if (j.op == xyf::packs::op_import) {
        v.total = pack_import_total;
        v.done = j.stage == pj_import ? pack_import_count() : v.total;
    } else if (j.op == xyf::packs::op_collect) {
        const xyf::blob::Collect& g = slot().garbage;
        v.done = g.removed;
        v.total = j.stage == pj_collect && g.stage == 8 ? g.removed - g.cursor + g.found : g.removed;
    } else {
        v.total = j.files;
        v.done = j.stage == pj_ended ? j.files : j.removed < j.files ? j.removed : j.files;
    }
    v.members = j.op == xyf::packs::op_import ? pack_import_members : 0u;
    v.folder = j.folder;
}
uint32_t pack_job_stop() {
    PackJob& j = pack_job;
    if (j.stage == pj_import) { // a pause: what is extracted stays for the resume (usb_service_pack_import.ipp)
        if (pack_import_active) {
            import_job().pause = true;
            import_job().cancelled = true;
        }
        return P::s_ok;
    }
    if (j.stage == pj_take) { // #424: between two requests; the next plan takes it over again (the pack as found)
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.stage == pj_count) { // a firmware not moved yet: it stays whole
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.stage == pj_tree) { // the folders are in tmp/ already: the startup sweep goes on with them
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.stage == pj_collect) { // collected again whenever it is due
        GarbageIo io;
        io.link = 0;
        xyf::blob::Collect& g = slot().garbage;
        xyf::blob::collect_close(g, io);
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    return pack_job_running() ? P::s_state : P::s_not_found; // one request each: it ends at its next pass
}
#endif
const char* content_line(uint32_t& kind) {
    ContentSlot& c = cslot();
    kind = line_stays;
    static U32 offer_shown __attribute__((section(".data"))) = 0;
    if (!recovery_offer) offer_shown = 0;
    if (recovery_offer && offer_shown != recovery_offer && !job_running() && !closing) {
        const char* message = recovery_offer == 3 ? "Content journal: newer version; kept unchanged." :
                              recovery_offer == 2 ? "Content journal invalid; kept unchanged." :
                                                    "Source missing: m4 undoes ";
        char name[64];
        content_text(c, message,
                     recovery_offer == 1 ? entry_label(name, sizeof(name), recovery_record.previous, "the change") :
                                           "");
        offer_shown = recovery_offer;
        return c.line;
    }
    if (job_kind != 1 || c.line_seq == content_line_shown) return 0;
    content_line_shown = c.line_seq;
    kind = c.stage != cs_ended ? line_progress : line_stays; // a success's blank line, or a failure's
    return c.line;
}
#endif
