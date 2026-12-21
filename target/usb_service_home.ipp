// Part of usb_service.cpp, included there at this point: not compiled alone.
#if defined(XYF_MTP_USB)
// The MTP mark turns hollow and solid like the USB mark (xyf_usb_pulse.hpp, the same rule) while a transfer runs, by what
// the responder moved (bytes and steps); solid while the session only idles.
xyf::usb_pulse::Pulse mtp_pulse __attribute__((section(".data"))) = {};
bool mtp_hollow() {
    const ms::Session& m = mslot();
    return xyf::usb_pulse::step(mtp_pulse, mtp_busy() || mtp_traffic(), m.bytes_in + m.bytes_out + m.steps, now());
}
// The MTP mark: a transfer runs or a command came within mtp_seen_ms (an open session alone does not light it).
bool mtp_seen() { return composite_on && (mtp_busy() || (last_commands && now() - mtp_ms < mtp_seen_ms)); }
// #144: the menu loop around MTP traffic (mtp_traffic): its pause after a pass is mtp_pause_us, not 5 ms (a host's
// next command waited for it: about 4 ms of each small file's 15). loop_from: when home_pump's pass ended while
// MTP traffic was active (0: it was not); the time to the next pass and the redraws in it count in MTP's timing.
const U32 mtp_pause_us = 500;
uint64_t loop_from __attribute__((section(".data"))) = 0;
#endif
// Serial requests one after another (a transfer, a screenshot) were each answered one menu-loop pass later: the pass's
// 5 ms pause was the whole of a request's ~5.2 ms on the device (2026-11-24, N = 500: hello 5.16 ms, a 1 KiB file.read
// 5.75 ms). While transfer requests come (serial_traffic: a file transfer's or screen.read, one within
// serial_recent_ms) the pause is serial_pause_us, as mtp_pause_us around MTP traffic. Every pass still runs its turns.
const U32 serial_recent_ms = 300, serial_pause_us = 500;
bool transfer_type(U32 type) {
    return type == P::t_read_file || type == P::t_read_stream || type == P::t_hash_file || type == P::t_put_data ||
           type == P::t_write_begin || type == P::t_write_data || type == P::t_write_end;
}
bool serial_traffic() { return serial_ms && now() - (serial_ms & ~1u) <= serial_recent_ms; }
bool host_requested() { return host_framed && now() - host_frame_ms < host_activity_ms; }
#if defined(XYF_FRAME_LOG)
uint32_t clock_ms() { return now(); }
#endif
uint32_t menu_pause_us() {
#if defined(XYF_MTP_USB)
    if (loop_from) return mtp_pause_us;
#endif
    if (serial_traffic()) return serial_pause_us;
#if defined(XYF_USB_FILE_WRITE)
    // #416: while a job works (an import, a build, a content switch, a record, a plan's pack step), no pause: its slices
    // and the frames are the pass (the pause was a fifth of a 20 ms slice's time).
    if (job_running_not_gc()) return 0u;
    if (hash_active) return 0u; // #327: a file.hash's slices too
#if defined(XYF_TFW_CHECK)
    if (pack_job_running() || pack_import_active) return 0u; // (the Content page's peek too)
#endif
#endif
    return 5000u;
}
void drawn(uint64_t start) {
#if defined(XYF_MTP_USB)
    if (loop_from && mtp_live()) {
        ms::Timing& t = mslot().files.timing;
        ++t.draws;
        t.draw_units += units_since(start);
    }
#else
    (void)start;
#endif
}
bool host_seen() { return host_framed && now() - host_frame_ms < host_seen_ms; }
// A host's write: a package transaction (its listing, hashing and renames too), a streamed file with its read-back, a
// build being staged or installed.
xyf::usb_pulse::Pulse host_pulse __attribute__((section(".data"))) = {};
// The storage requests a host's own requests made (home_receive: all of a host's writes run there), never the
// device's own (the home page's content scan): those must not turn a stuck upload's mark.
volatile U32 host_answers __attribute__((section(".data"))) = 0;
volatile U32 answers_from __attribute__((section(".data"))) = 0;
volatile U32 host_serving __attribute__((section(".data"))) = 0;
U32 host_answered() {
    if (host_serving) {
        const U32 answers = file_client::answered();
        host_answers = host_answers + (answers - answers_from);
        answers_from = answers;
    }
    return host_answers;
}
bool host_hollow() {
#if defined(XYF_USB_FILE_WRITE)
    const bool work = package_active || stream_ending || uploading() || host_installs;
#else
    const bool work = host_installs || (put_expected && result.put_received != put_expected);
#endif
    return xyf::usb_pulse::step(host_pulse, work, host_answered() + result.put_received + install_moves, now());
}
volatile U32 boot_claimed __attribute__((section(".data"))) = 0;
void boot_claim(bool on) { boot_claimed = on ? 1u : 0u; }
bool boot_running() {
#if defined(XYF_MODS_PAGE)
    if (xy_forever::mods_io::booting()) return true;
#endif
    return boot_claimed != 0;
}
// #456 (usb_service.hpp boot_claim): a serial request refused while a boot runs (#470: answered booting).
bool boot_refuses(U32 type) {
    if (!boot_running()) return false;
#if defined(XYF_USB_FILE_WRITE) && defined(XYF_MTP_SESSION)
    if (type == t_mtp_tunnel) return false; // MTP, as on its own interface: the responder answers Device_Busy
#endif
#if defined(XYF_SETTINGS)
    trust_check();
    if (confirm_on() && trust_state != trust_allowed) return true; // no question over the progress screen
#endif
    return type != P::t_status && type != P::t_job_status && type != P::t_menu_converge && type != P::t_menu_log &&
           type != P::t_screen && type != P::t_key;
}
uint32_t host_marks() {
    uint32_t marks = host_seen() ? 1u : 0u;
#if defined(XYF_MTP_USB)
    if (mtp_seen()) marks |= mtp_hollow() ? 10u : 2u; // bit 3: the MTP mark hollow
#endif
    return host_hollow() ? marks | 4u : marks;
}
const char* host_activity() {
#if defined(XYF_CONTENT_SWITCH)
    if (const char* message = uninstall_message()) return message;
#endif
    if (result.reply_out_ms) return "USB: replies are not getting out: reconnect the cable."; // #314: never silent
    if (install_line && !host_seen()) install_line = 0; // for good: a later request does not bring it back
    if (install_line) return host_line(line_install);
#if defined(XYF_USB_FILE_WRITE)
    if (job_state == job_busy && job_usb)
        return host_line(job_kind == 0 ? line_build :
                         job_kind == 1 ? line_content :
                         job_kind == 2 ? line_save :
                         job_kind == 3 ? line_files :
                                         line_work);
#endif
    return host_change && now() - host_change_ms < host_activity_ms ? host_line(host_change) : nullptr;
}
const char* version_label() { return "v" XYF_VERSION; }
// A separate text until the hash settles: the pointer changes when it does, and the Info page redraws.
const char* image_label() {
    return result.image_state == image_known || result.image_state == image_unknown ? image_text : "image ...";
}

// #349: the flag the "OS started" marker names: only a known site's address is ever read (B's SDRAM, a plain load).
static U32 greet_state(U32 flag) {
    for (const GreetSite& site : greet_sites)
        if (site.flag == flag) return byte(flag) == 1u ? greet_set : greet_unset;
    return greet_refused;
}

// b, at the start of the file boot: a valid marker (our REBOOT, a dry-run return, or a reset
// while home) makes this boot go home; at most max_crash_restarts such resets in a row.
const char* home_why() {
    const Result& r = result;
    const U32 reason = r.boot_marker;
    if (!reason) return 0;
    if (reason == marker_os)
        return r.greet == greet_set   ? "the OS restarted after a host's greet (xyf menu)" :
               r.greet == greet_unset ? "no menu: the OS restarted without a host's greet (as a power-on)" :
                                        "no menu: the OS restarted; its greet flag unreadable (as a power-on)";
    if ((reason & 0xffu) == marker_active)
        return r.crash_restarts >= max_crash_restarts ? "no menu: the menu restarted too often in a row" :
                                                        "the menu restarted while it ran (reboot marker)";
    // "a restart into the menu (reboot marker 0x401)": the value as STATUS boot_marker shows it.
    static char text[48] __attribute__((section(".data")));
    U32 n = 0;
    for (const char* s = "a restart into the menu (reboot marker 0x"; *s; ++s) text[n++] = *s;
    bool digits = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const U32 d = (reason >> shift) & 0xfu;
        if (!d && !digits && shift) continue;
        digits = true;
        text[n++] = char(d < 10 ? '0' + d : 'a' + d - 10);
    }
    text[n++] = ')';
    text[n] = 0;
    return text;
}
const char* start_note() {
    static bool told __attribute__((section(".data"))) = false;
    if (told || !(result.boot_marker & marker_installed)) return nullptr;
    told = true;
    return "XY Forever installed.";
}
bool home_begin() {
    Result& r = result;
    r.version = 7;
    r.role = 1;
    r.start_cycles = cycles_div1024();
    start_ms = xyf::clock::ms();
    r.power_status = word(power_status_address);
    r.boot_reason = half(0x88a35938u);
    r.present = presence() == 3 ? 3u : 0u;
    if (!r.present) return false;
    const U32 reason = word(reboot_marker + 8);
    r.boot_marker = reason;
    r.crash_restarts = (reason & 0xffu) == marker_active ? word(reboot_marker + 12) + 1 : 0;
    if (reason == marker_os) r.greet = greet_state(word(reboot_marker + 12));
    marker_clear();
    // #349: the OS started and restarted; a host's greet before its reboot asks for the menu, anything else boots as
    // after a power-on.
    if (reason == marker_os && r.greet != greet_set) {
        r.present = 0;
        return false;
    }
    // No reset loop: at most max_crash_restarts in a row.
    if (r.crash_restarts >= max_crash_restarts) {
        r.present = 0;
        return false;
    }
    home = 1;
    held = 1;
    r.present |= 1u << 4;
    return true;
}

// b, right before the menu loop (home, PLAY or a failed default): USB on.
void home_start() {
    menu_start_usb();
    if (home) marker_write(marker_active | marker_menu | flags(), result.crash_restarts);
}

uint32_t greet_flag(const uint8_t* image, uint32_t bytes) {
    for (const GreetSite& site : greet_sites) {
        uint8_t code[sizeof site.bytes], flag = 0xff;
        if (xyf_core::peek(image, bytes, site.code, code, sizeof code) != xyf_core::Error::ok ||
            xyf_core::peek(image, bytes, site.flag, &flag, 1) != xyf_core::Error::ok || flag != 0)
            continue;
        U32 same = 0;
        while (same != sizeof code && code[same] == site.bytes[same]) ++same;
        if (same == sizeof code) return site.flag;
    }
    return 0;
}

void home_os_start(bool dev, const uint8_t* image, uint32_t bytes) {
    if (dev) marker_write(marker_reboot | marker_menu, 0);
    else if (const U32 flag = greet_flag(image, bytes)) marker_write(marker_os, flag);
    else marker_clear();
}

// REBOOT from home: a resets on the reboot item, b 100 ms later; target OS = no marker,
// anything else = home again (held carried).
void home_reboot(U32 target) {
    say("Restarting...");
    menu_link::usb_command(storage_server::reboot_item);
    const U32 t = now();
    while (now() - t < 100u) {}
    const U32 carry = flags() | (installed ? marker_installed : 0);
    if (!b_link_closed(true)) return; // refused: home stays, the link lost
    menu_release();
    if (target == reboot_os) marker_clear();
    else marker_write(marker_reboot | marker_menu | carry, 0);
    reset_self();
}

#if defined(XYF_MTP_USB)
// #144: one home_pump pass: the menu loop since the last one counted (MTP traffic active then), its end marked.
struct LoopMark {
    LoopMark() {
        if (loop_from && mtp_live()) {
            ms::Timing& t = mslot().files.timing;
            ++t.loops;
            t.loop_units += units_since(loop_from);
        }
        loop_from = 0;
    }
    ~LoopMark() { loop_from = mtp_traffic() ? xyf::clock::cycles() | 1u : 0u; }
};
#endif
// Every pass of the menu loop: 0 = stay home, 1 = leave home and boot the default, 2 + i = leave
// home and boot catalog entry i once (library.boot).
static U32 home_receive();
uint32_t home_pump() {
#if defined(XYF_MTP_USB)
    const LoopMark loop; // #144: the menu loop between passes
#endif
    XYF_LAP(lap_keys);
    image_step(); // the image's hash, a slice per pass
    XYF_LAP(lap_image);
    if (!menu_usb) return 0;
#if defined(XYF_MTP_USB)
#if defined(XYF_SETTINGS)
    // #21: the settings first (USB mode, #65's question: settings.json through A, which serves within a pass or two); a
    // slow storage start (a full scan) or no answer: the defaults after usb_settings_ms. USB starts the same either way.
    if (usb_deferred && !settings_load() && now() - usb_deferred_ms < usb_settings_ms) return 0;
#endif
    if (usb_deferred) {
        usb_deferred = 0;
        usb_begin();
        return 0;
    } // the flag, then the boot's only start
#endif
#if defined(XYF_TFW_CHECK) && defined(XYF_USB_FILE_WRITE)
    if (!pack_import_active && !uninstall_active())
#endif
        stage2_turn();
    XYF_LAP(lap_stage2);
#if defined(XYF_USB_FILE_WRITE)
    rehearsal_pump();
    XYF_LAP(lap_rehearsal);
    if (!boot_probe_active() && !rehearsal_active()) {
#if defined(XYF_TFW_CHECK)
        pack_import_pump();
        XYF_LAP(lap_pack_import);
        pack_job_pump(); // #290: a boot plan's pack step
        XYF_LAP(lap_pack_job);
#endif
        recovery_turn();
        report_turn();
        package_turn();
        XYF_LAP(lap_turns);
        job_pump(); // a slice of the mod job
        XYF_LAP(lap_job);
#if defined(XYF_CONTENT_SWITCH)
        if (uninstall_turn()) home_reboot(uninstall_restart);
        XYF_LAP(lap_uninstall);
#endif
        boot_sweep_turn(); // #3: leftover tmp/job-* folders, a step per pass
        XYF_LAP(lap_sweep);
        stream_turn(); // #4: a streamed write left without data
        read_stream_turn(); // a read stream left without requests
        hash_turn(); // #327: a file.hash's reads, a slice per pass
        list_turn(); // a listing left without its next page
        XYF_LAP(lap_streams);
        settle_turn(); // a window close still out
        XYF_LAP(lap_settle);
#if defined(XYF_MENU_LOG)
        menu_log_turn(); // #356: jobs' lines; the log's file read or written once quiet
        XYF_LAP(lap_menu_log);
#endif
        if (writes_due && !job_running() XYF_AND_NOT_MTP_BUSY && now() - writes_ms > storage_server::window_settle_ms)
            settle_writes();
        XYF_LAP(lap_close);
    }
#endif
#if defined(XYF_MTP_USB)
    composite_turn(); // the driver's pass, the HELLO bound (fallback restart)
#endif
#if defined(XYF_USB_FILE_WRITE) && defined(XYF_MTP_SESSION)
    mtp_pump(); // responder steps for a slice (one file request each)
#endif
#if defined(XYF_MTP_USB)
    mtp_burst(); // speed: more passes of both while MTP traffic is active
#endif
    XYF_LAP(lap_mtp);
#if defined(XYF_SETTINGS)
    trust_turn(); // #65: the question's answer (the keys came this pass)
#endif
    XYF_LAP(lap_trust);
    return home_receive();
}
// A pass takes up to rx_chunks_per_pass reads of what the receive ring already holds (it never waits for more): a 4 KiB
// request (pipe=) whole, and the requests a tool sent ahead of their replies, each answered in this pass.
const U32 rx_chunks_per_pass = 4;
// #327: a serial burst. While transfer requests come (serial_traffic) the pass goes on taking them past
// rx_chunks_per_pass, as mtp_burst around MTP traffic: on our composite the driver's pass between reads (timed_pump),
// since the serial OUT urbs held while the 8 KiB receive ring was full go back to the host only there, so a pass took
// at most two 4 KiB write pieces and four read requests, and waited a whole pass for the next. The burst ends after
// serial_quiet_ms without a byte, or after serial_burst_ms; the menu redraws and reads its keys between bursts. Not on
// the stock serial fallback (pipe=1: one request at a time).
const U32 serial_burst_ms = 40, serial_quiet_ms = 3;
bool serial_burst_on() { return pipe_depth() > 1 && serial_traffic(); } // the composite's (or the simulator's) serial
static U32 home_receive_chunk();
static U32 home_receive() {
    answers_from = file_client::answered();
    host_serving = 1;
    U32 leave = 0;
    for (U32 k = 0; k != rx_chunks_per_pass && !leave; ++k) {
        leave = home_receive_chunk();
        if (!cdc_available()) break;
    }
    for (U32 start = now(), moved = start; !leave && serial_burst_on() && now() - start < serial_burst_ms;) {
#if defined(XYF_MTP_USB)
        if (composite_on) timed_pump(); // held OUT urbs back to the host as the ring has room
#endif
        if (cdc_available()) {
            leave = home_receive_chunk();
            moved = now();
        } else if (now() - moved >= serial_quiet_ms) break;
    }
#if defined(XYF_USB_FILE_WRITE)
    stream_settle(); // never left out past the serial requests
#endif
    host_answered();
    host_serving = 0;
    return leave;
}
// INSTALL or UNINSTALL; a good INSTALL's line is held (host_activity).
void host_install(uint8_t seq, const uint8_t* payload, U32 length, bool uninstall) {
    install_line = !uninstall;
    install(seq, payload, length, uninstall);
    install_line = installed = !uninstall && result.install_status == P::s_ok;
    host_frame_ms = now(); // the host waited for the reply: its silence starts here
}
static U32 home_receive_chunk() {
    Result& r = result;
    const U32 avail = cdc_available();
    if (!avail) {
        // A partial frame followed by idle_reset_ms of silence (nothing left in the receive
        // ring) is dropped, so it cannot swallow the start of the next request.
        if (parser.have && now() - rx_quiet_from > P::idle_reset_ms) {
            parser.dropped += parser.have;
            parser.have = 0;
            r.dropped = parser.dropped;
        }
        return 0;
    }
    uint8_t* const chunk = reinterpret_cast<uint8_t*>(rx_chunk);
    const U32 got = cdc_read(chunk, avail < rx_chunk_bytes ? avail : rx_chunk_bytes);
    ++r.rx_events;
    r.rx_bytes += got;
    XYF_LAP(lap_receive);
#if defined(XYF_MTP_USB)
    if (got) composite_byte(); // mark 10 once
#endif
    for (U32 i = 0; i != got; ++i) {
        if (!P::feed(parser, chunk[i])) continue;
        const uint8_t type = P::frame_type(parser), seq = P::frame_seq(parser);
        const uint8_t* payload = P::frame_payload(parser);
        const U32 length = P::frame_length(parser);
        ++r.frames;
        r.last_type = type;
#if defined(XYF_USB_FILE_WRITE)
        if (type != P::t_write_data) stream_settle(); // a streamed write's piece left out on A, collected first
        if (type != P::t_read_stream) read_stream_forget(); // a read stream's file closed before anything else
        if (type != P::t_list_dir) list_end(); // a listing's folder too
#endif
        host_framed = 1;
        host_frame_ms = now(); // the USB mark
        if (transfer_type(type) || type == P::t_screen) serial_ms = host_frame_ms | 1u; // the short pause
        bool off = false; // #191: USB mode MTP refuses it
#if defined(XYF_SETTINGS)
        off = type != P::t_hello && serial_refuses(type);
#endif
        if (starts_change(type)) install_line = 0; // the host goes on to something else
        if (const U32 line = off ? 0u : change_line(type)) {
            host_change = line;
            host_change_ms = host_frame_ms;
#if defined(XYF_USB_FILE_WRITE) && defined(XYF_MTP_SESSION)
            if (mtp_on) mslot().responder.invalidate(); // speed: MTP's cached object facts (mtp_responder.hpp)
#endif
        }
#if defined(XYF_SERVICE_SCREEN)
        key_ui::host_view(); // drawn before a long request runs
#endif
        U32 leave = 0;
        if (type == P::t_hello) {
            if (!home_greeted) {
                home_greeted = 1;
                if (!r.hello_at_ms) r.hello_at_ms = now();
            }
#if defined(XYF_TFW_CHECK) && defined(XYF_USB_FILE_WRITE)
            if (!pack_import_active && !uninstall_active())
#endif
                if (!s2_tried) stage2_load(); // once per boot, before the reply
            hello(seq);
#if defined(XYF_MTP_USB)
            composite_hello(); // the composite stays this boot; mark 11, marks end
#endif
        } else if (!home_greeted) status_only(type, seq, P::s_state);
        else if (off) status_only(type, seq, P::s_serial_off); // #191: answered at once, nothing done
        else if (boot_refuses(type)) status_only(type, seq, P::s_booting); // #456, #470: a boot runs
#if defined(XYF_SETTINGS)
        else if (const U32 refused = trust_refuses(type)) status_only(type, seq, refused); // #65: asks, or not allowed
#endif
#if defined(XYF_MTP_USB)
        else if (type == t_mtp_usb) mtp_usb_command(seq, payload, length); // the probe (test build only)
#endif
#if defined(XYF_CRASH_TRIGGER) && defined(XYF_USB_FILE_WRITE)
        else if (type == t_crash) crash_command(seq, payload, length); // a fault on purpose (test build only)
#endif
#if defined(XYF_USB_FILE_WRITE)
        else if (hash_active && type != P::t_status && type != P::t_screen && type != P::t_key && type != P::t_peek &&
                 type != P::t_menu_log && type != P::t_job_status
#if defined(XYF_MTP_SESSION)
                 && type != t_mtp_tunnel // the MTP test transport goes on, as MTP over USB does
#endif
        )
            status_only(type, seq, P::s_busy); // #327: a file.hash runs (hash_turn); what reads RAM only answers
        else if (uninstall_active() && type != P::t_job_status && type != P::t_status && type != P::t_screen)
            status_only(type, seq, P::s_busy);
        else if (serial_change_blocked(type)) status_only(type, seq, P::s_busy);
        else if (type == P::t_uninstall_start) uninstall_command(seq, payload, length);
#if defined(XYF_TFW_CHECK)
        else if ((pack_import_active || pack_taking) && type != P::t_status && type != P::t_screen &&
                 type != P::t_key && // #291: STOP
                 type != P::t_menu_log && type != P::t_job_status) // #375: what reads RAM only answers too
            status_only(type, seq, P::s_busy);
        else if (type == P::t_a_rehearsal) rehearsal_command(seq, payload, length);
        else if (rehearsal_active() && type != P::t_status && type != P::t_screen && type != P::t_peek)
            status_only(type, seq, P::s_busy);
#endif
        else if (type == xy_forever::boot_partition_probe::command) boot_probe_command(seq, payload, length);
        else if (boot_probe_active() && type != P::t_status && type != P::t_screen && type != P::t_peek)
            status_only(type, seq, P::s_busy);
#if defined(XYF_MTP_SESSION)
        else if (type == t_mtp_tunnel) mtp_tunnel(seq, payload, length); // the test transport
#endif
        else if (type == P::t_package_session) package_session(seq, payload, length);
        else if (job_blocks(type)) status_only(type, seq, P::s_busy); // one request slot
        else if (type == P::t_package_list) package_list(seq, payload, length);
        else if (type == P::t_state_get) state_get(seq, payload, length);
        else if (type == P::t_storage_space) storage_space(seq, payload, length);
        else if (type == P::t_mods_apply) mods_apply(seq, payload, length);
        else if (type == P::t_job_status) job_status(seq, payload, length);
        else if (type == P::t_job_cancel) job_cancel(seq, payload, length);
        else if (type == P::t_config_get) config_get(seq, payload, length);
        else if (type == P::t_config_set) config_set(seq, payload, length);
        else if (type == P::t_boots_next) boots_next(seq, payload, length);
        else if (type == P::t_settings_get) settings_get(seq, payload, length);
        else if (type == P::t_settings_set) settings_put(seq, payload, length);
        else if (type == P::t_menu_converge) menu_converge(seq, payload, length);
#endif
        else if (type == P::t_status) status(seq);
        else if (type == P::t_read_file) read_file(seq, payload, length);
        else if (type == P::t_screen) screen(seq, payload, length);
        else if (type == P::t_peek) peek(seq, payload, length);
#if defined(XYF_MTP)
        else if (type == P::t_mtp_test) mtp_test(seq, payload, length);
#endif
        else if (type == P::t_put_begin) put_begin(seq, payload, length);
        else if (type == P::t_put_data) put_data(seq, payload, length);
        else if (type == P::t_put_end) put_end(seq);
        else if (type == P::t_install) host_install(seq, payload, length, false);
        else if (type == P::t_uninstall) host_install(seq, payload, length, true);
#if defined(XYF_USB_SET_DEFAULT)
        else if (type == P::t_set_default) set_default(seq, payload, length);
#endif
#if defined(XYF_USB_FILE_WRITE)
        else if (type == P::t_file_write) file_write(seq, payload, length);
        else if (type == P::t_list_dir) list_dir(seq, payload, length);
        else if (type == P::t_delete_file || type == P::t_remove_dir || type == P::t_make_dir)
            file_change(type, seq, payload, length);
        else if (type == P::t_rename_file) file_rename(seq, payload, length);
        else if (type == P::t_copy_file) file_copy(seq, payload, length);
        else if (type == P::t_write_begin) write_begin(seq, payload, length);
        else if (type == P::t_write_data) write_data(seq, payload, length);
        else if (type == P::t_write_end) write_end(seq);
        else if (type == P::t_hash_file) hash_file(seq, payload, length);
        else if (type == P::t_read_stream) read_stream(seq, payload, length);
#endif
#if defined(XYF_TFW_CHECK)
        else if (type == P::t_tfw_check) tfw_check(seq, payload, length);
        else if (type == P::t_tfw_check_role) tfw_check_role(seq, payload, length);
#endif
#if defined(XYF_USB_FILE_WRITE)
        else if (type == P::t_menu_log) menu_log_read(seq, payload, length); // #356
#endif
        else if (type == P::t_key) {
            const bool ok = length == 8 && P::get32(payload) < 64u && P::get32(payload + 4) <= 1u;
            if (ok) key_ui::inject_key(P::get32(payload), P::get32(payload + 4));
            status_only(type, seq, ok ? P::s_ok : P::s_bad_request);
        } else if (type == P::t_library_boot) { // boot a named entry once; the default stays
            const U32 chosen = library_boot(seq, payload, length);
            if (chosen) {
#if defined(XYF_MENU_LOG)
                menu_log_leave("leave: boot once (library.boot):", xyf_boot::catalog()->items[chosen - 1].id);
#endif
                dry_run = 0;
                carried_flags = flags();
                held = 0;
                leave = 1 + chosen;
            }
        } else if (type == P::t_continue) { // payload u32: 0 boot the default, 1 dry run
            const U32 mode = length == 4 ? P::get32(payload) : 0;
            bool ok = length == 0 || (length == 4 && mode <= 1);
            if (ok && !menu_link::usb_link_up()) ok = false; // no boot over a lost link (menu stays)
#if defined(XYF_MENU_LOG)
            if (ok && mode == 1) menu_log_restart("restart: dry run (menu.continue)");
            else if (ok) menu_log_leave("leave: boot the default (menu.continue)");
#endif
            if (ok) settle_writes(false); // A's window closed before the boot
            if (ok && mode == 1) ok = menu_link::usb_command(storage_server::dry_run_item);
            if (ok) {
                dry_run = mode;
                carried_flags = flags();
                held = 0;
                leave = 1;
            }
            status_only(type, seq, ok ? P::s_ok : P::s_link);
        } else if (type == P::t_hold) {
            const U32 on = length == 4 ? P::get32(payload) : 2;
            if (on <= 1) {
                held = on;
                home = on;
                if (home) marker_write(marker_active | marker_menu | flags(), r.crash_restarts);
            }
            status_only(type, seq, on <= 1 ? P::s_ok : P::s_bad_request);
        } else if (type == P::t_reboot) {
            const U32 target = length == 4 ? P::get32(payload) : reboot_menu;
            if (target > reboot_menu) status_only(type, seq, P::s_bad_request);
            else {
                status_only(type, seq, P::s_ok);
#if defined(XYF_MENU_LOG)
                if (target == reboot_os) menu_log_leave("restart: device.reboot", "to the default firmware");
                else menu_log_restart("restart: device.reboot", "to the menu");
#endif
                settle_writes(false);
                const U32 t = now();
                while (now() - t < 50u) {}
                home_reboot(target);
            }
        } else if (stage2_command(type, seq, payload, length)) {
        } // stage 2's types (stage2.info)
        else
            status_only(type, seq, P::s_unsupported);
#if defined(XYF_USB_FILE_WRITE)
        if (package_file) {
            package_ms = now();
            package_file = 0;
        }
#endif
        XYF_LAP_COMMAND(type);
        P::next(parser);
        if (leave) {
            r.exit = exit_continue;
            return leave;
        }
    }
    r.bad_crc = parser.bad_crc;
    r.dropped = parser.dropped;
    rx_quiet_from = now(); // after any command: its run time is not silence
    return 0;
}
void menu_release() {
    if (!menu_usb) return;
    menu_usb = 0;
#if defined(XYF_MTP_USB)
    if (usb_deferred) {
        usb_deferred = 0;
        return;
    } // USB never started this boot: nothing to stop
    if (composite_on) { // our driver leaves (stop(0), unregister, frees)
        composite_on = 0;
        mu::leave();
        mu::set_mark_hook(0);
    } // then stop(1) as every boot (teardown skipped: flag 0)
#endif
    usb_stop();
    set_cdc_callback(result.stock_callback);
}

void reset_self() {
    key_ui::crash_disarm(); // the stock exception vector, before the reset
    stock<0x11a03518u, void>(U32(*reinterpret_cast<volatile uint16_t*>(0x88a35938u)), 0u); // stock "6. reset"
    for (;;) {}
}

// USB snapshots (diag, Tests 031-033) were removed in Test 041 for module space:
// the CDC receive cause is known; diag_count stays 0 (layout unchanged).
