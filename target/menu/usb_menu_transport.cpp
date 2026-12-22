// XY Forever USB service (usb_menu.hpp): Stock wrappers, the serial transport, PUT state, the install log, HELLO, STATUS; the build identity.
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_stage2.hpp"
namespace usb_service {
volatile U32 start_ms XYF_DATA = 0; // clock: wrap-safe
U32 now() { return xyf::clock::ms() - start_ms; }
// release + PHY down (stock boot path)
#if defined(XYF_MTP_USB)
// The serial service's transport is our composite's CDC while it is up (composite_on), else the stock
// CDC's four calls exactly as in the product. Writes on the composite go out as one urb of up to
// kSerialInMax bytes (write_chunk), not 512.
volatile U32 composite_on XYF_DATA = 0; // usb_begin sets it, menu_release clears it
U32 cdc_available() {
    if (composite_on) return xyf::mtp_usb::serial_available();
    const int n = stock<0x88a13328u, int>(0u);
    return n > 0 ? U32(n) : 0;
}
U32 cdc_read(uint8_t* out, U32 n) {
    if (composite_on) return xyf::mtp_usb::serial_read(out, n);
    const int got = stock<0x88a1334au, int>(0u, out, n);
    return got > 0 ? U32(got) : 0;
}
static int cdc_write(const uint8_t* data, U32 n) {
    if (composite_on) return xyf::mtp_usb::serial_write(data, n);
    return stock<0x88a132f6u, int>(0u, data, n);
}
static U32 write_chunk() { return composite_on ? U32(xyf::mtp_usb::kSerialInMax) : 512u; }
#else
U32 cdc_available() {
    const int n = stock<0x88a13328u, int>(0u);
    return n > 0 ? U32(n) : 0;
}
U32 cdc_read(uint8_t* out, U32 n) {
    const int got = stock<0x88a1334au, int>(0u, out, n);
    return got > 0 ? U32(got) : 0;
}
static int cdc_write(const uint8_t* data, U32 n) { return stock<0x88a132f6u, int>(0u, data, n); }
#endif
U32 stream_piece() { return pipe_depth() > 1 ? U32(P::max_data) : read_range_max; }
uint8_t* const tx = XYF_PTR(uint8_t*, tx_frame);
P::Parser parser XYF_DATA = {0, 0, 0, 0};
volatile U32 rx_quiet_from XYF_DATA = 0; // now() when input last ended

// PUT state.
volatile U32 put_expected XYF_DATA = 0;
volatile U32 put_ms XYF_DATA = 0;
uint8_t put_sha[32] XYF_DATA = {0};
// Raw storage: a global with a constructor would need dynamic init (none in
// the cold link). put_begin() calls reset() before any use.
U32 put_hash_storage[(sizeof(xyf_core::hash::Sha256) + 3) / 4] XYF_DATA = {0};
volatile U32 put_running_crc XYF_DATA = 0;
volatile uint32_t mounted XYF_DATA = 0;
volatile U32 read_enabled XYF_DATA = 0;
volatile U32 storage_used XYF_DATA = 0; // a wrote (set default)

volatile U32 held XYF_DATA = 0;
volatile U32 dry_run XYF_DATA = 0; // this boot ends in a dry-run reset
volatile U32 carried_flags XYF_DATA = 0;
// Before resetting B, close its pending link request (at most close_ms), then the master link;
// stop USB afterwards. A lone B restart hangs in its stock bootloader until A restarts too.
// False: the link could not be shown closed, so B does not reset or retry this boot.
static volatile U32 reset_refused XYF_DATA = 0;
bool b_link_closed(bool wait) {
    if (reset_refused || !xyf_boot::link_close(wait)) {
        reset_refused = 1;
        return false;
    }
    return true;
}
void marker_write(U32 reason, U32 crashes) {
    word(reboot_marker + 8) = reason;
    word(reboot_marker + 12) = crashes;
    word(reboot_marker) = reboot_magic;
    word(reboot_marker + 4) = ~reboot_magic;
    cache_lines(reboot_marker, 16, false); // to SDRAM before any reset
}
void marker_clear() {
    for (U32 i = 0; i != 4; ++i) word(reboot_marker + 4 * i) = 0;
    cache_lines(reboot_marker, 16, false);
}

// Install log (usb_menu.hpp). Runs inside the stock writer: no
// session step here (poll() requires muted sinks), bounded CDC waits only.
volatile U32 log_open XYF_DATA = 0; // INSTALL running and the host keeps up
static U32 saved_sinks[4] XYF_DATA = {0, 0, 0, 0};
// Core IPEND (BF70x 0x1fc02108, read by the stock dispatcher 11a007a8): any of
// IVG5..IVG14 pending means a log call from an interrupt handler.
static bool in_interrupt() { return (word(0x1fc02108u) & 0x7fe0u) != 0; }
static bool raw_send(const uint8_t* frame, U32 n) {
    for (U32 at = 0; at < n;) {
#if defined(XYF_MTP_USB)
        const U32 most = write_chunk();
#else
        const U32 most = 512u;
#endif
        const U32 chunk = n - at < most ? n - at : most;
        const key_ui::Where where(xyf::where::usb_log); // no wait(): inside the stock writer, 200 ms at most
        const U32 start = now();
        int wrote = -1;
        while ((wrote = cdc_write(frame + at, chunk)) < 0)
            if (now() - start > 200u) return false;
        at += U32(wrote) ? U32(wrote) : chunk;
    }
    return true;
}
// Install events (seq 0: log lines, 1.37 progress), built in log_frame: only while the install runs, the host keeps up,
// and never from an interrupt (it may be in the middle of sending one: the frame stays untouched).
static bool event_open() {
    ++result.log_lines;
    if (log_open && !in_interrupt()) return true;
    ++result.log_skipped;
    return false;
}
static void event_send(uint8_t type, U32 n) {
    uint8_t* const payload = XYF_PTR(uint8_t*, log_frame);
    uint8_t* const out = payload + 0x100;
    const U32 size = P::encode(uint8_t(type | P::t_reply), 0, payload, n, out, 0x100);
    if (size && raw_send(out, size)) ++result.log_sent;
    else {
        ++result.log_skipped;
        log_open = 0;
    } // host not reading: stop, never slow the writer
}
static void log_line(const char* text) {
    if (!event_open()) return;
    uint8_t* const payload = XYF_PTR(uint8_t*, log_frame);
    P::put32(payload, P::s_ok);
    P::put32(payload + 4, now());
    U32 n = 8;
    for (; text && *text && n != 8 + log_text_max; ++text) payload[n++] = uint8_t(*text);
    event_send(P::t_log, n);
}
// boot.install's progress (1.37): phase 1 written, 2 read back; done of total sectors. Phase 1's total is set
// before the writer runs: log_sink has no other way to know it.
volatile U32 progress_total XYF_DATA = 0;
// A host's INSTALL or UNINSTALL runs, and its progress so far: each report turns the USB mark (host_hollow).
volatile U32 host_installs XYF_DATA = 0;
volatile U32 install_moves XYF_DATA = 0;
void install_progress(U32 phase, U32 done, U32 total) {
    if (host_installs && !in_interrupt()) {
        install_moves = install_moves + 1;
        key_ui::host_view();
    }
    if (!event_open()) return;
    uint8_t* const payload = XYF_PTR(uint8_t*, log_frame);
    P::put32(payload, P::s_ok);
    P::put32(payload + 4, phase);
    P::put32(payload + 8, done);
    P::put32(payload + 12, total);
    event_send(P::t_progress, 16);
}
// Stock sink signature (11a01d96 calls each non-zero sink as sink(level, text)).
// text starts with 4 binary time bytes (88a34230), then "file[line]: message"
// (a zero time byte emptied the line). The writer's "write sectors: FIRST-LAST" is phase 1's progress.
static void log_sink(int, const char* text) {
    const char* const line = text ? text + log_time_bytes : text;
    log_line(line);
    if (const U32 last = writer_sectors(line)) install_progress(1, last, progress_total);
    if (writer_mismatch(line)) install_mismatch();
    if (writer_commits(line)) install_commit();
}
void hook_logs() {
    Result& r = result;
    r.log_level_before = word(log_level_address);
    U32 any = 0;
    for (U32 i = 0; i != 4; ++i) {
        saved_sinks[i] = word(log_sinks + 4 * i);
        any |= saved_sinks[i];
        word(log_sinks + 4 * i) = 0;
    }
    r.log_sink_before = any;
    word(log_sinks) = XYF_ADDR(U32, &log_sink);
    if (r.log_level_before < log_level) word(log_level_address) = log_level;
}
void unhook_logs() {
    word(log_level_address) = result.log_level_before;
    for (U32 i = 0; i != 4; ++i) word(log_sinks + 4 * i) = saved_sinks[i];
}
// "xyf install step N value 0xXXXXXXXX"
void beacon(U32 step, U32 value) {
    result.install_step = step;
    result.install_step_ms = now();
    char text[40];
    const char* head = "xyf install step ";
    U32 n = 0;
    for (; *head; ++head) text[n++] = *head;
    text[n++] = char('0' + step % 10);
    const char* mid = " value 0x";
    for (; *mid; ++mid) text[n++] = *mid;
    for (U32 k = 0; k != 8; ++k) text[n++] = "0123456789abcdef"[value >> (28 - 4 * k) & 0xfu];
    text[n] = 0;
    log_line(text);
}

// a reply that cannot be written within its bound starts an outage (Result reply_out_ms, the menu's activity
// line); the next reply that gets out ends it.
static void reply_outcome(bool out, U32 started) {
    Result& r = result;
    if (!out) {
        if (!r.reply_out_ms) {
            r.reply_out_ms = started | 1u;
            ++r.reply_outages;
        }
        return;
    }
    if (!r.reply_out_ms) return;
    const U32 lasted = now() - r.reply_out_ms;
    if (lasted > r.reply_outage_max_ms) r.reply_outage_max_ms = lasted;
    r.reply_out_ms = 0;
}
// One attempt to put the reply's next bytes out: the whole frame, built in the urb itself, on our composite (one IN urb
// a reply, so it is copied once), else what is left of tx in the stock serial's writes. The frame bytes that left
// (at: those already out, n: the frame's), -1: not now.
static int send_some(uint8_t type, uint8_t seq, const uint8_t* head, U32 first, const uint8_t* rest, U32 count, U32 at,
                     U32 n) {
#if defined(XYF_MTP_USB)
    if (composite_on && !at) {
        uint8_t* const to = xyf::mtp_usb::serial_claim(n);
        if (!to) return -1;
        P::encode_after(type, seq, head, first, rest, count, to, n);
        return xyf::mtp_usb::serial_submit(n);
    }
#endif
    if (!at) P::encode_after(type, seq, head, first, rest, count, tx, P::max_frame);
    return cdc_write(tx + at, n - at < 512u ? n - at : 512u);
}
// The reply whose payload is head's first bytes, then rest's (a file's piece where it was read).
bool send_after(uint8_t type, uint8_t seq, const uint8_t* head, U32 first, const uint8_t* rest, U32 count) {
    if (first + count > P::max_payload) return false;
    const U32 n = P::header_bytes + first + count + P::trailer_bytes;
    const U32 began = now();
    for (U32 at = 0; at < n;) {
        const key_ui::Where where(xyf::where::usb_reply);
        const U32 start = now();
        int wrote = -1;
        while ((wrote = send_some(uint8_t(type | P::t_reply), seq, head, first, rest, count, at, n)) < 0) {
            tick();
            where.wait();
            if (now() - start > 500u) {
                ++result.write_errors;
                reply_outcome(false, began);
                return false;
            }
        }
        at += U32(wrote) ? U32(wrote) : (n - at < 512u ? n - at : 512u);
    }
    ++result.replies;
    reply_outcome(true, began);
    return true;
}
bool send(uint8_t type, uint8_t seq, const uint8_t* payload, U32 length) {
    return send_after(type, seq, 0, 0, payload, length);
}
bool status_only(uint8_t type, uint8_t seq, U32 status) {
    uint8_t p[4];
    P::put32(p, status);
    result.last_status = status;
    return send(type, seq, p, 4);
}

// HELLO text (docs/PROTOCOL.md): generated from protocol/v1.json; the build defines
// XYF_VERSION and XYF_BUILD_MODE, the build switches set the cmds bitmap. hello_text writes the image
// (usb_menu_transport.cpp). It ends in ";stage2=0": stage2_hello sets the loaded stage 2's version
// and its cmds bit.
static_assert(sizeof(XYF_USBP_HELLO_TEXT) - 1 <= P::max_hello, "hello text above max_hello");
static constexpr bool ends_with(const char* text, U32 n, const char* end, U32 m) {
    return m <= n && (!m || (text[n - 1] == end[m - 1] && ends_with(text, n - 1, end, m - 1)));
}
static_assert(ends_with(XYF_USBP_HELLO_TEXT, sizeof(XYF_USBP_HELLO_TEXT) - 1, ";stage2=0", 9),
              "hello text must end in the stage2 key");

static U32 hello_text(uint8_t* p, U32 n, U32 room);
void hello(uint8_t seq) {
    uint8_t p[4 + P::max_hello];
    P::put32(p, P::s_ok);
#if defined(XYF_SIM) // the simulator may answer another device's text (a pre-v1 one: xyf_dev/sim.py)
    if (const char* other = getenv("XYF_SIM_HELLO")) {
        U32 size = 0;
        while (other[size] && size != P::max_hello) p[4 + size] = other[size], ++size;
        send(P::t_hello, seq, p, 4 + size);
        return;
    }
#endif
    U32 n = hello_text(p, 4, sizeof(p));
    n = stage2_hello(p, n, sizeof(p));
    send(P::t_hello, seq, p, n);
}

// STATUS: u32 status, then blocks {u32 magic, u32 bytes, bytes...}.
static U32 append_block(uint8_t* p, U32 n, const void* data, U32 bytes) {
    if (n + 8 + bytes > P::max_data) return n;
    const uint8_t* d = static_cast<const uint8_t*>(data);
    P::put32(p + n, P::get32(d));
    P::put32(p + n + 4, bytes);
    n += 8;
    for (U32 i = 0; i != bytes; ++i) p[n++] = d[i];
    return n;
}
// where key_ui painted B's stack (0: not painted, as in the simulator).
volatile U32 stack_paint_begin XYF_DATA = 0;
void status(uint8_t seq) {
    uint8_t* p = files;
    if (stack_paint_begin)
        result.stack_used = stack_mark::used(XYF_PTR(const volatile uint32_t*, stack_paint_begin),
                                             XYF_PTR(const volatile uint32_t*, XYF_STACK_END));
    P::put32(p, P::s_ok);
    U32 n = append_block(p, 4, &result, sizeof(Result));
    n = append_block(p, n, &menu_link::result, sizeof(menu_link::Result));
    n = append_block(p, n, &storage_server::result, sizeof(storage_server::Result));
    n = append_block(p, n, &knob_input::result, sizeof(knob_input::Result)); // the knob reader's counters
    n = append_block(p, n, &file_boot::result.timing, sizeof(xyf_boot::TimingInfo));
    n = append_block(p, n, &xyf_boot::storage_start, sizeof(xyf_boot::StorageStart));
    if (word(dry_run_area) == dry_run_magic && word(dry_run_area + 4) <= dry_run_max_bytes) // last dry-run boot
        n = append_block(p, n, XYF_PTR(const void*, dry_run_area + 8), word(dry_run_area + 4));
    // last: a block that does not fit is left out (append_block), never an earlier one
    n = append_block(p, n, &knob_input::input_log, sizeof(knob_input::InputLog)); // keys and knob records
    n = append_block(p, n, &key_ui::frames, sizeof(key_ui::Frames)); // the menu's frame times
    send(P::t_status, seq, p, n);
}

// Before each file command, is a still XY Forever, serving b's read entry (a's bootloader,
// after a lone restart, would serve the request with no path policy)? One bounded link round trip
// per command (file_client::serving).
bool a_serving() { return (read_enabled = file_client::serving() == P::s_ok) != 0; }
// ---- Build identity: hello version= and image=, the menu's corner and Info page ----------------
// version: the release version (XYF_VERSION; xyf_dev/build/release.py). image: the first 8 hex digits of
// the SHA-256 of the os.ldr this boot runs, which name its build (builds/<image>/). B hashes the
// image the stock bootloader read from the boot partition into the RAM-boot source 0x8a000000
// (plain there, also when the partition holds it encrypted), so a build installed through the dev
// menu is identified too, and no boot partition is selected or read again. Its length is the LDR
// stream's (the first record's argument + 16, native/ldr.cpp). It counts only while it is an XY
// Forever image (its cold descriptor): a library hand-off that failed may have left another image
// there. Read only. Never on the menu's path: image_step() hashes image_slice bytes per home_pump
// pass from the menu's start; image_finish() completes the rest at once (HELLO).
const U32 boot_source = 0x8a000000u, boot_source_max = 0x800000u, image_slice = 0x1000u;
static U32 image_hash_storage[(sizeof(xyf_core::hash::Sha256) + 3) / 4] XYF_DATA = {0};
static xyf_core::hash::Sha256& image_hash() { return *reinterpret_cast<xyf_core::hash::Sha256*>(image_hash_storage); }
static volatile U32 image_bytes XYF_DATA = 0;
static volatile U32 image_done XYF_DATA = 0;
char image_text[16] XYF_DATA = "image ..."; // the Info page's line, once settled

static void image_label_set(const char* tail) {
    for (U32 i = 0; i != sizeof(image_text) - 6; ++i) {
        image_text[6 + i] = *tail;
        if (*tail) ++tail;
    }
    image_text[sizeof(image_text) - 1] = 0;
}
static void image_begin() {
    Result& r = result;
    r.release = XYF_VERSION_CODE;
    r.image_state = image_unknown;
    r.image_ms = now(); // the start; the time it took once known
    const uint8_t* s = XYF_PTR(const uint8_t*, boot_source);
    uint8_t sum = 0;
    for (U32 i = 0; i != 16; ++i) sum ^= s[i];
    const U32 code = P::get32(s), bytes = P::get32(s + 12) + 16;
    if (sum || code >> 24 != 0xadu || (code & 0xffffu) != 0x5004u || bytes < 32 || bytes > boot_source_max ||
        !has_descriptor(s, bytes)) {
        image_label_set("unknown");
        r.image_ms = 0;
        return;
    }
    image_hash().reset();
    image_bytes = bytes;
    image_done = 0;
    r.image_state = image_hashing;
}
// Hashes up to limit bytes; at the end the result words and the label.
static void image_hash_some(U32 limit) {
    Result& r = result;
    if (r.image_state == image_none) image_begin();
    if (r.image_state != image_hashing) return;
    const U32 start = cycles_div1024();
    const U32 n = image_bytes - image_done < limit ? image_bytes - image_done : limit;
    image_hash().update(XYF_PTR(const uint8_t*, boot_source) + image_done, n);
    image_done = image_done + n;
    r.image_kcycles += cycles_div1024() - start;
    if (image_done != image_bytes) return;
    xyf_core::hash::Digest digest;
    if (!image_hash().finish(digest)) {
        r.image_state = image_unknown;
        r.image_ms = 0;
        image_label_set("unknown");
        return;
    }
    r.image = U32(digest.bytes[0]) << 24 | U32(digest.bytes[1]) << 16 | U32(digest.bytes[2]) << 8 | digest.bytes[3];
    char hex[9];
    for (U32 i = 0; i != 8; ++i) hex[i] = "0123456789abcdef"[r.image >> (28 - 4 * i) & 15u];
    hex[8] = 0;
    image_label_set(hex);
    r.image_state = image_known;
    r.image_ms = now() - r.image_ms;
}
void image_step() { image_hash_some(image_slice); }
static void image_finish() { image_hash_some(boot_source_max); }

// The hello text with this boot's image, Ask before USB control and its question's state, whether
// USB mode leaves serial on and (1.33) the requests in flight: the compiled text says image=unknown, confirm=1,
// trust=none, serial=on and pipe=4 (usb_proto_ids.hpp).
static constexpr bool starts(const char* t, const char* k) { return !*k || (*t == *k && starts(t + 1, k + 1)); }
static constexpr U32 key_value(const char* t, const char* key,
                               U32 i = 0) { // where key's value starts; ~0u: no such key
    return !t[i] ? ~0u : starts(t + i, key) ? i + length(key) : key_value(t, key, i + 1);
}
const U32 image_at = key_value(XYF_USBP_HELLO_TEXT, ";image="),
          confirm_at = key_value(XYF_USBP_HELLO_TEXT, ";confirm="),
          trust_at = key_value(XYF_USBP_HELLO_TEXT, ";trust="), serial_at = key_value(XYF_USBP_HELLO_TEXT, ";serial="),
          pipe_at = key_value(XYF_USBP_HELLO_TEXT, ";pipe="); // one digit (pipe_depth)
static_assert(P::max_pipe < 10, "pipe= is one digit");
static U32 hello_text(uint8_t* p, U32 n, U32 room) {
    image_finish();
    const char* text = XYF_USBP_HELLO_TEXT;
    const bool known = result.image_state == image_known;
    const char confirm = xy_forever::usb_menu::confirm_on() ? '1' : '0';
    const char* const trust = xy_forever::usb_menu::trust_word();
    const char* const serial = xy_forever::usb_menu::serial_off() ? "off" : "on";
    for (U32 i = 0; text[i] && n != room; ++i) {
        if (i == confirm_at) {
            p[n++] = uint8_t(confirm);
            continue;
        }
        if (i == pipe_at) {
            p[n++] = uint8_t('0' + pipe_depth());
            continue;
        }
        if (i == trust_at || i == serial_at) {
            for (const char* w = i == trust_at ? trust : serial; *w && n != room; ++w) p[n++] = uint8_t(*w);
            i += i == trust_at ? sizeof("none") - 2 : sizeof("on") - 2; // the loop's ++i passes the last letter
            continue;
        }
        if (known && i == image_at) {
            for (U32 k = 0; k != 8 && n != room; ++k) p[n++] = uint8_t(image_text[6 + k]);
            i += sizeof("unknown") - 2; // the loop's ++i passes the last letter
            continue;
        }
        p[n++] = uint8_t(text[i]);
    }
    return n;
}
}
