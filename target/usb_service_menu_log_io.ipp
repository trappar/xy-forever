// Part of usb_service.cpp, included there at this point: not compiled alone.
// ---- #356: the menu log's file, diag.menu_log and the jobs' lines -----------------------------------------------
// The file (xyf_menu_log.hpp) is read once A serves and written whole only at safe points, each request bounded
// (file_client, as FILE_WRITE): once read, at once (the boot's decision kept early; storage.space's startup readiness
// waits for it, so a host's first storage steps never meet it); then with the menu quiet (storage ready, no job, transfer, write window or close, no line for
// quiet_ms and no command for 300 ms; gap_ms since the last write, retry_ms after a failure), in a window of its own
// closed at once; and before a boot into a firmware (menu_log_leave), before that path's own close. A restart into
// the menu writes nothing: the next boot carries the RAM log on (xyf_menu_log.hpp carry).
// During a job only while a boot plan runs (#376: its lines are the ones a cut must keep): at each step's first pass
// with a window open, then every plan_ms, riding the
// write window the plan's job already holds (writes_due; nothing left out between its passes): no window of its own,
// no close, no command item but the write entry (a_serving's would end the job's window). Never during a pack import:
// A keeps its managed-blob state between the import's requests, and the import answers every other request busy;
// its step's line is kept by the next step's write. Other jobs add no flash
// writes; their lines become durable after them. A write's .part and rename follow the config job's cut rules: a cut
// leaves the old file, or only the .part, which load() takes.
#if defined(XYF_MENU_LOG)
const U32 menu_log_quiet_ms = 2000, menu_log_command_ms = 300, menu_log_gap_ms = 10000, menu_log_retry_ms = 60000,
          menu_log_plan_ms = 2000;
U32 menu_log_flush_ms __attribute__((section(".data"))) = 0;
U32 menu_log_failed __attribute__((section(".data"))) = 0;
U32 menu_log_try_ms __attribute__((section(".data"))) = 0;
U32 menu_log_plan_step __attribute__((section(".data"))) = 0; // #376: the plan step the file last had
U32 menu_log_job_id __attribute__((section(".data"))) = 0, menu_log_job_state __attribute__((section(".data"))) = 0,
                    menu_log_job_phase __attribute__((section(".data"))) = 0;

void menu_log_number(const char* a, U32 v, const char* b = "") {
    char text[12];
    text[decimal_text(text, v)] = 0;
    menu_log_add(false, a, text, b, "");
}
void menu_log_begin() {
    mlg::Log& l = mlog();
    mlg::carry(l); // a restart into the menu: the last boot's lines (no write on the restart's path)
    menu_log_on = 1;
    menu_log_add(false, "start: XY Forever", version_label(), "", "");
    if (l.loaded) menu_log_number("log: this is boot", l.boot, "(the last boot's lines carried over the restart)");
}
void menu_log_event(const char* a, const char* b, const char* c, const char* d) { menu_log_add(false, a, b, c, d); }
void menu_log_shown(const char* a, const char* b, const char* c, const char* d) { menu_log_add(true, a, b, c, d); }
// The file read whole (else its .part); unreadable or absent: a new file. A link or busy answer: again later.
void menu_log_load() {
    mlg::Log& l = mlog();
    uint32_t bytes = 0;
    U32 code = file_client::mount_ready(mounted);
    if (code == P::s_ok)
        code = file_client::read_file(mlg::path, 0, false, reinterpret_cast<uint8_t*>(l.out), mlg::file_max, bytes,
                                      mounted);
    if (code == P::s_not_found)
        code = file_client::read_file(mlg::part_path, 0, false, reinterpret_cast<uint8_t*>(l.out), mlg::file_max, bytes,
                                      mounted);
    if (code == P::s_link || code == P::s_busy) return;
    menu_log_number("log: this is boot", mlg::load(l, l.out, code == P::s_ok ? bytes : 0u));
}
// The file written (opened: this write entered A's window; the caller closes it). Status. riding: in a window a job
// holds (A serves it: no a_serving, whose command item would end that window).
U32 menu_log_flush(bool& opened, bool riding = false) {
    mlg::Log& l = mlog();
    opened = false;
    if (!l.loaded || l.durable == mlg::end(l)) return P::s_ok;
    if (!riding && !a_serving()) return P::s_link;
    const U32 to = mlg::end(l), n = mlg::assemble(l);
    const uint8_t* data = reinterpret_cast<const uint8_t*>(l.out);
    uint32_t error = 0, written = 0, back = 0;
    opened = !writes_due;
    U32 code = enter_writes();
    if (code == P::s_ok) {
        storage_used = 1;
        file_client::change(0x26u, mlg::folder, error, mounted); // mkdir (it may exist)
        code = file_client::write_file(mlg::part_path, data, n, xyf::crc::update(0, data, n), written, back, mounted);
        if (code == P::s_ok) {
            file_client::change(0x25u, mlg::path, error, mounted); // unlink: A never renames onto a file
            code = file_client::rename(mlg::part_path, mlg::path, error, mounted);
        }
        writes_due = 1;
        writes_ms = now();
    } else opened = false;
    menu_log_flush_ms = now();
    if (code != P::s_ok) {
        ++l.failures;
        if (!menu_log_failed) menu_log_number("log: menu.txt not written, status", code);
        menu_log_failed = 1;
        return code;
    }
    l.durable = to;
    ++l.flushes;
    menu_log_failed = 0;
    return code;
}
// A job's start, phase changes (milestones) and result, from job_view: every job, started from USB or the menu.
void menu_log_jobs() {
    if (job_state == job_none) return;
    static const char* const kinds[4] = {"mod build", "content switch", "record write", "content adoption/cleanup"};
    const char* kind = kinds[job_kind < 4 ? job_kind : 0];
    JobView v;
    job_view(v);
    char id[12];
    id[decimal_text(id, v.id)] = 0;
    if (v.id != menu_log_job_id) {
        const char* what = job_kind == 0 ? slot().target :
                           job_kind == 1 ? cslot().job.target :
                           job_kind == 2 ? gslot().path :
                                           "";
        menu_log_add(false, "job", id, kind, what);
        menu_log_job_id = v.id;
        menu_log_job_state = job_busy;
        menu_log_job_phase = ~0u;
    }
    if (v.state == job_busy && v.phase != menu_log_job_phase) {
        menu_log_job_phase = v.phase;
        char text[40];
        U32 n = 0;
        const bool mod = job_kind == 0 && xyf::mods_on(); // #414: phase names only with the builder
        const char* name = mod ? job_phase_text(v.phase) : "phase ";
        for (; *name && n < 24; ++name) text[n++] = *name;
        if (!mod) n += decimal_text(text + n, v.phase);
        text[n] = 0;
        menu_log_add(false, "job", id, "at", text);
    }
    if (v.state != job_busy && menu_log_job_state == job_busy) {
        menu_log_job_state = v.state;
        const bool failed =
            v.error || (job_kind ? v.phase == U32(xc::phase_failed) :
                                   v.phase == U32(mj::Phase::failed) || v.phase == U32(mj::Phase::cancelled));
        char text[40];
        U32 n = 0;
        for (const char* s = failed ? "FAILED: error " : "done"; *s; ++s) text[n++] = *s;
        if (failed) {
            n += decimal_text(text + n, v.error);
            for (const char* s = ", status "; *s; ++s) text[n++] = *s;
            n += decimal_text(text + n, v.status);
        }
        text[n] = 0;
        menu_log_add(false, "job", id, text,
                     !failed       ? "" :
                     job_kind == 0 ? slot().job.detail :
                     job_kind == 1 ? cslot().job.detail :
                                     "");
    }
}
// Every home_pump pass (outside a boot probe and a rehearsal): the jobs' lines, then a load or write once quiet.
void menu_log_turn() {
    if (!menu_log_on) return;
    menu_log_jobs();
    const U32 t = now();
    if (!plan_steps_now) menu_log_plan_step = 0;
    if (plan_steps_now && writes_due && job_running()) { // #376: a plan's job holds its window (see above)
        if (!pack_import_active && mlog().loaded && mlog().durable != mlg::end(mlog()) && !closing &&
            mounted != file_client::mounted_stale && menu_link::usb_idle() && !uploading() XYF_AND_NOT_MTP_BUSY &&
            !file_client::left_out() &&
            t - menu_log_flush_ms >= (menu_log_failed                     ? menu_log_retry_ms :
                                      plan_step_now != menu_log_plan_step ? 0u :
                                                                            menu_log_plan_ms)) {
            bool opened = false;
            if (menu_log_flush(opened, true) == P::s_ok) menu_log_plan_step = plan_step_now;
#if defined(XYF_SIM) && defined(XYF_MTP_SESSION)
            ::xyf_sim::log("menu log: written in plan step %u at %u ms", plan_step_now, t);
#endif
        }
        return;
    }
    // As a host's file.write_staged would be accepted (job_blocks: no job, recovery scan, probe or window close), with
    // no write window open (its own settle first) and nothing held across passes.
    if (xyf_boot::storage_view() != xyf::menu::storage_ready || !menu_link::usb_idle() || writes_due || closing ||
        job_running() XYF_OR_MTP_BUSY || uploading() || file_client::left_out() || job_blocks(P::t_file_write))
        return;
    mlg::Log& l = mlog();
    if (!l.loaded) {
        if (!menu_log_try_ms || t - menu_log_try_ms >= 1000u) { // once a second until A answers
            menu_log_try_ms = t | 1u;
            if (a_serving()) menu_log_load();
        }
        if (!l.loaded) return;
    }
    // The first write at once (the boot's decision kept early; storage.space waits for it), later ones once quiet.
    if (menu_log_started &&
        (l.durable == mlg::end(l) || t - rx_quiet_from < menu_log_command_ms || t - menu_log_ms < menu_log_quiet_ms ||
         t - menu_log_flush_ms < (menu_log_failed ? menu_log_retry_ms : menu_log_gap_ms)))
        return;
    menu_log_started = 1;
    bool opened = false;
#if defined(XYF_SIM) && defined(XYF_MTP_SESSION)
    ::xyf_sim::log("menu log: written at %u ms", t);
#endif
    menu_log_flush(opened);
    if (opened) settle_writes(false); // closed at once (op 9: nothing is held, see above), no catalog fetch (the
    // library is unchanged), no `closing` (the saver and the page see no work)
}
void menu_log_restart(const char* a, const char* b) {
    if (!menu_log_on) return;
    menu_log_add(false, a, b, "", "");
    mlog().restarting = 1;
}
void menu_log_leave(const char* a, const char* b) {
    if (!menu_log_on) return;
    menu_log_add(false, a, b, "", "");
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading() || job_blocks(P::t_file_write)) return; // best effort
    bool opened = false;
    menu_log_flush(opened);
    if (opened) settle_writes(false); // closed before the boot or restart, as REBOOT's own close
}
// diag.menu_log: u32 from (an offset into this boot's lines). Reply: u32 status, u32 boot (0: the file not read
// yet), u32 at (the first byte's offset: past from when older lines were dropped), u32 end, u32 durable (this boot's
// bytes in the file), then this boot's lines from at (at most read_range_max - 16 bytes).
void menu_log_read(uint8_t seq, const uint8_t* payload, U32 length) {
    if (length != 4 || !menu_log_on) {
        status_only(P::t_menu_log, seq, length != 4 ? P::s_bad_request : P::s_state);
        return;
    }
    const mlg::Log& l = mlog();
    uint32_t at = 0;
    const U32 n = mlg::read(l, P::get32(payload), reinterpret_cast<char*>(files + 20), read_range_max - 16, at);
    P::put32(files, P::s_ok);
    P::put32(files + 4, l.loaded ? l.boot : 0u);
    P::put32(files + 8, at);
    P::put32(files + 12, mlg::end(l));
    P::put32(files + 16, l.durable);
    send(P::t_menu_log, seq, files, 20 + n);
}
#elif defined(XYF_USB_FILE_WRITE)
void menu_log_read(uint8_t seq, const uint8_t*, U32) { status_only(P::t_menu_log, seq, P::s_state); }   // no menu log
#endif
