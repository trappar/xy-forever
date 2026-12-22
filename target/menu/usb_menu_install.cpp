// XY Forever USB service (usb_menu.hpp): TFW_CHECK, INSTALL; the RAM-only A admission rehearsal (lab build).
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_home.hpp"
#include "platform/otp_keys.hpp"
#include "../../native/aes.hpp"
namespace usb_service {
// The RAM-only A admission rehearsal (XYF_A_STAGE: the lab build, never the product): one request left out per menu pass. No
// writer or filesystem mutation.
#if defined(XYF_A_STAGE)
namespace ais = xy_forever::a_install_stage;
enum RehearsalStep { rs_enter, rs_preflight, rs_close, rs_begin, rs_chunk, rs_finalize, rs_digest, rs_abort };
Rehearsal rehearsal XYF_DATA = {};
static U32 rehearsal_counter XYF_DATA = 0;
static void rehearsal_end(U32 code) {
    rehearsal.code = code;
    rehearsal.active = rehearsal.pending = 0;
}
void rehearsal_pump() {
    Rehearsal& s = rehearsal;
    if (!s.active) return;
    if (now() - s.started >= s.deadline) {
        s.cancel = 1;
        s.code = P::s_cancelled;
    }
    if (s.pending) {
        const file_client::Reply r = file_client::left_poll(false);
        if (r.outcome == file_client::busy) return;
        s.pending = 0;
        if (r.outcome) {
            rehearsal_end(file_client::status(r.outcome));
            return;
        } // never send recovery after link
        if (s.step == rs_enter) {
            if (r.error || U32(r.value) != s.expected_ack) {
                rehearsal_end(P::s_link);
                return;
            }
            file_client::rpc_entered(); // claim asks A no more (it never waits here)
        } else if (s.step == rs_preflight) {
            if (r.value || r.error != ais::version) {
                rehearsal_end(r.value ? U32(r.value) : U32(P::s_unsupported));
                return;
            }
        } else if (s.step == rs_close) {
            if ((r.value != 1 && r.value != 3) || r.error) {
                rehearsal_end(P::s_storage);
                return;
            }
            mounted = 0;
        } else if (s.step == rs_digest) {
            P::put32(s.observed + 8 * s.word, U32(r.value));
            P::put32(s.observed + 8 * s.word + 4, r.error);
            if (++s.word != 4) return;
            if (!sha_equal(s.observed, s.sha)) {
                s.code = P::s_sha;
                s.cancel = 1;
            }
        } else {
            if (r.value) {
                rehearsal_end(U32(r.value));
                return;
            } // A clears its owner on every refusal
            if (s.step == rs_chunk) {
                const U32 n = s.size - s.done < ais::piece ? s.size - s.done : ais::piece;
                s.done += n;
                if (r.error != s.done) {
                    s.cancel = 1;
                    s.code = P::s_state;
                }
                if (s.done != s.size && !s.cancel) return;
            }
            if (s.step == rs_finalize && r.error != s.crc) {
                s.cancel = 1;
                s.code = P::s_crc;
            }
        }
        if (s.step == rs_abort) {
            rehearsal_end(s.code);
            return;
        } // success also ABORTs after collecting A's proof
        ++s.step;
    }
    // Admission required an idle, live session. Once that accepted job loses its
    // link between requests, idle cannot become true again in this boot.
    if (!menu_link::usb_link_up()) {
        rehearsal_end(P::s_link);
        return;
    }
    if (s.cancel && s.step <= rs_begin) {
        rehearsal_end(s.code);
        return;
    }
    if (s.cancel && s.step > rs_begin) s.step = rs_abort;
    // A keepalive can occupy the shared slot between passes. Never enter claim's
    // synchronous settle wait here: USB/status must keep pumping while A is delayed.
    if (!menu_link::usb_idle()) return;
    file_client::Reply r;
    if (s.step == rs_enter) r = file_client::serving_start(s.expected_ack);
    else if (s.step == rs_close) r = file_client::unmount_start();
    else {
        uint8_t body[4096];
        const U32 op = s.step == rs_preflight ? ais::preflight :
                       s.step == rs_begin     ? ais::begin :
                       s.step == rs_chunk     ? ais::chunk :
                       s.step == rs_finalize  ? ais::finalize :
                       s.step == rs_digest    ? ais::digest :
                                                ais::abort;
        const U32 n = op == ais::chunk ? (s.size - s.done < ais::piece ? s.size - s.done : ais::piece) : 0;
        const U32 fields[] = {ais::magic,
                              ais::version,
                              op,
                              s.token,
                              op == ais::chunk  ? s.done :
                              op == ais::digest ? s.word :
                                                  0,
                              op == ais::begin ? s.size : n,
                              op == ais::begin ? s.crc :
                              n                ? xyf::crc::update(0, staged + s.done, n) :
                                                 0,
                              op == ais::begin ? s.kind : 0};
        for (U32 i = 0; i != 8; ++i) P::put32(body + 4 * i, fields[i]);
        if (op == ais::begin)
            for (U32 i = 0; i != 32; ++i) body[32 + i] = s.sha[i];
        for (U32 i = 0; i != n; ++i) body[32 + i] = staged[s.done + i];
        r = file_client::write_start(int(ais::handle), body, op == ais::begin ? 64 : 32 + n);
    }
    if (r.outcome) rehearsal_end(file_client::status(r.outcome));
    else s.pending = 1;
}
// noinline: the verifier finds it in the lab build only (xyf_build.py A_STAGE_IN).
__attribute__((noinline)) void rehearsal_command(uint8_t seq, const uint8_t* p, U32 length) {
    U32 code = P::s_bad_request;
    const U32 op = length >= 8 ? P::get32(p + 4) : ~0u;
    Rehearsal& s = rehearsal;
    if (length >= 4 && P::get32(p) != ais::version) code = P::s_unsupported;
    else if (op == 0 && length == 48) {
        stop_idle_gc();
        if (s.active || recovery_pending || job_running() || closing || uploading() || boot_sweep < 2 XYF_OR_MTP_BUSY)
            code = P::s_busy;
        else if (writes_due || file_client::left_out() || !menu_link::usb_idle()) code = P::s_busy;
        else if (P::get32(p + 8) > 1 || !P::get32(p + 12) || P::get32(p + 12) > ais::max_ms) code = P::s_bad_request;
        else if (!result.put_ok || !put_expected) code = P::s_state;
        else if (!sha_equal(p + 16, put_sha)) code = P::s_sha;
        else if (rehearsal_counter == 0xffffffffu) code = P::s_state;
        else {
            s.active = 1;
            s.step = s.pending = s.cancel = s.code = s.done = s.word = 0;
            s.token = ++rehearsal_counter;
            s.size = put_expected;
            s.kind = P::get32(p + 8);
            s.crc = result.put_crc;
            s.started = now();
            s.deadline = P::get32(p + 12);
            for (U32 i = 0; i != 32; ++i) {
                s.sha[i] = put_sha[i];
                s.observed[i] = 0;
            }
            code = P::s_ok;
        }
    } else if (op == 1 && length == 8) code = P::s_ok;
    else if (op == 2 && length == 8 && s.active) {
        s.cancel = 1;
        s.code = P::s_cancelled;
        code = P::s_ok;
    }
    if (code) {
        status_only(P::t_a_rehearsal, seq, code);
        return;
    }
    uint8_t reply[60];
    const U32 fields[] = {code, ais::version, s.active ? s.step + 1 : 0, s.done, s.size, s.crc, s.code};
    for (U32 i = 0; i != 7; ++i) P::put32(reply + 4 * i, fields[i]);
    for (U32 i = 0; i != 32; ++i) reply[28 + i] = s.observed[i];
    send(P::t_a_rehearsal, seq, reply, sizeof(reply));
}
#else
void rehearsal_pump() {}
#endif
// TFW_CHECK: path NUL. Is the file an official package that this device's own keys
// open (native/tfw_check)? Reads the file through a's read-only server into a window of the file
// buffer, and the device's keys from b's OTP (otp_keys). Reply: u32 status, then (ok) u32 verdict
// (0 pass, 1 fail), u32 reason (tfw_check::Reason), the SHA-256 of the 56-byte public key read
// (zero when none was read); nothing derived from the AES key. Nothing is written or extracted.
struct CheckFile {
    const char* path;
    U32 base, bytes;
};
const U32 check_window = 0x4000u;
static int check_read(void* context, U32 offset, uint8_t* out, U32 count) {
    CheckFile& f = *static_cast<CheckFile*>(context);
    U32 done = 0;
    while (done != count) {
        const U32 at = offset + done;
        if (at < f.base || at - f.base >= f.bytes) {
            tick();
            uint32_t got = 0;
            f.base = at & ~0x1ffu;
            f.bytes = 0;
            if (file_client::read_file(f.path, f.base, true, files, check_window, got, mounted) != P::s_ok) return -1;
            f.bytes = got;
            if (at - f.base >= f.bytes) break;            // the end of the file
        }
        const U32 n = count - done < f.bytes - (at - f.base) ? count - done : f.bytes - (at - f.base);
        for (U32 i = 0; i != n; ++i) out[done + i] = files[at - f.base + i];
        done += n;
    }
    return int(done);
}
void tfw_check(uint8_t seq, const uint8_t* payload, U32 length) {
    uint8_t p[4 + 8 + 32];
    for (U32 i = 0; i != sizeof(p); ++i) p[i] = 0;
    U32 path_bytes = 0;
    while (path_bytes != length && payload[path_bytes]) ++path_bytes;
    U32 code = P::s_ok;
    if (length < 10 || path_bytes + 1 != length || length > storage_server::max_path) code = P::s_bad_request;
    else if (!a_serving()) code = P::s_link;
    else {
        CheckFile f = {reinterpret_cast<const char*>(payload), 0, 0};
        uint32_t got = 0;
        code = file_client::read_file(f.path, 0, true, files, check_window, got, mounted);
        f.bytes = got;
        const xyf_core::tfw_check::File file = {&f, check_read};
        if (!code) code = tfw_device_check::run(f.path, p + 4, file);
    }
    P::put32(p, code);
    result.last_status = code;
    send(P::t_tfw_check, seq, p, code == P::s_ok ? sizeof(p) : 4);
}

// ---- The encrypted image, before it counts ------------------------------------------------------------------------
// The stock writer encrypts the staging in place, then compares the flash with that, as verify() does: neither notices
// a wrong key, the writer's own comparison counts only its last sector, and its last steps retire the version that ran
// before (docs/hardware/boot-partition.md). So when it logs that sector 0 comes next, the new partition is read back and decrypted
// here, in code, and its CRC-32 compared with the sent image's.
static U32 install_reply XYF_DATA = 0;   // the request a refusal answers: type << 8 | seq (0: a job's install)
// The new image before its sector 0: 0 not looked at (the writer's line never came), 1 wrong, 2 it opens.
static U32 install_checked XYF_DATA = 0;
U32 boot_whole XYF_DATA = 1;
bool uninstall_last XYF_DATA = false;
// The even words are one AES-256-CBC stream over the whole image, the odd ones plain (11a02170 with a stride of 2).
// chain: the cipher block before these words, then their last one.
void open_words(const xyf_core::crypto::Aes256& aes, uint32_t* chain, uint32_t* words, U32 count) {
    for (U32 at = 0; at != count; at += 8) {
        uint32_t cipher[4], plain[4];
        for (U32 i = 0; i != 4; ++i) cipher[i] = words[at + 2 * i];
        aes.decrypt(reinterpret_cast<const uint8_t*>(cipher), reinterpret_cast<uint8_t*>(plain));
        for (U32 i = 0; i != 4; ++i) {
            words[at + 2 * i] = plain[i] ^ chain[i];
            chain[i] = cipher[i];
        }
    }
}
// key: 32 bytes for the time of the call, zero afterwards. aes erases its schedule itself.
__attribute__((noinline, noclone)) bool install_key(xyf_core::crypto::Aes256& aes, uint8_t* key) {
    const bool read = otp_keys::aes_key(0, 0, key) && aes.initialize(key);
    for (U32 i = 0; i != otp_keys::aes_key_bytes; ++i) static_cast<volatile uint8_t*>(key)[i] = 0;
    return read;
}
// written: from the partition the writer has selected; else from the staging, which verify() has compared with it.
bool image_opens(U32 size, U32 crc, bool written) {
    const uint8_t* const header = XYF_PTR(const uint8_t*, writer_header);
    if (!header_matches(header, size, crc) || P::get32(header) != 3) return false; // the reader opens a 2 differently
    uint8_t* const plain = XYF_PTR(uint8_t*, readback_buffer);
    xyf_core::crypto::Aes256 aes;
    uint8_t key[otp_keys::aes_key_bytes];
    if (header[13] && !install_key(aes, key)) return false;
    uint32_t chain[4];
    for (U32 i = 0; i != 4; ++i) chain[i] = XYF_PTR(const uint32_t*, writer_iv)[i];
    const U32 sectors = (size >> 9) + 1; // as the stock reader 88a07240
    U32 running = 0;
    for (U32 s = 0; s < sectors; s += readback_sectors) {
        const U32 count = sectors - s < readback_sectors ? sectors - s : readback_sectors, base = s * 512;
        if (written) {
            if (!read_boot(1 + s, count)) return false;
        } else
            for (U32 i = 0; i != count * 512; ++i) plain[i] = staged[base + i];
        if (header[13]) open_words(aes, chain, XYF_PTR(uint32_t*, readback_buffer), count * 128);
        running = xyf::crc::update(running, plain, size - base < count * 512 ? size - base : count * 512);
    }
    return running == crc;
}
static U32 before XYF_DATA = 0,
                  before_crc XYF_DATA = 0; // what the next start opened when this install began: its sector 0
static U32 sector0_crc() { return xyf::crc::update(0, XYF_PTR(const uint8_t*, readback_buffer), 512); }
// Whether the next start still opens that one. unread: nobody knows (boot_unread). Leaves a partition selected.
enum class Before { gone, stays, unread };
static Before before_now() {
    if (before == boot_none) return Before::gone;
    const U32 next = boot_partition();
    if (next == boot_unread) return Before::unread;
    return next == before && sector0_crc() == before_crc ? Before::stays : Before::gone;
}
// From the writer's log hook. Returning would let it write sector 0 or, after a mismatch of its own, erase the other
// partition all the same: a refusal restarts instead, with the version that ran before whole and active. Without such a
// version (boot_whole), or once it is gone, the writer goes on and write_staged says that it failed.
// untouched: the writer has not reached what the next start opens, so the version before is there even if its sector 0
// can't be read now.
static void install_refuse(bool untouched) {
    if (!boot_whole) return;
    const Before state = before_now();
    if (state == Before::gone ||
        (state == Before::unread && !untouched)) { // its new partition selected again, as it was
        while (select_partition(3 - before) != 0) {}
        return;
    }
    unhook_logs();
    for (U32 tries = 0; tries != 8 && select_partition(0) != 0; ++tries) {}
    result.install_status = P::s_install;
    say(uninstall_last ? "Uninstall FAILED." : "Install FAILED.", "The version installed before stays.");
    if (install_reply) {
        uint8_t p[16] = {};
        P::put32(p, P::s_install);
        send(uint8_t(install_reply >> 8), uint8_t(install_reply), p, sizeof(p));
    }
    menu_log_restart("restart: install refused, the image on the flash is wrong", "the version installed before stays");
    home_reboot(reboot_menu);
    say("Internal link lost.", "Turn the OP-XY off and on."); // home_reboot came back
    for (;;) {}
}

void install_commit() {
    install_checked = image_opens(put_expected, result.put_crc, true) ? 2 : 1;
    if (install_checked == 1) install_refuse(true); // no sector 0 is written yet
}
// Sector 0's own mismatch comes after it was written: too late for the version before, write_staged looks again.
void install_mismatch() {
    if (!install_checked) install_refuse(before == 1); // the new one is in 2, which counts only without an active 1
}

// INSTALL / UNINSTALL: payload = 32-byte confirm token = SHA-256 of the
// staged image. UNINSTALL differs only in the image acceptance (the exact
// stock 1.2.1 os.ldr instead of an XY Forever build) and the reply type.
// previous: validate_image's, from the uninstall job when it restores the library's previous entry.
U32 write_staged(const uint8_t* payload, U32 length, bool uninstall, const uint8_t* previous) {
    U32 code = P::s_ok;
    result.install_written = result.install_ms = 0;
    result.verify_partition = result.verify_sectors = result.verify_mismatch = 0;
    log_open = 1;                                   // step lines and the writer's log go to the host
    if (length != 32 || !result.put_ok) code = P::s_state;
    else if (!sha_equal(payload, put_sha)) code = P::s_sha;
    else code = validate_image(put_expected, uninstall, previous);
    if (code == P::s_ok) beacon(step_checked, put_expected);
    if (code == P::s_ok) settle_writes();                 // A's window closed before install mode
    if (code == P::s_ok && !menu_link::usb_command(storage_server::install_item)) code = P::s_link;
    const bool a_install = code == P::s_ok;         // a answered install_item: its exemption is on
    if (code == P::s_ok) {
        beacon(step_a_install, menu_link::result.answers);
        read_enabled = 1;                           // install mode also serves reads
        result.capacity = boot_capacity();
        beacon(step_capacity, result.capacity);
        if (put_expected + 512 > result.capacity) code = P::s_too_large;
    }
    if (code == P::s_ok) {
        const U32 start = now();
        cache_lines(image, put_expected, false);    // the stock writer moves data by SPI DMA
        say(previous  ? "Restoring your previous OS..." :
            uninstall ? "Restoring OP-XY 1.2.1..." :
                        "Installing XY Forever...",
            "Do not unplug or power off.");
        beacon(step_writer, put_expected);
        progress_total = (put_expected >> 9) + 1;   // the sectors the writer writes and verify reads (88a07240)
        install_progress(1, 0, progress_total);
        install_checked = 0;
        uninstall_last = uninstall;
        before = boot_partition();
        before_crc = sector0_crc();
        if (before == boot_none) boot_whole = 0;
        // Unread: the writer isn't started, as nothing could tell afterwards if the version before is still there.
        const bool write = before != boot_unread;
        if (write) {
            xyf::packet_engine::stop();             // the stock writer's from here to the restart
            hook_logs();
            result.install_written = write_boot(staged, put_expected);
            unhook_logs();                          // before any session step (verify ticks)
        }
        result.install_ms = now() - start;
        // The writer may have encrypted the staging in place: never write it again.
        result.put_ok = 0;
        beacon(step_writer_done, result.install_written);
        // Its result doesn't tell what is left: a failed first select returns the raw error with nothing written, and
        // after a mismatch it returns 0 with the version before gone. The flash does.
        code = P::s_install;
        if (write && before_now() != Before::stays) {
            code = verify(put_expected, result.put_crc);
            if (code == P::s_ok && install_checked != 2 && !image_opens(put_expected, result.put_crc, false))
                code = P::s_install;
            boot_whole = code == P::s_ok;
        }
        // Written, with an error: no whole version is left, and the host says so.
        result.install_written = code == P::s_ok || !boot_whole ? put_expected : 0;
        // Back to the user partition, or a's engine refuses all storage until a restarts.
        for (U32 tries = 0; tries != 8 && select_partition(0) != 0; ++tries) {}
        if (code == P::s_ok) say("Install finished and verified.", "Restart to use it.");
        else
            say(uninstall ? "Uninstall FAILED." : "Install FAILED.",
                boot_whole ? "The version installed before stays." : again_text());
        put_expected = 0;
        beacon(step_verify_done, code | result.verify_partition << 8 | result.verify_mismatch << 16);
    }
    log_open = 0;
    // The writer's turn is over: one more command ends a's install exemption (F1 again; a boot
    // partition still selected keeps it). A lost link here is found by the next command anyway.
    if (a_install) menu_link::usb_command(storage_server::command_item);
    result.install_status = code;
    return code;
}
void install(uint8_t seq, const uint8_t* payload, U32 length, bool uninstall) {
    host_installs = 1;
    install_reply = U32(uninstall ? P::t_uninstall : P::t_install) << 8 | seq;
    const U32 code = write_staged(payload, length, uninstall);
    install_reply = host_installs = 0;
    uint8_t p[16];
    P::put32(p, code);
    P::put32(p + 4, result.install_written);
    P::put32(p + 8, result.verify_partition);
    P::put32(p + 12, result.verify_sectors);
    result.last_status = code;
    send(uninstall ? P::t_uninstall : P::t_install, seq, p, 16);
}
}
