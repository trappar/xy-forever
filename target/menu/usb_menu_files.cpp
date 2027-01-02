// XY Forever USB service (usb_menu.hpp): READ_FILE, SCREEN, PEEK, PUT, a prepared pick, LIBRARY_BOOT.
#include "platform/copy.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_menu_log.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_uninstall.hpp"
namespace usb_service {
// READ_FILE: payload "/yaffs2/..." NUL [u32 offset, u32 length]. Reply: u32
// status, then data: the whole file (<= max_data), or the range (length <=
// read_range_max; fewer bytes = end of file).
void read_file(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 path_bytes = P::field_end(payload, length);
    const bool ranged = path_bytes + 9 == length;                  // NUL + u32 offset + u32 length
    if (length < 9 || path_bytes + 1 > storage_server::max_path || (path_bytes + 1 != length && !ranged)) {
        status_only(P::t_read_file, seq, P::s_bad_request);
        return;
    }
    const U32 offset = ranged ? P::get32(payload + path_bytes + 1) : 0;
    const U32 want = ranged ? P::get32(payload + path_bytes + 5) : P::max_data;
    if (!want || want > (ranged ? read_range_max : P::max_data)) {
        status_only(P::t_read_file, seq, P::s_bad_request);
        return;
    }
    if (!a_serving()) {
        status_only(P::t_read_file, seq, P::s_link);
        return;
    }
    uint32_t bytes = 0;
    file_client::Open left;
    const U32 code = file_client::read_file(reinterpret_cast<const char*>(payload), offset, ranged, files + 4, want,
                                            bytes, mounted, &left);
    ++result.reads;
    result.read_bytes += bytes;
    P::put32(files, code);
    result.last_status = code;
    send(P::t_read_file, seq, files, 4 + (code == P::s_ok ? bytes : 0));
    // The probe and close after the reply, while the host sends its next request (this pays
    // for the a_serving() check); past its bound either marks the mount stale (op 9 before the next open).
    file_client::finish_read(left, mounted);
}

U32 mount_ready() { return file_client::mount_ready(mounted); }
U32 reach_storage() { return a_serving() ? mount_ready() : U32(P::s_link); }
U32 read_whole(const char* path, void* out, U32 capacity, uint32_t& bytes) {
    return file_client::read_file(path, 0, false, static_cast<uint8_t*>(out), capacity, bytes, mounted);
}
U32 read_first(const char* path, void* out, U32 capacity, uint32_t& bytes) {
    return file_client::read_file(path, 0, true, static_cast<uint8_t*>(out), capacity, bytes, mounted);
}

volatile U32 home XYF_DATA = 0;             // our reboot -> the menu is home
volatile U32 home_greeted XYF_DATA = 0;
volatile U32 menu_usb XYF_DATA = 0;     // USB kept up for the menu
void say(const char* a, const char* b, const char* c, const char* d) {
    menu_log_add(true, a, b, c, d); // what the service says goes to the log: the menu has the screen
}

// SCREEN: reply u32 status, u32 framebuffer address, then up to
// read_range_max bytes of the framebuffer at offset. Reads memory only.
void screen(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 fb = key_ui::frame_shown();
    const U32 offset = length == 4 ? P::get32(payload) : screen_bytes;
    if (fb < 0x80000000u || fb > 0x90000000u - screen_bytes || (fb & 1u) || offset >= screen_bytes) {
        uint8_t p[8];
        P::put32(p, P::s_range);
        P::put32(p + 4, fb);
        send(P::t_screen, seq, p, 8);
        return;
    }
    const U32 n = screen_bytes - offset < read_range_max ? screen_bytes - offset : read_range_max;
    cache_lines(fb + offset, n, true);                 // the display path writes it by DMA/cache
    P::put32(files, P::s_ok);
    P::put32(files + 4, fb);
    for (U32 i = 0; i != n; ++i) files[8 + i] = byte(fb + offset + i);
    send(P::t_screen, seq, files, 8 + n);
}

// Read-only diagnostics: compare stock code in memory with the authenticated image (CRC
// spans), and read the stock interrupt tables (L1 data). Never L1 instruction memory
// (data loads from it stall the processor) or anything else.
static bool within(U32 address, U32 bytes, U32 start, U32 end) { return address >= start && address <= end - bytes; }
static bool peek_allowed(U32 address, U32 bytes) {
    return bytes && bytes <= read_range_max &&
           (within(address, bytes, 0x88000000u, 0x88b00000u) || within(address, bytes, 0x08000000u, 0x08040000u) ||
            within(address, bytes, 0x11b00000u, 0x11b02000u) ||  // L1 data: stock IRQ/driver tables
            within(address, bytes, 0x8bfff000u, 0x8bfff800u) ||  // the reboot-marker page
            within(address, bytes, 0x8b810000u, 0x8b811000u));   // the menu's catalog (xyf_boot catalog_buffer)
}
// Interrupt-controller state, 32-bit reads only, and only registers the stock
// bootloader itself reads or writes: SEC0 GCTL/GSTAT, FCTL/FSTAT, core interface 0
// CCTL/CSTAT, SCTL/SSTAT of sources 0..0x4f (stock uses up to 0x4e); core IMASK/IPEND/ILAT.
// 095 allowed SCTL of sources 0..127: one 1 KiB read of them hung b (2026-11-13), most
// likely on a source the BF707 does not implement.
static bool mmr_allowed(U32 address, U32 bytes) {
    return bytes && bytes <= read_range_max && !(address & 3u) && !(bytes & 3u) &&
           (within(address, bytes, 0x20004000u, 0x20004008u) || within(address, bytes, 0x20004010u, 0x20004018u) ||
            within(address, bytes, 0x20004400u, 0x20004408u) || within(address, bytes, 0x20004800u, 0x20004a80u) ||
            within(address, bytes, 0x1fc02104u, 0x1fc02110u) ||
            // the CPLB tables, data (L1DM_DCTL, DCPLB_ADDR0..15, DCPLB_DATA0..15) and instruction (L1IM_ICTL,
            // ICPLB_ADDR0..15, ICPLB_DATA0..15): the SPI2 window's entries as cold start left them
            within(address, bytes, 0x1fc00004u, 0x1fc00008u) || within(address, bytes, 0x1fc00100u, 0x1fc00140u) ||
            within(address, bytes, 0x1fc00200u, 0x1fc00240u) || within(address, bytes, 0x1fc01004u, 0x1fc01008u) ||
            within(address, bytes, 0x1fc01100u, 0x1fc01140u) || within(address, bytes, 0x1fc01200u, 0x1fc01240u) ||
            // RCU0 registers the stock reset 11a03518 writes: CTL/STAT, 0x1c, 0x68
            within(address, bytes, 0x20000000u, 0x20000008u) || within(address, bytes, 0x2000001cu, 0x20000020u) ||
            within(address, bytes, 0x20000068u, 0x2000006cu) ||
            within(address, bytes, 0x20046000u,
                   0x2004600cu));   // WDOG0 CTL/CNT/STAT only (not +0xc: a read hung b)
}
void peek(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 address = length == 8 ? P::get32(payload) : 0, bytes = length == 8 ? P::get32(payload + 4) : 0;
    const bool mmr = mmr_allowed(address, bytes);
    if (!mmr && !peek_allowed(address, bytes)) {
        status_only(P::t_peek, seq, P::s_range);
        return;
    }
    P::put32(files, P::s_ok);
    P::put32(files + 4, address);
    if (mmr)
        for (U32 i = 0; i != bytes; i += 4)   // system MMRs with the anomaly 19000058 workaround; core MMRs plainly
            P::put32(files + 8 + i, xyf::smmr::is(address) ? xyf::smmr::read32(address + i) : word(address + i));
    else
        for (U32 i = 0; i != bytes; ++i) files[8 + i] = byte(address + i);
    send(P::t_peek, seq, files, 8 + bytes);
}

void put_begin(uint8_t seq, const uint8_t* payload, U32 length) {
    // Any stage.begin, refused or not, forgets the earlier staging: no stage.data after a
    // refused one writes into the old announcement or continues its hashes.
    put_expected = 0;
    result.put_ok = 0;
    result.put_received = 0;
    result.put_size = 0;
    result.put_crc = 0;
    if (length != 4 + 4 + 32) {
        status_only(P::t_put_begin, seq, P::s_bad_request);
        return;
    }
    const U32 size = P::get32(payload);
    if (!size || size > image_capacity) {
        status_only(P::t_put_begin, seq, P::s_too_large);
        return;
    } // any size
    put_expected = size;
    put_ms = now();
    result.put_size = size;
    result.put_crc = P::get32(payload + 4);
    for (U32 i = 0; i != 32; ++i) put_sha[i] = payload[8 + i];
    put_running_crc = 0;
    put_hash().reset();
    status_only(P::t_put_begin, seq, P::s_ok);
}

void put_data(uint8_t seq, const uint8_t* payload, U32 length) {
    if (!put_expected || length < 5) {
        status_only(P::t_put_data, seq, P::s_state);
        return;
    }
    put_ms = now();
    const U32 offset = P::get32(payload), n = length - 4;
    // A resend of bytes already received unchanged (the host's retry after a lost reply) is
    // ok with the count unchanged; it neither stores nor hashes them again.
    bool again = offset < result.put_received && offset + n <= result.put_received;
    for (U32 i = 0; again && i != n; ++i) again = staged[offset + i] == payload[4 + i];
    if (again) {
        uint8_t p[8];
        P::put32(p, P::s_ok);
        P::put32(p + 4, result.put_received);
        send(P::t_put_data, seq, p, 8);
        return;
    }
    if (offset != result.put_received || offset + n > put_expected) {
        status_only(P::t_put_data, seq, P::s_range);
        return;
    }
    xyf::bytes::copy(staged + offset, payload + 4, n);
    result.put_received = offset + n;
    uint8_t p[8];
    P::put32(p, P::s_ok);
    P::put32(p + 4, result.put_received);
    send(P::t_put_data, seq, p, 8);
    put_running_crc = xyf::crc::update(put_running_crc, staged + offset, n); // while the host sends the next piece:
    put_hash().update(staged + offset, n); // the staged bytes themselves, what an install writes
}

bool sha_equal(const uint8_t* a, const uint8_t* b) {
    U32 d = 0;
    for (U32 i = 0; i != 32; ++i) d |= a[i] ^ b[i];
    return !d;
}
bool sha_of(const uint8_t* data, U32 n, xyf_core::hash::Digest& digest) {
    xyf_core::hash::Sha256 h;
    return h.update(data, n) && h.finish(digest);
}
// want is the SHA-256 of data's n bytes (a request's confirmation).
bool sha_is(const uint8_t* data, U32 n, const uint8_t* want) {
    xyf_core::hash::Digest d;
    return sha_of(data, n, d) && sha_equal(d.bytes, want);
}

void put_end(uint8_t seq) {
    U32 code = P::s_ok;
    xyf_core::hash::Digest digest;
    // A repeated stage.end (the host's retry after a lost reply) answers ok again and keeps
    // the staging; the hashes were checked once and finish() must not run twice.
    if (result.put_ok && put_expected && result.put_received == put_expected) {
        status_only(P::t_put_end, seq, P::s_ok);
        return;
    }
    if (!put_expected || result.put_received != put_expected) code = P::s_state;
    else if (put_running_crc != result.put_crc) code = P::s_crc;
    else if (!put_hash().finish(digest) || !sha_equal(digest.bytes, put_sha)) code = P::s_sha;
    result.put_ok = code == P::s_ok;
    if (!result.put_ok) put_expected = 0;
    status_only(P::t_put_end, seq, code);
}

// Structural checks before anything is written (refuse on any doubt). previous (the uninstall job only): the
// SHA-256 of the library's previous entry, accepted instead of stock 1.2.1; never an XY Forever image.
U32 validate_image(U32 size, bool uninstall, const uint8_t* previous) {
    const bool descriptor = has_descriptor(staged, size);
    if (previous ? descriptor || !sha_equal(put_sha, previous) : !accept_image(uninstall, descriptor, size, put_sha))
        return P::s_image;
    static const xyf_core::Range allowed[] = {
        {0x08000000u, 0x08100000u}, {0x11800000u, 0x11c00000u}, {0x80000000u, 0x90000000u}};
    const xyf_core::Policy policy = {allowed, 3, 0, 0};
    xyf_core::Summary summary;
    if (xyf_core::inspect(staged, size, policy, summary) != xyf_core::Error::ok) return P::s_image;
    return P::s_ok;
}

// Sectors of the selected boot partition into the read-back buffer. False: still an error after several tries.
const U32 boot_tries = 8;
bool read_boot(U32 sector, U32 count) {
    uint8_t* const back = XYF_PTR(uint8_t*, readback_buffer);
    for (U32 tries = 0; tries != boot_tries; ++tries) {
        cache_lines(readback_buffer, count * 512, true);
        const U32 error = sector ? read_sectors(sector, back, count) : read_sector0(0, back);
        cache_lines(readback_buffer, count * 512, true);
        if (!error) return true;
    }
    return false;
}

// One look for boot_partition(). seen: the CRC-32 of every sector 0 it read.
U32 boot_look(U32& seen) {
    const uint8_t* const back = XYF_PTR(const uint8_t*, readback_buffer);
    seen = 0;
    for (U32 p = 1; p <= 2; ++p) {
        for (U32 tries = 0; select_partition(p) != 0; ++tries)
            if (tries == boot_tries) return boot_unread;
        if (!read_boot(0, 1)) return boot_unread;
        seen = xyf::crc::update(seen, back, 512);
        if (back[12]) return p;
    }
    return boot_none;
}
// The partition the stock reader opens at the next start: 1 while its active byte is set, else 2, and it never tries
// the other (88a072d4, 88a07480). Left selected, its sector 0 in the read-back buffer. boot_none: neither is active;
// boot_unread: a sector 0 it depends on can't be read, or no three looks in a row were the same (a read can be wrong
// without an error), so nobody knows.
U32 boot_partition() {
    U32 last = 0, same = 0;
    for (U32 looks = 0; looks != boot_tries; ++looks) {
        U32 seen;
        const U32 p = boot_look(seen);
        if (p == boot_unread) break;
        same = same && seen == last ? same + 1 : 1;
        last = seen;
        if (same == 3) return p;
    }
    return boot_unread;
}

// Read the freshly written boot partition back and compare every byte.
U32 verify(U32 size, U32 crc) {
    uint8_t* back = XYF_PTR(uint8_t*, readback_buffer);
    // The reader opens other versions differently, and byte 13 says if it decrypts: both as the writer meant them.
    const U32 first = boot_partition();
    const U32 active = first != boot_none && first != boot_unread && header_matches(back, size, crc) &&
                               back[13] == XYF_PTR(const uint8_t*, writer_header)[13] ?
                           first :
                           0;
    result.verify_partition = active;
    U32 code = P::s_install;
    if (active) {
        code = P::s_ok;
        const U32 sectors = (size >> 9) + 1; // as the stock reader 88a07240
        for (U32 s = 0; s < sectors && code == P::s_ok; s += readback_sectors) {
            const U32 count = sectors - s < readback_sectors ? sectors - s : readback_sectors;
            if (!read_boot(1 + s, count)) {
                code = P::s_install;
                break;
            }
            const U32 base = s * 512, limit = size - base < count * 512 ? size - base : count * 512;
            for (U32 i = 0; i != limit; ++i)
                if (back[i] != staged[base + i]) {
                    ++result.verify_mismatch;
                    code = P::s_install;
                    break;
                }
            result.verify_sectors = s + count;
            install_progress(2, s + count, sectors);
            tick();
        }
    }
    for (U32 tries = 0; tries != 8 && select_partition(0) != 0; ++tries) {} // back to the user partition
    return code;
}

// A keeps its read-write window across this boot's FILE_WRITEs. B closes it (op 9, bounded)
// once no write came for storage_server::window_settle_ms, and before a command A would close it
// for (install, set default, CONTINUE, REBOOT): A closing it in its own loop (window_idle_ms, the
// fallback) would leave B's probes unanswered while yaffs writes its checkpoint. Then B fetches the
// catalog A scanned again after the close and the menu shows it (no fresh boot).
volatile U32 writes_due XYF_DATA = 0;
volatile U32 writes_ms XYF_DATA = 0;
// 1 while an op 9 started by settle_begin is out (file commands answer busy: storage_held).
volatile U32 closing XYF_DATA = 0;
// the next close ends a settings.json save: no catalog fetch (the library is unchanged and the menu keeps its
// row, unless the window also changed the library: file_client::library_touched). Taken by that close's settle_end.
U32 settle_quiet XYF_DATA = 0;
// Every close from the confirmed job (including its content switch and tidy) must acknowledge
// success. No close needed leaves this clear; stale close results from earlier work do not count.

bool uninstall_close_failed XYF_DATA = false;
static void settle_end(U32 v, bool catalog);
// A boot plan's jobs share a write window (window_keep, from mods_io's window_follow): every close costs a yaffs
// checkpoint, a read-only mount and A's library scan. While the plan keeps it, a job's end (settle_job) leaves it open.
// The record's end closes it when the default changes (settle_begin): A writes the default after that. Whatever else
// closes it (A by itself after window_idle_ms) costs one more window: every job enters it again.
static volatile U32 window_kept XYF_DATA = 0;
static volatile U32 kept_catalog XYF_DATA = 0; // a job that left it open wanted the catalog fetched after the close
void settle_writes(bool catalog) {
    if (!writes_due) return;
    writes_due = 0;
    U32 v = ~0u;
    if (menu_link::usb_command(storage_server::command_item)) { // A in RPC mode for op 9
        read_enabled = 1;
        const file_client::Reply u = file_client::unmount(); // op 9: 1, or 3 = closed the window
        if (!u.outcome) v = U32(u.value);
    }
    settle_end(v, catalog);
}
// The same close at a job's end without waiting in op 9: yaffs's
// checkpoint after megabytes took 0.3 s to about 17 s on the device, and B's loop answered no USB
// meanwhile (not even HELLO). settle_turn, every pass, ends it once A answered or the bound passed (then
// no catalog fetch: it would find the request still out and end the link; a late answer frees it).
void settle_begin() {
    if (!writes_due) return;
    writes_due = 0;
    if (menu_link::usb_command(storage_server::command_item)) { // A in RPC mode for op 9
        read_enabled = 1;
        if (!file_client::unmount_start().outcome) {
            closing = 1;
            return;
        }
    }
    settle_end(~0u, true);
}
void settle_job() {
    if (!window_kept || !writes_due) return settle_begin();
    if (!settle_quiet) kept_catalog = 1;
    settle_quiet = 0;
    writes_ms = now();
}
void settle_turn() {
    if (!closing) return;
    const file_client::Reply u = file_client::unmount_poll();
    if (u.outcome == file_client::busy) return;
    closing = 0;
    settle_end(u.outcome ? ~0u : U32(u.value), !u.outcome); // past its bound: no catalog request
}
static void settle_end(U32 v, bool catalog) {
    if (uninstall_active() && v != 1 && v != 3) uninstall_close_failed = true;
    storage_server::Result& s = storage_server::result;
    mounted = v == ~0u ? file_client::mounted_stale : 0;
    s.b_window = v;
    if (v == 3) ++s.b_windows;
    const bool quiet = settle_quiet != 0;
    settle_quiet = 0;
    if (!catalog || (quiet && !file_client::library_touched)) return;
    file_client::library_touched = 0;
    kept_catalog = 0;
    if (xyf_boot::refresh_catalog()) ++s.b_catalogs;
    key_ui::refresh_catalog();
}

}
namespace xy_forever { namespace usb_menu {
void window_keep() { window_kept = 1; }
bool window_held() { return window_kept && (writes_due || kept_catalog); }
// Not under a running job, which may write in it (a setting's save): the plan asks again every pass.
void window_release() {
    if (!window_kept || job_running_not_gc()) return;
    window_kept = 0;
    if (kept_catalog) writes_due = 1; // closed meanwhile: the fetch is still owed (op 9 then closes nothing)
    else if (writes_due) settle_quiet = 1;
    kept_catalog = 0;
    settle_begin();
}
}}
namespace usb_service {
// The catalog item B's menu lists for a library id, or 0.
const xyf::catalog::Item* catalog_item(const char* id) {
    const xyf::catalog::Catalog* catalog = xyf_boot::catalog();
    for (U32 i = 0; catalog && i != catalog->count; ++i)
        if (xt::same(catalog->items[i].id, id)) return &catalog->items[i];
    return 0;
}

// a request's library id (n bytes, n <= max_id), out of the receive frame before settle_writes: its catalog
// fetch runs the link session, whose scratch is the frame's memory (usb_menu.hpp rx_frame), so the frame's id is
// gone after it (a boot by name right after a file write answered not_found).
void frame_id(char* out, const char* id, U32 n) {
    for (U32 k = 0; k != n; ++k) out[k] = id[k];
    out[n] = 0;
}

// the first storage write run on hardware. config.startup with prepare: b passes CRC-32(id) to a as
// eight tagged nibble commands (low three bits 0) and a commit; a looks up the unique usable entry and writes the
// next A/B state slot. The write result is in a's report (a_state_write); the host verifies by READ_FILE of the slot.

// The A/B state write of the default (the entry with this id hash): eight tagged nibble commands and the commit,
// the barrier, B's catalog fetched again and checked. Also the content switch's last step.
U32 default_commit(U32 hash) {
    U32 code = P::s_ok;
    for (U32 k = 0; k != 8 && code == P::s_ok; ++k)
        if (!menu_link::usb_command_value(xyf::state_write::id_nibble_command(hash, k))) code = P::s_link;
    if (code == P::s_ok && !menu_link::usb_command(xyf::state_write::item_set_default_by_id)) code = P::s_link;
    if (code == P::s_ok) {
        // a writes right after it answers the commit. One more command is the barrier:
        // a's loop answers it only once the write has returned (bounded).
        menu_link::usb_patience(write_patience_ms);
        if (!menu_link::usb_command(storage_server::usb_mode_item)) code = P::s_link;
        menu_link::usb_patience(0);
        // The barrier covers A's write and rescan. Refresh B and the displayed
        // default before reporting success; disk read-back alone misses stale UI.
        if (!xyf_boot::refresh_catalog()) code = P::s_link;
        key_ui::refresh_catalog();
        const xyf::catalog::Catalog* catalog = xyf_boot::catalog();
        if (code == P::s_ok && (!catalog || catalog->default_index >= catalog->count ||
                                !(catalog->items[catalog->default_index].flags & xyf::catalog::flag_usable) ||
                                xyf::state_write::id_hash(catalog->items[catalog->default_index].id) != hash))
            code = P::s_storage;
    }
    return code;
}
// config.startup with prepare: request_id (n bytes, checked by the caller) picked and made ready now, its content
// put in place and it made the default. Its status: ok, started (the content switch runs as a job, then the default
// is written), or why not: the save-only pick's refusals first (mods_io startup_check: not found, not a firmware
// that boots alone, marked for deletion, a sequence running).
U32 prepare_now(const char* request_id, U32 n) {
    U32 code = P::s_ok;
    char id[xyf::store::max_id + 1] = {};
    frame_id(id, request_id, n);
    const U32 hash = xyf::state_write::id_hash(id);
    // A writes the default only with no file or folder of B's open (a_set_default): the menu's background pack scan,
    // which keeps its folder open between passes and starts after every pack change saved (content_stale), is ended
    // first; it starts again on its own. Left open, A wrote nothing and this answered storage.
    if (code == P::s_ok) pack_scan_end();
    if (code == P::s_ok) settle_writes();
    if (code == P::s_ok) code = xy_forever::mods_io::startup_check(id); // the catalog as A has it now
    // An entry whose content is not installed never becomes the default as it is (nothing sent to A);
    // The content switch installs it first (a job) and writes the default when it succeeded.
    const xyf::catalog::Item* item = code == P::s_ok ? catalog_item(id) : 0;
    if (item && ((item->flags & xyf::catalog::flag_content_missing) || content_pending(id))) {
        code = content_begin(id, false);
        if (code == P::s_ok) code = P::s_started;
    }
    if (code == P::s_ok) code = default_commit(hash);
    if (code == P::s_ok || code == P::s_started) xy_forever::mods_io::startup_pick_id(id); // the startup
    // firmware
    return code;
}

// LIBRARY_BOOT: payload = library id NUL + 32-byte confirmation (the SHA-256 of the id
// bytes). A boot once of that entry (key_ui.cpp: xyf_boot::choose of its catalog index, as home_pump
// leaves the menu): no boot over a lost link (link); the entry must be in B's catalog (not_found;
// written entries are fetched first: settle_writes) and usable, i.e. have an os.ldr, as xyf_menu's
// usable() (state), and its content installed (no_content). The default and the state slots stay. With the
// menu's converge sequence (the product) it runs as menu.converge mode 2 (busy while a save is written): the saved pack
// changes first, then the boot; else returns the catalog index + 1 to boot after the ok reply, else 0.
U32 library_boot(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 n = P::field_end(payload, length);
    const char* const sent = reinterpret_cast<const char*>(payload);
    char id[xyf::store::max_id + 1] = {};
    U32 code = P::s_ok, chosen = 0;
    if (n + 1 + 32 != length || n > xyf::store::max_id || !xyf::store::valid_id(sent)) code = P::s_bad_request;
    else if (!sha_is(payload, n, payload + n + 1)) code = P::s_sha;
    else if (!menu_link::usb_link_up()) code = P::s_link;
    if (code == P::s_ok) {
        frame_id(id, sent, n); // before the settle
        settle_writes(); // A's window closed, the catalog fetched again
        const xyf::catalog::Item* item = catalog_item(id);
        code = !menu_link::usb_link_up()                          ? P::s_link :
               !item                                              ? P::s_not_found :
               (item->flags & 1u)                                 ? P::s_ok :
               (item->flags & xyf::catalog::flag_content_missing) ? P::s_no_content :
                                                                    P::s_state;
        if (item) chosen = U32(item - xyf_boot::catalog()->items) + 1;
        if (code == P::s_ok) { // the saved pack changes first, as on every boot: menu.converge mode 2's sequence
            code = xy_forever::mods_io::converge_request(2, id, false); // its content is installed: no switch
            if (code == P::s_ok) key_ui::host_starts();
            chosen = 0; // the sequence boots it (key_ui), not home_pump
        }
        if (code == P::s_no_content) say("Its content is not installed:", "pick it as startup to install its content.");
    }
    result.last_status = code;
    status_only(P::t_library_boot, seq, code);
    return code == P::s_ok ? chosen : 0;
}
}
