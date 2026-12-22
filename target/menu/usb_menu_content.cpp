// XY Forever USB service (usb_menu.hpp): The content switch and config jobs; durable content intent (menu/service startup).
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_recovery.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "content/stock_recovery.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_uninstall.hpp"
namespace usb_service {
// ---- The content switch (content_job.hpp) as the job slot's second kind (job_kind 1) ----------
// config.startup with prepare or the menu's SHIFT+PLAY on an entry whose content is not installed starts it: the same
// single-job rule (job_state; busy_refuses answers busy), job.status reports it, job.cancel answers state (a
// switch is repaired by running it again, not undone). Its state follows the mod job's slot, its work region
// after that. One file request per step, steps in slices of job_slice_ms (a stock check or restore: recovery_slice_ms).
// At the end B closes A's write window (A rescans: the catalog shows the new state), then, after a success, writes the
// default (default_commit).
// Every write passed xyf::content::allowed (the job), the USB write area (ContentIo) and A's engine.

xj::Record recovery_record XYF_DATA = {};
volatile U32 recovery_offer XYF_DATA = 0; // 1 missing source, 2 invalid, 3 newer

// the switch opens A's write window first without waiting in it (B keeps answering USB: job.status
// says "opening storage for writing"); the first read-write mount after an unclean shutdown is slow.
extern const char window_folder[] = "/yaffs2/xy-forever/tmp";
const char opening_text[] = "opening storage for writing";
// One line appended to the log inside A's open write window (before its close); every failure ignored.
static void save_log_write(bool ok) {
    if (save_times.kind && writes_due && a_serving()) {
        save_times.ok = ok ? 1u : 0u;
        char* const text = XYF_PTR(char*, XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes + 0x10000u);
        char* const line = text + xl::max_text + 64;
        const U32 line_n = xl::format(line, xl::max_line, save_times, now());
        uint32_t error = 0, old_n = 0;
        file_client::change(0x26u, xl::folder, error, mounted); // mkdir (it may exist)
        if (file_client::read_file(xl::path, 0, false, reinterpret_cast<uint8_t*>(text), xl::max_text, old_n,
                                   mounted) != P::s_ok)
            old_n = 0;
        const U32 n = line_n ? xl::merge(text, old_n, line, line_n) : 0u;
        const file_client::Reply o =
            n ? file_client::open(xl::part_path, storage_server::write_open_flags) : file_client::Reply();
        bool written = n && !o.outcome && o.value >= 0;
        for (U32 at = 0; written && at != n;) {
            const U32 want = n - at < file_client::chunk ? n - at : file_client::chunk;
            const file_client::Reply w = file_client::write(o.value, reinterpret_cast<const uint8_t*>(text + at), want);
            written = !w.outcome && w.value > 0 && U32(w.value) <= want;
            if (written) at += U32(w.value);
        }
        if (n && !o.outcome && o.value >= 0) written = !file_client::close(o.value).outcome && written;
        if (written) {
            file_client::change(0x25u, xl::path, error, mounted); // unlink: A never renames onto a file
            file_client::rename(xl::part_path, xl::path, error, mounted);
        }
    }
    save_times.kind = xl::k_none;
    save_active = 0;
}
volatile U32 content_line_shown XYF_DATA = 0;
U32 content_phase(const ContentSlot& c) { // final only once the default is written
    const U32 ph = xc::phase(c.job);
    return c.stage != cs_ended && ph >= xc::phase_done ? U32(xc::phase_finish) : ph;
}
void content_text(ContentSlot& c, const char* a, const char* b, const char* d) { // the menu's line
    U32 n = 0;
    for (const char *parts[3] = {a, b, d}, **k = parts; k != parts + 3; ++k)
        for (const char* t = *k; *t && n + 1 < sizeof(c.line); ++t) c.line[n++] = *t;
    c.line[n] = 0;
    ++c.line_seq;
}
// Library entry id as the menu names a firmware (menu firmware_name: its name, then its version; one added
// from a host by its name alone), never by its id; fallback when the library does not list it.
const char* entry_label(char* out, U32 bytes, const char* id, const char* fallback) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const xyf::catalog::Item* item = 0;
    for (U32 i = 0; c && i != c->count && !item; ++i)
        if (xt::same(c->items[i].id, id)) item = &c->items[i];
    if (!item || !item->name[0]) return fallback;
    U32 at = 0;
    for (U32 i = 0; i != sizeof(item->name) && item->name[i] && at + 1 < bytes; ++i) out[at++] = item->name[i];
    if (item->kind != xyf::store::kind_custom && item->version[0] && at + 1 < bytes) out[at++] = ' ';
    for (U32 i = 0;
         item->kind != xyf::store::kind_custom && i != sizeof(item->version) && item->version[i] && at + 1 < bytes; ++i)
        out[at++] = item->version[i];
    out[at] = 0;
    return out;
}
static void content_say(ContentSlot& c, bool force) {
    const U32 t = now(), ph = content_phase(c);
    if (c.stage == cs_ended) {
        if (c.verify_stock || c.check_space) {
            say(recovery_checked               ? "Stock recovery checked." :
                c.job.error == xc::e_cancelled ? "Stock check stopped." :
                                                 "Stock check failed.",
                recovery_os ? "OS verified" : "No verified OS",
                recovery_content ? "Factory verified" : "Factory incomplete");
            content_text(c, " ");
            return;
        }
        if (c.job.stage == xc::st_done) {
            // The log keeps the id; the screen's line goes blank: the menu shows the new startup firmware
            // itself, so a line saying so (by the entry's id) only stayed in the way.
            if (c.write_default) // not a boot once's switch, nor Save's (its config job sets the default)
                say("Startup firmware set.", c.job.target, "Its content is installed.");
            else say("Content installed.", c.job.target);
            content_text(c, " ");
        } else {
            const bool stored = c.job.error == xc::e_content && c.job.code == xc::r_stored;
            say("Content switch FAILED.", c.job.detail,
                stored ? "A file is missing or damaged. Add its .tfw again." : "Pick it as startup again to repair.");
            content_text(c, "Content switch failed: ", c.job.detail);
        }
        return;
    }
    if (!force && ph == c.said_phase && t - c.said_ms < job_say_ms) return;
    c.said_phase = ph;
    c.said_ms = t;
    if (c.stage == cs_opening) {
        say("Opening storage for writing...", c.job.target, "", "Do not unplug or power off.");
        content_text(c, "Opening storage for writing...");
        return;
    }
    const bool stock = c.verify_stock || c.restore_stock; // its job counts bytes
    U32 n = decimal_text(c.progress, stock ? c.job.index : c.job.done); // files
    c.progress[n++] = '/';
    decimal_text(c.progress + n, stock ? U32(xo::path_count) : c.job.total);
    if (c.verify_stock || c.check_space) {
        say("Checking stock recovery", c.job.detail, c.progress);
        content_text(c, "Checking stock ", c.progress);
        return;
    }
    say("Installing content...", c.job.target, c.progress, "Do not unplug or power off.");
    content_text(c, "Installing content ", c.progress);
}
static U32 content_start(const char* id, bool menu, bool write_default, bool replay) {
    stop_idle_gc();
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    ContentSlot& c = cslot();
    const xyf::catalog::Catalog* catalog = xyf_boot::catalog(); // every entry's content.sha256 is a candidate
    const char* candidates[xc::max_candidates];
    U32 n = 0;
    for (U32 i = 0; catalog && i != catalog->count && n != xc::max_candidates; ++i)
        candidates[n++] = catalog->items[i].id;
    uint8_t* const work = XYF_PTR(uint8_t*, XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes);
    if (!xc::start(c.job, id, candidates, n, work,
                   job_work_end - XYF_JOB_REGION_BEGIN - job_slot_bytes - content_slot_bytes))
        return P::s_bad_request;
    if ((code = enter_writes()) != P::s_ok) return code;
    storage_used = 1;
    writes_due = 1;
    writes_ms = now(); // closed when the switch ends
    c.io.link = 0;
    c.id = ++job_counter;
    c.started_ms = c.ended_ms = now();
    c.longest_ms = 0;
    c.stage =
        file_client::mkdir_start(window_folder).outcome ? cs_switch : cs_opening; // not sent: the first change opens it
    xj::begin(c.intent_file);
    c.source.fd = -1;
    c.prepared = 0;
    c.prepare_step = 0;
    c.replay = replay ? 1u : 0u;
    c.cleaning = 0;
    if (replay) {
        c.intent = recovery_record;
        if (c.stage != cs_opening) c.stage = cs_validate;
        xj::source_begin(c.source, id);
    }
    c.menu = menu ? 1u : 0u;
    c.said_ms = 0;
    c.said_phase = ~0u;
    c.verify_stock = c.restore_stock = c.check_space = false;
    c.write_default = write_default ? 1u : 0u;
    c.once = replay && !recovery_record.write_default ? 1u : 0u; // a boot once's journal ends at its replay
    if (save_active) save_lap(xl::p_switch);
    else xl::begin(save_times, xl::k_switch, now(), xl::p_switch);
    job_kind = 1;
    job_state = job_busy;
    job_usb = menu ? 0u : 1u;
    content_say(c, true);
    return P::s_ok;
}
#include "menu/usb_menu_recovery.ipp"
#include "menu/usb_menu_restore.ipp"
static void intent_pump(ContentSlot& c);
// A check ended, in its window: complete, or the folder that says whether the next start repeats it. Only the menu's
// own check leaves one: a client's (boot.recovery) neither uses up the next start's try nor promises one.
const char* recovery_line XYF_DATA = 0;
static void recovery_mark(ContentSlot& c) {
    if (c.io.lost()) return;
    const U32 error = c.job.error ? c.job.error : c.unreadable ? U32(xc::e_read) : 0u;
    if (!recovery_content) {
        bool again = false;
        if (c.menu) {
            xyf::managed_asset::File found;
            c.io.mkdir(sr::directory);
            const bool first = error && c.io.stat_asset(sr::retry, found) == 1;
            again = (first && !c.io.mkdir(sr::retry)) || c.io.mkdir(sr::checked); // no mark fits: again too
        }
        char code[12];
        code[decimal_text(code, error)] = 0;
        xy_forever::usb_menu::menu_log_event(
            "stock recovery files not saved:", error ? "error" : "a factory file is missing or changed",
            error ? code : "",
            !c.menu ? "" :
            again   ? "the next start tries again" :
                      "not tried again");
        if (error && c.menu)
            recovery_line = again ? "Recovery files not saved. Next start tries again." :
                                    "Recovery files not saved: storage error.";
        if (again || !c.menu) return;
    }
    c.io.rmdir(sr::retry);
}
void content_pump() {
    ContentSlot& c = cslot();
    const U32 start = now();
    if (c.stage == cs_prepare || c.stage == cs_validate) {
        intent_pump(c);
        return;
    }
    if (c.stage == cs_opening) { // A opens its write window
        const file_client::Reply r = file_client::unmount_poll();
        if (r.outcome == file_client::busy) {
            content_say(c, false);
            return;
        }
        if (r.outcome == file_client::link) mounted = file_client::mounted_stale; // past its bound: still out
        if (r.outcome) c.io.link = 1; // the switch fails (link), then closes
        c.stage = c.replay ? cs_validate : cs_switch;
        content_say(c, true);
        if (c.stage == cs_validate) return; // consume the opening owner before source IO
    }
    if (c.stage == cs_switch) {
        const U32 slice = c.verify_stock || c.restore_stock ? recovery_slice_ms : job_slice_ms;
        U32 ph;
        do {
            if (!c.prepared &&
                (c.job.stage == xc::st_saved_list || c.job.stage == xc::st_keep || c.job.stage == xc::st_mark)) {
                c.stage = cs_prepare;
                c.prepare_step = 0;
                ph = xc::phase_inputs;
                break;
            }
            if (c.verify_stock || c.restore_stock) {
                ++c.job.steps;
                if (c.restore_stock) restore_tick(c.job, c.io);
                else recovery_tick(c.job, c.io);
                if (c.verify_stock && c.check_space && c.job.stage == xc::st_done && recovery_os && recovery_content) {
                    c.verify_stock = false; // the list it verified, now for its size
                    c.restore_stock = true;
                    c.job.stage = xc::st_info;
                    c.job.leg = c.job.index = 0;
                    c.job.folder[0] = 0;
                }
                ph = xc::phase(c.job);
            } else ph = xc::step(c.job, c.io);
        } while (ph < xc::phase_done && now() - start < slice);
        if (ph >= xc::phase_done) { // op 9: A rescans, B fetches the catalog
            c.stage = cs_closing;
            // A check for an uninstall, or a stopped one, is not the upgrade's one check.
            if (c.verify_stock && !c.check_space && c.job.error != xc::e_cancelled) recovery_mark(c);
            save_times.compared = c.job.compared;
            save_times.read = c.job.read;
            save_times.written = c.job.written;
            save_times.removed_files = c.job.removed;
            save_times.bytes = c.job.bytes;
            save_lap(xl::p_switch_close);
            if (!save_active) save_log_write(c.job.stage == xc::st_done && !c.io.link); // in its window
            if (c.write_default) settle_begin(); // A writes the default after the close
            else settle_job();
        } else content_say(c, false);
    } else if (c.stage == cs_closing && !closing) {
        if (c.verify_stock || c.check_space) recovery_checked = c.job.stage == xc::st_done && !c.io.link;
        if (c.job.stage == xc::st_done && c.write_default) { // the default, only after a success
            const U32 code = default_commit(xyf::state_write::id_hash(c.job.target));
            if (code != P::s_ok) {
                c.job.stage = xc::st_failed;
                c.job.error = code == P::s_link ? xc::e_link : xc::e_write;
                c.job.code = code;
                xc::note(c.job, "default");
            }
        }
        if (c.job.stage != xc::st_done && journal_present) recovery_offer = 1;
        if (c.job.stage == xc::st_done && journal_present && (c.write_default || c.once)) {
            c.stage = cs_cleanup;
            c.cleaning = 0;
        } else {
            c.ended_ms = now();
            c.stage = cs_ended;
            job_state = job_ended;
            boot_sweep = 3;
            gc_defer_ms = now();
            content_say(c, true);
        }
    } else if (c.stage == cs_cleanup) {
        if (!c.cleaning) {
            U32 code = enter_writes();
            if (code == P::s_ok) code = file_client::mount_ready(mounted);
            if (code != P::s_ok) {
                xc::fail(c.job, xc::e_write, code, "journal cleanup");
                c.stage = cs_closing;
                return;
            }
            storage_used = 1;
            writes_due = 1;
            writes_ms = now();
            ++c.cleaning;
            return;
        }
        // The .old must disappear before the authoritative journal, so a cut cannot resurrect old intent.
        const char* paths[3] = {xj::old, xj::part, xj::path};
        if (c.io.unlink(paths[c.cleaning - 1]) < 0) {
            xc::fail(c.job, xc::e_write, 0, "journal cleanup");
            c.stage = cs_closing;
            settle_begin();
            return;
        }
        if (++c.cleaning == 4) {
            journal_present = 0;
            recovery_offer = 0;
            c.stage = cs_clean_close;
            settle_job();
        }
    } else if (c.stage == cs_clean_close && !closing) {
        c.ended_ms = now();
        c.stage = cs_ended;
        job_state = job_ended;
        boot_sweep = 3;
        gc_defer_ms = now();
        content_say(c, true);
    }
    const U32 pass = now() - start;
    if (pass > c.longest_ms) c.longest_ms = pass;
}

// JOB_STATUS of a content switch (phase inputs / content / finish; done, total: files, but bytes for a stock
// check or restore).
void content_status(uint8_t seq, U32 want) {
    ContentSlot& c = cslot();
    uint8_t* p = files;
    const U32 code = want && want != c.id ? P::s_not_found : P::s_ok;
    P::put32(p, code);
    if (code != P::s_ok) {
        result.last_status = code;
        send(P::t_job_status, seq, p, 4);
        return;
    }
    const bool ended = c.stage == cs_ended;
    const U32 values[11] = {c.id,
                            content_phase(c),
                            c.job.done,
                            c.job.total,
                            ended ? c.job.error : 0u,
                            ended ? c.job.code : 0u,
                            (ended ? c.ended_ms : now()) - c.started_ms,
                            c.job.steps,
                            c.longest_ms,
                            c.job.peak,
                            0};
    for (U32 i = 0; i != 11; ++i) P::put32(p + 4 + 4 * i, values[i]);
    for (U32 i = 0; i != 32; ++i) p[48 + i] = 0;
    const char* detail = c.stage == cs_opening ? opening_text : c.job.detail;
    for (U32 i = 0; i != 31 && detail[i]; ++i) p[48 + i] = uint8_t(detail[i]);
    result.last_status = code;
    job_status_send(seq, p);
}
// ---- The config job (job_kind 2): the saved configuration's record (config.hpp), then the default ---
// Save writes config.json.part, then moves config.json to config.json.old,
// publishes .part as config.json, removes the backup and closes A's window. It then sets the
// default (default_commit) unless it is that entry already. A failure or cut leaves the old record (or only its
// .old, which the reader takes) and the old default. One file request per step, as the content switch.
// Not while the Content page's change is left out on A (content_holds): its end closes A's write window
// (settle_begin), which would end the job's writes midway (e_write, status storage).

static_assert(sizeof(ConfigSlot) < 0x10000u, "configuration writer fits below the save-log workspace");
U32 config_begin(const char* text, U32 length, const char* id, const char* path, const char* old_path,
                 const char* part_path) {
    stop_idle_gc();
    if (job_running() || closing || content_holds() XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    if (!length || length > xyf_core::json::document_bytes) return P::s_bad_request;
    U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok || (code = enter_writes()) != P::s_ok) return code;
    ConfigSlot& g = gslot();
    for (U32 i = 0; i != length; ++i) g.text[i] = text[i];
    g.path = path;
    g.old_path = old_path;
    g.part_path = part_path;
    g.length = length;
    g.at = 0;
    g.fd = -1;
    g.step = cg_open;
    g.error = g.code = g.had = 0;
    g.io.link = 0;
    g.hash = id && *id ? xyf::state_write::id_hash(id) : 0u;
    storage_used = 1;
    writes_due = 1;
    writes_ms = now(); // closed when the record is in
    g.cleaning = 0;
    g.id = ++job_counter;
    g.started_ms = g.ended_ms = now();
    job_kind = 2;
    job_state = job_busy;
    job_usb = 0;
    if (save_active && xt::same(path, xg::path)) save_lap(xl::p_config); // a Save's record
    return P::s_ok;
}
// The job's default is the default already: A writes none.
static bool default_already(const ConfigSlot& g) {
    const xyf::catalog::Catalog* catalog = xyf_boot::catalog();
    return catalog && catalog->default_index < catalog->count &&
           xyf::state_write::id_hash(catalog->items[catalog->default_index].id) == g.hash;
}
static void config_step(ConfigSlot& g) {
    const U32 failed = g.step;
    switch (g.step) {
    case cg_open:
        g.fd = g.io.open(g.part_path, true);
        if (g.fd >= 0) g.step = cg_write;
        break;
    case cg_write: {
        const U32 want = g.length - g.at < file_client::chunk ? g.length - g.at : file_client::chunk;
        const int put = g.io.write(g.fd, reinterpret_cast<const uint8_t*>(g.text + g.at), want);
        if (put > 0 && U32(put) <= want) {
            g.at += U32(put);
            if (g.at == g.length) g.step = cg_close;
        }
        break;
    }
    case cg_close:
        if (!g.io.close(g.fd)) g.step = cg_stat;
        g.fd = -1;
        break;
    case cg_stat: {
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(g.path, record);
        if (r.outcome) {
            g.io.fail(r);
            break;
        }
        if (r.value != 0 && r.error != file_client::enoent) break;
        g.had = r.value == 0 ? 1u : 0u;
        g.step = g.had ? cg_unlink_old : cg_in;
        break;
    }
    case cg_unlink_old:
        if (g.io.unlink(g.old_path) >= 0) g.step = cg_away;
        break; // a stale .old
    case cg_away:
        if (!g.io.rename(g.path, g.old_path)) g.step = cg_in;
        break;
    case cg_in:
        if (!g.io.rename(g.part_path, g.path)) g.step = g.had ? cg_drop : cg_closing;
        break;
    case cg_drop:
        if (g.io.unlink(g.old_path) >= 0) g.step = cg_closing;
        break;
    default: return;
    }
    if (g.step == failed) { // this step failed: nothing more is written
        g.error = g.io.lost() ? xc::e_link : failed == cg_away || failed == cg_in ? xc::e_rename : xc::e_write;
        g.code = g.io.lost() ? P::s_link : P::s_storage;
        g.step = cg_closing;
    }
    if (g.step == cg_closing) { // op 9: A rescans, B fetches the catalog (config.json)
        if (save_active && xt::same(g.path, xg::path)) save_log_write(!g.error && !g.io.link); // the Save's line
        const bool config = xt::same(g.path, xg::path);
        if (config && !default_already(g)) return settle_begin(); // A writes the default after the close
        if (!config && writes_due) settle_quiet = 1; // settings.json, the plan's record: no catalog fetch
        settle_job();
    }
}
void config_pump() {
    ConfigSlot& g = gslot();
    const U32 start = now();
    while (g.step < cg_closing && now() - start < job_slice_ms) config_step(g);
    if (g.step == cg_cleanup) {
        if (!g.cleaning) {
            U32 code = enter_writes();
            if (code == P::s_ok) code = file_client::mount_ready(mounted);
            if (code != P::s_ok) {
                g.error = xc::e_write;
                g.code = code;
                g.step = cg_clean_close;
                return;
            }
            storage_used = 1;
            writes_due = 1;
            writes_ms = now();
            ++g.cleaning;
            return;
        }
        const char* paths[3] = {xj::old, xj::part, xj::path};
        if (g.io.unlink(paths[g.cleaning - 1]) < 0) {
            g.error = xc::e_write;
            g.step = cg_clean_close;
            settle_job();
            return;
        }
        if (++g.cleaning == 4) {
            journal_present = 0;
            recovery_offer = 0;
            g.step = cg_clean_close;
            settle_job();
        }
        return;
    }
    if (g.step == cg_clean_close && !closing) {
        g.step = cg_ended;
        g.ended_ms = now();
        job_state = job_ended;
        boot_sweep = 3;
        gc_defer_ms = now();
        return;
    }
    if (g.step != cg_closing || closing) return;
    if (!g.error && g.hash && !default_already(g)) {
        const U32 code = default_commit(g.hash);
        if (code != P::s_ok) {
            g.error = code == P::s_link ? xc::e_link : xc::e_write;
            g.code = code;
        }
    }
    if (!g.error && g.hash && journal_present && g.hash == xyf::state_write::id_hash(recovery_record.target)) {
        g.step = cg_cleanup;
        return; // native Save retains intent through its config + default commit
    }
    g.step = cg_ended;
    g.ended_ms = now();
    job_state = job_ended;
    boot_sweep = 3;
    gc_defer_ms = now();
}
// JOB_STATUS of the config job: the switch's fields (phase 0 running, done 8, failed 9; done, total: steps).
void config_status(uint8_t seq, U32 want) {
    ConfigSlot& g = gslot();
    uint8_t* p = files;
    const U32 code = want && want != g.id ? P::s_not_found : P::s_ok;
    P::put32(p, code);
    if (code != P::s_ok) {
        result.last_status = code;
        send(P::t_job_status, seq, p, 4);
        return;
    }
    const bool ended = g.step == cg_ended;
    const U32 values[11] = {g.id,
                            ended ? (g.error ? U32(xc::phase_failed) : U32(xc::phase_done)) : 0u,
                            g.step,
                            cg_ended,
                            ended ? g.error : 0u,
                            ended ? g.code : 0u,
                            (ended ? g.ended_ms : now()) - g.started_ms,
                            g.step,
                            0,
                            0,
                            0};
    for (U32 i = 0; i != 11; ++i) P::put32(p + 4 + 4 * i, values[i]);
    for (U32 i = 0; i != 32; ++i) p[48 + i] = 0;
    const char detail[] = "config";
    for (U32 i = 0; detail[i]; ++i) p[48 + i] = uint8_t(detail[i]);
    result.last_status = code;
    job_status_send(seq, p);
}
static void intent_failure(ContentSlot& c, const char* why) {
    if (c.source.fd >= 0 && !c.io.lost()) c.io.close(c.source.fd);
    c.source.fd = -1;
    if (c.intent_file.fd >= 0 && !c.io.lost()) c.io.close(c.intent_file.fd);
    c.intent_file.fd = -1;
    xc::fail(c.job, c.io.lost() ? xc::e_link : xj::same(why, "journal write") ? xc::e_write : xc::e_content, 0, why);
    if (journal_present) recovery_offer = 1;
    c.stage = cs_switch; // ordinary failure/close path keeps USB and job.status alive
}
static void intent_pump(ContentSlot& c) {
    if (c.stage == cs_validate) {
        const int r = xj::source_step(c.source, c.io);
        if (!r) return;
        const xj::Identity& expected = c.intent.undo ? c.intent.from : c.intent.to;
        if (r < 0 || !xj::equal(c.source.identity, expected)) {
            intent_failure(c, "source missing or changed");
            return;
        }
        if (c.prepare_step == 4) {
            c.stage = cs_prepare;
            return;
        }
        c.prepared = 1;
        c.stage = cs_switch;
        return;
    }
    if (!c.prepare_step) {
        if (c.replay) {
            c.prepared = 1;
            c.stage = cs_switch;
            return;
        }
        // a stock restore's only way back is the OS whose files it is about to move
        xj::copy(c.intent.target, c.restore_stock ? c.job.state.entry : c.job.target);
        const char* previous = c.job.state.kind == xc::installed ? c.job.state.entry :
                               c.job.state.kind == xc::official && c.job.candidate < c.job.candidate_count ?
                                                                   c.job.candidates[c.job.candidate] :
                                                                   "";
        const xyf::catalog::Catalog* cat = xyf_boot::catalog();
        if (c.job.state.kind == xc::official && cat && cat->default_index < cat->count &&
            (cat->items[cat->default_index].flags & xyf::catalog::flag_usable))
            previous = cat->items[cat->default_index].id; // actual previous default, even when catalogs are shared
        if (!xyf::store::valid_id(previous) && cat && cat->default_index < cat->count)
            previous = cat->items[cat->default_index].id;
        // Deleting the active firmware is legal. With no surviving previous package
        // there is no undo source. Both journal directions can finish the new target.
        bool retained = false;
        for (U32 i = 0; cat && i < cat->count; ++i)
            if (xt::same(cat->items[i].id, previous)) retained = true;
        if (!retained) previous = c.job.target;
        xj::copy(c.intent.previous, previous);
        // Save also commits this default after its configuration record; a boot once never does
        c.intent.write_default = c.once ? 0u : 1u;
        c.intent.undo = 0;
        xj::source_begin(c.source, c.intent.target);
        c.prepare_step = 1;
        return;
    }
    if (c.prepare_step < 3) {
        const int r = xj::source_step(c.source, c.io);
        if (!r) return;
        if (r < 0) {
            intent_failure(c, "source missing or changed");
            return;
        }
        if (c.prepare_step == 1) {
            c.intent.to = c.source.identity;
            xj::source_begin(c.source, c.intent.previous);
            c.prepare_step = 2;
            return;
        }
        c.intent.from = c.source.identity;
        xj::begin(c.intent_file);
        c.intent_file.n = xj::format(c.intent, c.intent_file.text);
        c.prepare_step = 3;
        return;
    }
    const int r = xj::write_step(c.intent_file, c.io);
    if (!r) return;
    if (r < 0) {
        intent_failure(c, "journal write");
        return;
    }
    recovery_record = c.intent;
    journal_present = 1;
    c.prepared = 1;
    c.stage = cs_switch;
}
bool content_pending(const char* id) {
    return journal_present && (xj::same(id, recovery_record.previous) || xj::same(id, recovery_record.target));
}
U32 content_begin(const char* id, bool menu, bool write_default) {
    if (recovery_pending || recovery_offer >= 2) return P::s_busy;
    if (!journal_present) return content_start(id, menu, write_default, false);
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!xj::same(id, recovery_record.previous) && !xj::same(id, recovery_record.target)) return P::s_state;
    // Persist the undo direction before its first live change. Interrupted undo replays undo.
    const bool undo = xj::same(id, recovery_record.previous);
    // A Save's journal commits the default either way; a boot once's only when the caller sets one.
    const U32 code = content_start(id, menu, recovery_record.write_default || write_default, true);
    if (code != P::s_ok) return code;
    ContentSlot& c = cslot();
    c.intent.undo = undo ? 1u : 0u;
    if (c.intent.undo != recovery_record.undo) {
        // source validation first, then publication, then the existing content job
        c.prepared = 0;
        c.prepare_step = 4;
        xj::begin(c.intent_file);
        c.intent_file.n = xj::format(c.intent, c.intent_file.text);
    }
    recovery_offer = 0;
    return P::s_ok;
}
static volatile U32 recovery_scan XYF_DATA = 0;
void recovery_turn() {
    if (job_state == job_busy || package_active || reporting) return;
    const U32 view = xyf_boot::storage_view();
    if (view == xyf::menu::storage_unavailable) {
        recovery_pending = 0;
        recovery_scan = 3;
        return; // preserve storage errors; retry intent scan after mount recovery
    }
    if (recovery_scan == 3 && view == xyf::menu::storage_ready) {
        recovery_pending = 1;
        recovery_scan = 0;
    }
    if (!recovery_pending) return;
    if (closing || uploading() XYF_OR_MTP_BUSY || !menu_link::usb_idle() || view != xyf::menu::storage_ready) return;
    ContentSlot& c = cslot();
    if (!recovery_scan) {
        if (!a_serving() || file_client::mount_ready(mounted) != P::s_ok) return;
        c.io.link = 0;
        xj::begin(c.intent_file);
        recovery_scan = 1;
        return;
    }
    const int r = xj::read_step(c.intent_file, c.io);
    if (!r) return;
    recovery_pending = 0;
    if (r == 2) return;
    journal_present = 1;
    const int parsed = r < 0 ? -1 : xj::parse(c.intent_file.text, c.intent_file.n, recovery_record);
    if (parsed < 0) {
        recovery_offer = parsed == -2 ? 3u : 2u;
        say("Content journal needs attention",
            parsed == -2 ? "Newer journal version" : "Invalid journal; kept unchanged");
        return;
    }
    // a boot once's journal (no default) that outlived its switch goes back to the previous entry, never to a
    // new default; its replay ends the journal (content_start).
    const bool once = !recovery_record.write_default;
    const char* id = recovery_record.undo || once ? recovery_record.previous : recovery_record.target;
    const U32 code = content_start(id, true, !once, true);
    if (code != P::s_ok) {
        recovery_offer = 1;
        return;
    }
    if (once) cslot().intent.undo = 1; // the source checked is the previous entry's
}
}
