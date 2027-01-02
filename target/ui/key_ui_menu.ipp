// Part of key_ui.cpp and of the simulator's B menu (host/sim/key_ui.cpp): B's menu loop (run_menu), its pass in steps,
// included in place (in the anonymous namespace), after key_ui_keys.ipp (the keys and what the includer provides).
// The menu loop's own state: the status line (home's line), whether it is a running job's (a key leaves it),
// and whether it already shows the lost link.
struct Menu {
    const char* status;
    bool status_runs;
    bool shown_lost;
};
// What a step of the pass leaves: the rest of the pass, the next pass (the loop's `continue`), or the menu's end
// (r.exit_reason set).
enum Pass { pass_on = 0, pass_next, pass_leave };

// The first picture, before the key link opens: Home as it is while storage answers, and why the menu opened, if there is
// something to say. None when a plan runs first (screen_facts): the start's picture stays. The simulator's too.
void first_picture() {
    static uint32_t first XYF_DATA = 1; // (a choice that could not boot comes here again)
    home_kept = first && xy_forever::hand_over::arrived() ? 1u : 0u;
    first = 0;
    app.storage = xy_forever::xyf_boot::storage_view();
    show(0, " ");
}

// The menu's first frame: its pages from the catalog, the first start's note, the progress screen at once when A
// doubted the saved inputs; then the knobs and the saver start.
void menu_begin(Result& r, Menu& m) {
    last_key_ms = r.link_ms;
    set_leaving(false); // (a choice that could not boot comes back here)
    boot_entry = ~0u;
    boot_waits = 0;
    if (lesson_shown()) { // a computer asked for that boot: Home says why it failed
        xyf::tutorial::leave(lesson, xyf::tutorial::over);
        lesson_changed();
    }
    xyf::menu::start(app, xy_forever::xyf_boot::catalog());
    app.storage = xy_forever::xyf_boot::storage_view(); // the first row waits for the library
    bool passes = false;
    if (const char* note = xy_forever::usb_menu::start_note(passes)) { // the first start after an install
        m.status = note;
        if (passes) xyf::menu::pass_line(app, note);
    }
    // A doubted the saved inputs at a plain power-on: the progress screen from the first frame, then the boot
    if (const uint32_t doubt = xy_forever::xyf_boot::take_converge()) {
        XYF_SIM_LOG("menu: power-on converge: doubt %u%s", doubt, // the reason a test cannot guess
                    doubt & xyf::converge::doubt_catalog ? " (op1_factory.json changed)" : "");
        xy_forever::mods_io::converge_begin(xy_forever::mods_io::why_power_on, doubt);
    }
    show(0, m.status);
    xy_forever::knob_input::start(!r.identity_mismatch && (r.stages & stage_identity));
    XYF_SIM_LOG("knob: reader state %u", xy_forever::knob_input::result.state);
    xyf::battery::start(!r.identity_mismatch && (r.stages & stage_identity));
    xyf::saver::start(saver, xyf::clock::ms());
    menu_screen = 1; // key_ui::host_view may redraw from here
}

// Once A serves: the rows, marks, the save on leaving; a settings line becomes the status.
void settings_step(Menu& m) {
    const char* line = 0;
    const bool saving = app.pack_op != 0, edits = saving || app.mods_edited;
    if (xy_forever::usb_menu::settings_view(app, line)) dirty = 1;
    if (edits) app.pending = app.unlisted = true; // taken: it waits from here on, for a key before jobs_step looks
    if (saving && !app.pack_op && app.pack_result) { // a pack change not saved: said on the page shown, and no boot
        XYF_SIM_LOG("menu: pack change not saved: %s", app.pack_result);
        if (xyf::menu::boots(xyf::menu::Action(app_action))) app_action = 0;
        boot_waits = 0;
        if (app.screen != xyf::menu::Screen::content) {
            app.note = app.pack_result;
            app.pack_result = 0;
        }
        dirty = 1;
    }
    if (line) {
        m.status = line;
        m.status_runs = false;
        dirty = 1;
    }
}

// Held keys: a held - / + repeats; m2 held on Uninstall: its bar, then the uninstall (as a key's).
// the OS the Uninstall page names, checked as the uninstall checks it.
void held_step(Result& r) {
    if (xyf::key_repeat::due(held, ms_since(r.start_cycles)) && !lesson_shown())
        dispatch(held.key, 1); // a held - / + repeats
    // A hold ends when its page is obscured or its operation is no longer available.
    if (app.hold &&
        (xy_forever::usb_menu::trust_prompt() || xy_forever::mods_io::converging() ||
         xy_forever::mods_io::page_waits() || uninstall_runs() || saver.on ||
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
         (app.screen == xyf::menu::Screen::bluetooth ?
              app.bluetooth.phase != xyf::menu::Bluetooth::ready || !app.bluetooth.powered || app.shift_held :
              app.screen != xyf::menu::Screen::uninstall || !app.can_uninstall())))
#else
         app.screen != xyf::menu::Screen::uninstall || !app.can_uninstall()))
#endif
        end_hold();
    {
        const bool begins = app.hold && !app.hold_timed;
        const xyf::menu::Action held = xyf::menu::hold_step(app, ms_since(r.start_cycles));
        if (begins || held != xyf::menu::Action::none)
            XYF_SIM_LOG("menu: hold %s at %u ms", begins ? "begins" : "done", ms_since(r.start_cycles));
        if (held == xyf::menu::Action::uninstall
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
            || held == xyf::menu::Action::bluetooth_confirm
#endif
        )
            app_action = uint32_t(held);
        else if (held != xyf::menu::Action::none) dirty = 1;
    }
    {
        bool shown = app.screen == xyf::menu::Screen::uninstall, asks = false, silent = false;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
        // The chip's version first: with another than the stock OP-XY's there is nothing to check yet.
        asks = shown && app.bluetooth.asks;
        shown = shown && !asks && xyf::menu::bluetooth_first(app) == xyf::menu::Bluetooth::App::none;
        // (bluetooth_uninstall's rule: no answer, and the saved one says that an install was open)
        silent = shown && !xyf::ble_sender::chip().answered && xyf::ble_sender::chip().saved;
        shown = shown && !silent;
#endif
        const uint32_t checked = xy_forever::usb_menu::uninstall_check(shown), os = asks ? 1u : silent ? 7u : checked;
        if (os != app.uninstall_os) {
            XYF_SIM_LOG("menu: uninstall restores: %u", os);
            app.uninstall_next = 0;
            app.uninstall_why = xy_forever::usb_menu::uninstall_check_end(app.uninstall_next);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
            if (silent) {
                app.uninstall_why = "Bluetooth does not answer.";
                app.uninstall_next = xyf::ble_sender::power_cycle;
            }
#endif
            if (app.uninstall_why)
                XYF_SIM_LOG("menu: uninstall check: %s | %s", app.uninstall_why,
                            app.uninstall_next ? app.uninstall_next : "");
            if (const char* const note = xy_forever::usb_menu::uninstall_check_note()) {
                app.settings_note = note;
                XYF_SIM_LOG("menu: uninstall check: %s", note);
            }
            dirty = 1;
        }
        app.uninstall_os = os;
    }
}

// The tutorial's own pass. It ends for what Home has to say: storage that is gone, a change a computer has to repeat.
void lesson_step(bool lost) {
    if (!lesson_shown() && !lesson.linked) return; // (no look at the clock in every pass of the menu)
    if (lesson_shown() &&
        (lost || app.storage == xyf::menu::storage_unavailable || xy_forever::usb_menu::must_repeat())) {
        xyf::tutorial::leave(lesson, xyf::tutorial::over);
        return lesson_changed();
    }
    if (xyf::tutorial::pass(lesson, ms_since(result.start_cycles))) lesson_changed(); // no page any more
}

// home answers every USB command; CONTINUE leaves home to boot the default. True: it left.
bool home_step(Result& r) {
    if (const uint32_t leave = xy_forever::usb_menu::home_pump()) {
        // 1: CONTINUE (the startup firmware); 2 + i: library.boot of catalog entry i.
        set_leaving(true); // nothing drawn but the starting screen
        if (leave == xy_forever::usb_menu::leave_hand_over) { // not even that: this picture, until the new version's
            xy_forever::xyf_boot::choose_hand_over();
            r.exit_reason = exit_hand_over;
            return true;
        }
        if (leave == 1) xy_forever::xyf_boot::choose_default();
        else {
            XYF_SIM_LOG("menu: library.boot: catalog entry %u once", leave - 2);
            xy_forever::xyf_boot::choose_dev(boot_entry = leave - 2);
        }
        r.exit_reason = exit_play;
        return true;
    }
    return false;
}

// Storage serves and home does not know the packs yet: its wait goes on, at once after one that showed (was: the
// view before), else once it lasts as long as a mount has to. Only the message: the firmware can be started meanwhile.
void packs_wait_step(uint32_t was) {
    using namespace xyf::menu;
    const uint32_t t = xyf::clock::ms();
    if (app.screen != Screen::main || app.storage != storage_ready || !xy_forever::usb_menu::content_reading() ||
        xy_forever::mods_io::converging())
        packs_from = 0;
    else if (!packs_from) packs_from = (storage_waits(was) ? t - storage_long_ms - 1u : t) | 1u;
    const bool wait = packs_from && int32_t(t - packs_from) >= int32_t(storage_long_ms);
    if (wait == app.packs_wait) return;
    app.packs_wait = wait;
    XYF_SIM_LOG("menu: packs wait %u", wait ? 1u : 0u);
    dirty = 1;
}

// the library's state: home's rows and the status box.
void storage_step() {
    const uint32_t was = app.storage;
    if (const uint32_t view = xy_forever::xyf_boot::storage_view()) {
        if (view != app.storage) {
            app.storage = view;
            XYF_SIM_LOG("menu: storage view %u: row: %s; line: %s", view, xyf::menu::boot_label(app),
                        xy_forever::xyf_boot::status());
            dirty = 1;
        }
    }
    packs_wait_step(was);
}

// Home as the version before left it (home_kept) goes once the values are known or there is something to say, and after
// kept_ms at the latest: it does not say what storage does. Any other screen's picture ends it too (draw_screen).
const uint32_t kept_ms = 1500;
void kept_step(const Menu& m) {
    if (!home_kept) return;
    const bool known = app.catalog && app.mods && !xy_forever::usb_menu::content_reading(),
               said = app.storage > xyf::menu::storage_waiting || (app.passing != m.status && *m.status != ' ') ||
                      *xy_forever::xyf_boot::status();
    if (known || said || ms_since(result.start_cycles) >= kept_ms) show_home();
}

// The boot plan's and the content switch's work: the progress screen, pending, the first row, the status line.
void jobs_step(Menu& m) {
    const bool waiting = xy_forever::mods_io::page_waits();
    if (const uint32_t redraw = xy_forever::mods_io::pump()) // the progress screen
        if (plan_covers() && !waiting) { // no full redraw for progress hidden by "almost there"
            XYF_SIM_ONLY(redraw == 1 ? log_progress() : void());
            dirty = 1;
        }
    if (xy_forever::mods_io::menu_state(app)) dirty = 1; // pending, the first row
    if (app_action != uint32_t(xyf::menu::Action::mark_base)) app.unlisted = false; // (a mark not made yet: next pass)
    XYF_LAP(lap_mods_pump);
    uint32_t kind = 0;
    if (const char* line = xy_forever::usb_menu::content_line(kind)) {
        m.status = line;
        m.status_runs = kind == xy_forever::usb_menu::line_progress;
        dirty = 1;
    }
    if (const char* line = xy_forever::usb_menu::install_note()) {
        app.screen = xyf::menu::Screen::main; // show the result line
        m.status = line;
        m.status_runs = false;
        dirty = 1;
    }
    app.undo_offer = xy_forever::usb_menu::content_offer(); // m2 on Home undoes
    if (xy_forever::mods_io::workspace_view(app)) dirty = 1; // SHIFT's label
}

#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// Once Device or Uninstall is on screen: the files and the chip are asked, once in a start, if there is something to
// install (1). The versions ask it in any case (2).
uint8_t bluetooth_asked XYF_DATA = 0;
#endif
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
// ---- the question after a firmware with a newer Bluetooth version was added (docs/architecture/bluetooth-sender-page.md) --
// Only in memory (menu.hpp Bluetooth: brought, by). offer_from: since when the menu could have asked; offer_start: since when a
// start has waited for the chip's answer (0: none does).
uint32_t offer_from XYF_DATA = 0, offer_start XYF_DATA = 0;
const uint32_t offer_quiet_ms = 1200, offer_start_ms = 3000;
// The chip's version decides, asked at most once in a start: the question opens if the version is newer and its file is
// there. False: again at the next pass. Something else works, or the chip was asked just now over a page: a key pressed
// meanwhile (job_frame) goes first. If the serial port can't be closed after it, the page opens with that text.
bool offer_decided(xyf::menu::Bluetooth::Start starts) {
    using App = xyf_core::ble::App;
    const xyf::ble_sender::Chip& c = xyf::ble_sender::chip();
    const bool known = c.asked;
    bluetooth_works = works_asks;
    const bool asked = xy_forever::usb_menu::bluetooth_ask(false);
    bluetooth_works = 0;
    if (!asked) return false;
    if (!bluetooth_asked) bluetooth_asked = 1;
    if (!starts && c.asked && !known) return false;
    const bool stuck = c.asked && !c.closed;
    const App is = app.bluetooth.brought;
    app.bluetooth.brought = App::none;
    const bool asks = !stuck && c.answered && !c.unfinished && c.now != App::none && c.have[uint32_t(is)] &&
                      xyf_core::ble::release(is).patch > xyf_core::ble::release(c.now).patch;
    XYF_SIM_LOG("menu: Bluetooth question: %s", asks ? app.bluetooth.by : "none");
    if (!asks && !stuck) return true;
    if (starts) app.screen = xyf::menu::Screen::main;
    app_action = uint32_t(xyf::menu::bluetooth_offer(app, is, starts));
    if (stuck) {
        xyf::menu::Bluetooth& b = app.bluetooth;
        b.offers = false;
        b.phase = xyf::menu::Bluetooth::stopped;
        b.title = "Bluetooth does not answer";
        b.line = xyf::ble_sender::power_cycle;
        XYF_SIM_LOG("menu: Bluetooth: %s | %s", b.title, b.line);
    }
    xyf::settings::gate_open(home_gate);
    dirty = 1;
    return true;
}
// Over a page of the menu, once nothing was pressed or worked for a moment.
__attribute__((cold)) void offer_step() {
    using xyf::menu::Screen;
    const uint32_t now = ms_since(result.start_cycles);
    const Screen s = app.screen;
    const bool page = s == Screen::main || s == Screen::firmware || s == Screen::content || s == Screen::settings ||
                      s == Screen::device || s == Screen::versions || s == Screen::about ||
                      (s == Screen::mods && !app.guide_open && !app.guide_pending);
    if (!page || app_action || boot_waits || app.hold || keys_down[0] || keys_down[1] || saver.on || home_waits() ||
        app.storage != xyf::menu::storage_ready || lesson_shown() || uninstall_runs() ||
        xy_forever::mods_io::converging() || xy_forever::mods_io::page_waits() ||
        xy_forever::usb_menu::trust_prompt() || xy_forever::usb_menu::page_busy() ||
        xy_forever::usb_menu::files_moving() || xy_forever::usb_menu::must_repeat()) {
        offer_from = now;
        return;
    }
    if (now - offer_from < offer_quiet_ms || now - last_key_ms < offer_quiet_ms) return;
    offer_decided(xyf::menu::Bluetooth::no_start);
}
// Before a start that no computer asked for. once: its firmware, ~0u the startup firmware. True: the start waits.
__attribute__((cold)) bool offer_holds(uint32_t once) {
    using xyf::menu::Bluetooth;
    if (app.bluetooth.brought == Bluetooth::App::none || start_hosted) return false;
    const uint32_t now = ms_since(result.start_cycles) | 1u;
    if (!offer_start) offer_start = now;
    const bool decided = offer_decided(once != ~0u ? Bluetooth::start_once : Bluetooth::start_default);
    if (!decided && now - offer_start < offer_start_ms) return true; // (never longer than that)
    offer_start = 0;
    if (app.screen != xyf::menu::Screen::bluetooth) return false;
    const xyf::catalog::Catalog* const c = xy_forever::xyf_boot::catalog();
    if (once != ~0u)
        for (uint32_t k = 0; k != sizeof(app.once); ++k) app.once[k] = c->items[once].id[k];
    xy_forever::mods_io::converge_done();
    return true;
}
#endif

// The converge sequence ended: boot the default (the desired state), or back to the menu with the reason (the
// changes stay pending).
Pass converge_step(Result& r, Menu& m, bool lost) {
    const uint32_t saved = xy_forever::mods_io::converge_state();
    if (!saved) return pass_on;
    if (saved == xy_forever::mods_io::converge_boot) {
        // A finished converge can still have its boot deferred when a USB rehearsal starts.
        if (lost || !xy_forever::xyf_boot::link_idle() || xy_forever::usb_menu::page_busy() ||
            xy_forever::usb_menu::window_held()) // never with the plan's write window open
            return pass_next;
        if (xy_forever::usb_menu::settings_waiting()) { // a setting changed over USB: saved first, as PLAY's boot
            xy_forever::usb_menu::settings_now();
            return pass_next;
        }
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
        if (offer_holds(xy_forever::mods_io::converge_entry())) return pass_next;
#endif
        present(must); // the progress screen's last frame (the plan done: every dot lit) first
        set_leaving(true); // then nothing more (the menu log's write waits draw no frame)
        const uint32_t once = xy_forever::mods_io::converge_entry(); // a boot once
        xy_forever::mods_io::converge_done();
        xy_forever::usb_menu::menu_log_leave("leave: the saved setup applied, booting",
                                             once != ~0u ? "once" : "the startup firmware");
        XYF_SIM_ONLY(log_boot(once));
        if (once != ~0u) xy_forever::xyf_boot::choose_dev(boot_entry = once);
        else xy_forever::xyf_boot::choose_default();
        r.exit_reason = exit_play;
        return pass_leave;
    }
    if (saved == xy_forever::mods_io::converge_failed || saved == xy_forever::mods_io::converge_note) {
        bool passes = false;
        m.status = xy_forever::mods_io::converge_reason(&passes);
        m.status_runs = false;
        if (saved == xy_forever::mods_io::converge_failed) XYF_SIM_LOG("menu: save failed: %s", m.status);
        else XYF_SIM_LOG("menu: plan ended, the menu stays: %s", m.status);
        xyf::menu::pass_line(app, passes ? m.status : 0); // a note only for information
        if (saved == xy_forever::mods_io::converge_failed) xy_forever::mods_io::page_wait_end("it failed");
        if (xy_forever::mods_io::converge_goes_on()) // a boot once's changes are made
            boot_waits = uint32_t(xyf::menu::Action::boot_applied);
        xy_forever::mods_io::converge_done();
        dirty = 1;
        // the first start's setup ends: its record "done" (no question)
        if (xy_forever::mods_io::setup_ended()) {
            xy_forever::usb_menu::setup_end();
            XYF_SIM_LOG("setup: ended");
            lesson_start(true); // once: under the waiting screen until that is over
        }
    }
    return pass_on;
}

// The picks (menu.hpp State): the startup firmware and the settings as the last clicks left them, in effect from here
// and saved on their own at a quiet moment. Only from the loop, never from inside a wait (job_frame): a save's write
// waits on storage with its record already made, so a pick taken there would count as written and be lost.
void take_picks() {
    if (app.picked[0]) {
        const bool taken = xy_forever::mods_io::startup(app.picked) == xyf::usbp::s_ok;
        XYF_SIM_LOG("menu: base %s: %s", taken ? "picked" : "refused", app.picked);
        app.picked[0] = 0;
        if (taken) app.pending = app.unlisted = true; // (as in settings_step)
    }
    const uint32_t set = app.settings_picked;
    app.settings_picked = 0;
    for (uint32_t row = 0; row != xyf::settings::rows; ++row)
        if (set >> row & 1u) { // the line says why not
            const uint32_t value = app.setting_value[row];
            app.settings_note = xy_forever::usb_menu::settings_set(row, value);
            XYF_SIM_LOG("settings: set row %u to %u: note=%s", row, value, app.settings_note ? app.settings_note : "");
        }
}

// Mod switches are saved, and the mods they are for not read yet.
bool mods_unknown() { return *xy_forever::mods_io::mod_switches() && !xy_forever::usb_menu::open_xy_mods(); }
// A menu action that the action step did not hold back: leave to boot, a page's change, the boot plan.
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The install page's work: a look at the file and the chip, or after a whole hold one attempt. Nothing moves and every
// key is dropped until it ends. While something else works the page waits for it.
bool bluetooth_verify XYF_DATA = false;
xyf::motion::Glide bar_way XYF_DATA = {}; // an install's bar (bluetooth_frame)
uint32_t bluetooth_power XYF_DATA = 0; // what the power readings said last: 1 waiting, 2 too low, 3 enough
struct BluetoothSaid {
    const char *line, *next;
};
BluetoothSaid bluetooth_run(bool confirm) {
#if defined(XYF_SIM)
    if (confirm && xyf_sim::ble_target()) app.bluetooth.target = xyf_core::ble::App(xyf_sim::ble_target());
    if (xyf_sim::ble_sender())
#endif
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    {
        const xyf::ble_sender::Said said =
            xy_forever::usb_menu::bluetooth_sender(app.bluetooth.target, confirm, bluetooth_verify);
        return {said.line, said.next};
    }
#endif
#if defined(XYF_SIM)
    return {xy_forever::usb_menu::bluetooth_check(confirm), nullptr};
#endif
}
__attribute__((cold)) void bluetooth_work(bool confirm) {
    using xyf::menu::Bluetooth;
    Bluetooth& b = app.bluetooth;
    if (confirm) {
        b.phase = Bluetooth::runs;
        b.offers = false;
        b.bar = 0;
        bar_way = {};
        bar_way.on = 1;
        dirty = 0;
        ui_screen = 0;
        ui_status = " ";
        present(must);
        present(moves); // the page in the other buffer too: only the waves and the bar are drawn from now on
    }
    bluetooth_works = works_alone;
    const BluetoothSaid said = bluetooth_run(confirm);
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    xy_forever::key_ui::bluetooth_pass(nullptr); // what was pressed meanwhile goes
    xy_forever::usb_menu::bluetooth_ran();
#endif
    bluetooth_works = 0;
    held.key = xyf::key_repeat::none;
    app.shift_held = false; // (its release too may have been dropped)
    if (!confirm && said.line && xyf::menu::waits(said.line)) return; // busy: again at the next pass
    dirty = 1;
    b.powered = b.low = false; // until two new readings
    bluetooth_power = 0;
    if (!confirm && !said.line) {
        b.phase = Bluetooth::ready;
        bluetooth_since = xyf::clock::ms();
        const char* ready = "Ready, hold button 2";
        (void)ready;
#if defined(XYF_SIM)
        if (!xyf_sim::ble_sender())
            ready = xyf_sim::ble_needs_launch() ? "Ready to verify" :
                    xyf_sim::ble_blocked()      ? "Ready to repair" :
                                                  "File verified";
#endif
        XYF_SIM_LOG("menu: Bluetooth: %s | %s", ready, said.next ? said.next : "");
        return;
    }
    b.phase = Bluetooth::stopped;
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    const xyf::ble_sender::Chip& c = xyf::ble_sender::chip();
    if (c.now == b.target && !c.unfinished && c.closed) b.phase = Bluetooth::done;
#endif
    b.title = said.line;
    b.line = said.next;
    XYF_SIM_LOG("menu: Bluetooth: %s | %s", b.title, b.line ? b.line : "");
    bool back = true;
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    back = c.answered && c.closed; // else the text stays: only it holds an OS back from a line left open
#endif
    if (!back) b.offers = false;
    if (b.offers) { // nothing to offer after all: nobody asked for this page
        app_action = uint32_t(xyf::menu::bluetooth_back(app, false));
        firmware_asked = xy_forever::mods_io::startup_hash();
    }
}
#endif
Pass action_effect(Result& r, Menu& m, uint32_t action) {
    using xyf::menu::Action;
    if (action == uint32_t(Action::continue_boot)) {
        set_leaving(true); // nothing drawn but the starting screen
        xy_forever::usb_menu::menu_log_leave("leave: boot the startup firmware (PLAY)");
        XYF_SIM_ONLY(log_boot(~0u));
        xy_forever::xyf_boot::choose_default();
        r.exit_reason = exit_play;
        return pass_leave;
    }
    if (action == uint32_t(Action::undo)) { // the source-missing line's offer: the previous entry back
        const char* line = xy_forever::usb_menu::content_undo();
        XYF_SIM_LOG("menu: undo: %s", line ? line : "-");
        if (line) m.status = line;
        return pass_next;
    }
    if (action == uint32_t(Action::mark_base)) { // the Firmware page's m2: a delete mark, or its undo
        app.base_note = xy_forever::mods_io::base_mark(app.entry);
        XYF_SIM_LOG("menu: firmware mark: %s: note=%s", app.catalog->items[app.entry].id,
                    app.base_note ? app.base_note : "");
        return pass_next;
    }
    if (action == uint32_t(Action::undo_change)) { // a Review row put back (its row
        bool done = false; // goes; a line only when it cannot be)
        const char* said = xy_forever::mods_io::undo_change(app.entry, done);
        app.changes_note = done ? 0 : said;
        xy_forever::usb_menu::menu_log_event("changes: undo:", said ? said : "-");
        XYF_SIM_LOG("menu: undo change %u: %s", app.entry, said ? said : "-");
        return pass_next;
    }
    if (action == uint32_t(Action::undo_all)) {
        bool done = false;
        app.changes_note = xy_forever::mods_io::undo_all(done);
        xy_forever::usb_menu::menu_log_event("changes: undo all:", app.changes_note ? app.changes_note : "-");
        XYF_SIM_LOG("menu: undo all: %s", app.changes_note ? app.changes_note : "-");
        return pass_next;
    }
    if (action == uint32_t(Action::apply) || action == uint32_t(Action::apply_stay)) { // the progress screen
        xy_forever::mods_io::converge_begin(action == uint32_t(Action::apply) ? xy_forever::mods_io::why_apply :
                                                                                xy_forever::mods_io::why_apply_stay);
        XYF_SIM_ONLY(log_progress()); // the progress screen's first frame
        return pass_next;
    }
    // the waiting changes as every boot makes them, then the firmware
    if (action == uint32_t(Action::boot_once) || action == uint32_t(Action::boot_applied)) {
        namespace mi = xy_forever::mods_io;
        if (action == uint32_t(Action::boot_once) &&
            (mi::unsaved() || xy_forever::usb_menu::content_reading() || mods_unknown() ||
             (app.changes && xyf::changes::total(*app.changes)))) {
            mi::converge_begin(mi::why_apply_stay);
            mi::converge_before_once();
            XYF_SIM_LOG("menu: boot once: the changes first");
            return pass_next;
        }
        const uint32_t code = mi::converge_request(2, app.once, true);
        XYF_SIM_LOG("menu: boot once: %s: %u", app.once, code);
        if (code) m.status = code == xyf::usbp::s_busy ? "Busy: try again." : "Can't boot this firmware.";
        return pass_next;
    }
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (action == uint32_t(Action::bluetooth_check)) { // the look itself comes once the page is drawn
        // Refresh both readings without cutting short the settling period after a role change.
        if (!xyf::battery::state.again) xyf::battery::state.asked = 0;
        return pass_on;
    }
    if (action == uint32_t(Action::bluetooth_confirm)) {
        if (app.screen == xyf::menu::Screen::bluetooth) bluetooth_work(true);
        return pass_next;
    }
#endif
    if (action == uint32_t(Action::uninstall)) { // the Uninstall page's hold, to its end
        app.settings_note = xy_forever::usb_menu::menu_uninstall();
        XYF_SIM_LOG("menu: uninstall: %s", app.settings_note ? app.settings_note : "");
        dirty = 1;
        return pass_next;
    }
    if (action == uint32_t(Action::tutorial)) {
        lesson_start(false);
        return pass_on;
    }
    app.screen = xyf::menu::Screen::main; // show the result line
    m.status = "Not available.";
    return pass_on;
}

// The action a key asked for (or a boot that waited for its save): held back while the progress screen runs, while a
// boot cannot go yet (the link lost, a USB job, a setting to save first); else its effect.
Pass action_step(Result& r, Menu& m, bool lost, uint32_t action) {
    using xyf::menu::Action;
    app_action = 0;
    dirty = 1;
    // The converge sequence runs (the progress screen): no other action.
    if (action != uint32_t(Action::redraw) && xy_forever::mods_io::converging()) {
        app.screen = xyf::menu::Screen::main;
        return pass_next;
    }
    // the key found nothing pending, then home_pump took a change over USB before the
    // action runs here, or the active workspace, firmware.version or the mods are not the default's: converge first
    if (action == uint32_t(Action::continue_boot) &&
        (app.pending || // (the library read again since: another default)
         xy_forever::mods_io::unsaved() || xy_forever::usb_menu::content_reading() || // (saved pack changes not known)
         mods_unknown() || // (nor the mods')
         xy_forever::mods_io::workspace_mismatch() || xy_forever::mods_io::version_mismatch() ||
         xy_forever::usb_menu::test_mods_in()))
        action = uint32_t(Action::apply);
    const bool boots = xyf::menu::boots(Action(action)); // or its plan alone: held back the same
#if defined(XYF_SIM)
    const bool offer_read = app.screen == xyf::menu::Screen::main; // the repair's offer is Home's line
#endif
    if (boots) app.screen = xyf::menu::Screen::main; // from any page: what holds it back, or its end, shows there
#if defined(XYF_SIM)
    if (boots && xyf_sim::ble_blocked()) {
        m.status = offer_read ? xyf_sim::ble_repair() : xyf_sim::ble_blocked();
        if (!xyf_sim::ble_blocked()) xyf::menu::pass_line(app, m.status); // done: no failure's line
        dirty = 1;
        return pass_on;
    }
#elif defined(XYF_BLE_GATED)
    if (boots && xyf::ble_sender::no_start()) {
        m.status = xyf::ble_sender::no_start();
        return pass_on;
    }
#endif
    if (lost && boots) {
        m.status = " "; // the status line shows the lost link
        return pass_next;
    }
    if (boots) { // not while a USB job runs
        if (const char* busy = xy_forever::usb_menu::menu_busy()) {
            // a save still written (a setting, a pack turned on): the boot waits for it, then
            // goes on by itself; only a job that does not end by itself refuses
            if (xy_forever::usb_menu::page_finishing()) {
                XYF_SIM_LOG("menu: boot waits for a save");
                boot_waits = action;
            } else m.status = busy;
            return pass_next;
        }
        if (app.mods_edited || app.mods_resume || app.pack_op) { // turned in this pass: saved first (settings_step)
            boot_waits = action;
            return pass_on; // (the screen goes on meanwhile)
        }
        if (xy_forever::usb_menu::settings_waiting()) { // a setting saved now, in this boot
            xy_forever::usb_menu::settings_now();
            XYF_SIM_LOG("menu: boot waits for a setting's save");
            boot_waits = action;
            return pass_on;
        }
    }
    if (action != uint32_t(Action::redraw)) boot_waits = 0; // another key: the waiting boot goes
    // changed since m4 (a click, USB); a boot once's own plan may have deleted it
    if (boots && action != uint32_t(Action::boot_applied) && xy_forever::mods_io::startup_hash() != firmware_asked) {
        XYF_SIM_LOG("menu: no boot: not the firmware m4 was pressed on");
        return pass_on;
    }
    return action_effect(r, m, action);
}

// the saver's start, frames and end; while it has the screen, nothing else redraws (one full redraw on the
// wake shows the menu as it is then). True: its next frame.
bool saver_step() {
    // A screen that stays, the tutorial, USB work, a boot plan or a content change: it ends, idle starts again.
    const bool build = xy_forever::usb_menu::page_busy() || xy_forever::mods_io::converging() ||
                       xy_forever::mods_io::page_waits() || // (and the first start's setup, to its last page)
                       lesson_shown();
    xyf::saver::warn(saver, xyf::battery::warning() != 0);
    const uint32_t steps =
        saver.on && frame_due(xyf::motion::full, true) ? xyf::motion::ticks(cycles_div1024() - presented_at) : 0;
    const bool frame = xyf::saver::pass(
        saver, xyf::clock::ms(),
        measured == 3 ? measured_saver_ms : xyf::settings::saver_ms(xy_forever::usb_menu::settings().saver),
        xyf::saver::holds(app, xy_forever::usb_menu::trust_prompt()) || build ||
            xy_forever::usb_menu::host_activity() != 0 || xy_forever::usb_menu::host_requested(),
        steps);
    XYF_SIM_ONLY(saver_pass());
    if (saver.on) dirty = 0;
    else if (frame) dirty = 1;
    return saver.on && frame;
}

// Redraw when a passing line on Home or Mods expires. Leave any newer status alone.
void passing_step(Result& r, Menu& m) {
    if (xy_forever::mods_io::page_waits() || lesson_shown() || home_kept) return; // home does not show yet
    if (app.passing && app.passing != m.status && app.passing != app.mods_line) xyf::menu::pass_line(app, 0);
    const uint32_t now = ms_since(r.start_cycles);
    if (const char* gone = xyf::menu::passing_step(app, now)) {
        XYF_SIM_LOG("menu: line gone: %s at %u ms (shown at %u ms)", gone, now, app.passing_since);
        if (m.status == gone) m.status = " ";
        dirty = 1;
        xy_forever::usb_menu::menu_log_event("screen: gone:", gone);
    }
}

#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// Keep the page ready at the owner's pace. A hold asks again; its final check requires both new replies.
// During a brief refresh the page may keep the previous decision, but a USB change cancels the hold at once.
void bluetooth_power_step() {
    namespace B = xyf::battery;
    xyf::menu::Bluetooth& b = app.bluetooth;
    if (app.screen != xyf::menu::Screen::bluetooth || b.phase != xyf::menu::Bluetooth::ready) return;
    B::State& s = B::state;
    const uint32_t now = xyf::clock::ms(), bus = xy_forever::usb_menu::usb_resets();
    const bool waiting = s.asked && !s.again && s.bus == bus && !B::answered(s) && now - s.asked_ms < B::gap_ms;
    if (!waiting) {
        const bool ready = B::update_power(s, now, bus);
        const bool low = !ready && B::settled(s, now, bus);
        const uint32_t power = ready ? 3 : low ? 2 : 1;
        if (power != bluetooth_power) {
            bluetooth_power = power;
            b.powered = ready;
            b.low = low;
            dirty = 1;
            XYF_SIM_LOG("menu: Bluetooth power: %s", ready ? "ready" : low ? "too low" : "waiting for a reading");
        }
    }
    const bool cable = B::charging(s) || (xy_forever::usb_menu::host_marks() & 1u);
    if (!app.hold && b.cable != cable) { // (the line stays as it is under a held button)
        b.cable = cable;
        dirty = 1;
    }
    const bool press = app.hold && !app.hold_timed && b.powered;
    // The last reading stays known, so the battery mark doesn't blink; a decision still needs both new answers.
    if (!s.again && (press || (!app.hold && B::answered(s) && now - s.asked_ms >= B::retry_ms))) s.asked = 0;
}
#endif

#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// ---- the Bluetooth pages (docs/architecture/bluetooth-sender.md, "The page") -----------------------------------------
bool bluetooth_opened XYF_DATA = false;
__attribute__((cold)) void bluetooth_known() {
    using App = xyf::menu::Bluetooth::App;
    xyf::menu::BluetoothKnown k;
    k.now = App::v101;
    k.unfinished = App::none;
    k.answered = k.have[2] = true;
    k.have[0] = k.have[1] = k.either = false;
    k.asks = !bluetooth_asked;
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    const xyf::ble_sender::Chip& c = xyf::ble_sender::chip();
#if defined(XYF_SIM)
    k.have[2] = xyf_sim::ble_staged(); // (the simulator's other models: an update to 1.0.2 alone)
    if (xyf_sim::ble_sender())
#endif
    {
        k.now = c.now;
        k.answered = c.answered;
        k.have[1] = c.have[1];
        k.have[2] = c.have[2];
        // (Which version it was can be lost with its file: the newest one that is here.)
        k.either = c.unfinished && c.target == App::none;
        if (c.unfinished)
            k.unfinished = c.target != App::none ? c.target : c.have[2] || !c.have[1] ? App::v102 : App::v101;
    }
#endif
    static_assert(sizeof(k) == 8, "bytes");
    xyf::menu::BluetoothKnown& known = app.bluetooth;
    for (uint32_t i = 0; i != sizeof(k); ++i) {
        uint8_t& was = reinterpret_cast<uint8_t*>(&known)[i];
        const uint8_t is = reinterpret_cast<const uint8_t*>(&k)[i];
        if (was != is) dirty = 1;
        was = is;
    }
    // An unfinished install: XY Forever opens on its page, unless it was open in this start.
    if (app.screen == xyf::menu::Screen::bluetooth) bluetooth_opened = true;
    if (k.unfinished == App::none || bluetooth_opened || app.screen != xyf::menu::Screen::main || app_action ||
        app.storage != xyf::menu::storage_ready || plan_covers() || uninstall_runs() ||
        xy_forever::mods_io::page_waits() || lesson_shown())
        return;
    bluetooth_opened = true;
    app_action = uint32_t(xyf::menu::bluetooth_open(app, k.unfinished));
    XYF_SIM_LOG("menu: opens on the unfinished Bluetooth install");
    dirty = 1;
}
// The page is drawn, the line isn't open yet: a look at the file and the chip for the install page, or the question.
__attribute__((cold)) void bluetooth_asks() {
    using xyf::menu::Screen;
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    // (Draws nothing. A page with many moving dots always has a picture on its way.)
    if (app.bluetooth.brought != xyf_core::ble::App::none) offer_step();
#endif
    if (app_action || app.hold || lesson_shown() || dma_runs()) return;
    if (app.screen == Screen::bluetooth) {
        if (app.bluetooth.phase == xyf::menu::Bluetooth::looks) bluetooth_work(false);
        return;
    }
    const uint8_t want =
        app.screen == Screen::versions ? 2 : app.screen == Screen::device || app.screen == Screen::uninstall;
    if (bluetooth_asked >= want) return;
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    bluetooth_works = works_asks;
    if (xy_forever::usb_menu::bluetooth_ask(want == 2)) bluetooth_asked = want;
    bluetooth_works = 0;
#else
    bluetooth_asked = want;
#endif
}
#endif

// One pass of the menu loop: keys, A's link and USB, the jobs, an action, the frame, the pause. False: the menu ends
// (r.exit_reason says why).
bool menu_pass(Result& r, Menu& m) {
    read_keys();
    settings_step(m);
    XYF_LAP(lap_settings);
    turn_knobs(ms_since(r.start_cycles)); // after the stock poll
    XYF_LAP(lap_knobs);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    bluetooth_known();
    bluetooth_power_step();
#endif
    xyf::battery::pass(xy_forever::usb_menu::usb_resets(), // its answers came with the knobs' frames
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
                       app.screen != xyf::menu::Screen::bluetooth &&
#endif
                           !app_action && !boot_waits && xy_forever::usb_menu::usb_quiet());
#if defined(XYF_BLE_PROBE) || defined(XYF_SIM)
    if (const char* line = xyf::ble_uart::pass()) {
        m.status = line;
        dirty = 1;
    }
#endif
    held_step(r);
    if (home_step(r)) return false;
    XYF_LAP(lap_receive);
    if (xy_forever::xyf_boot::tick()) dirty = 1;
    XYF_LAP(lap_tick);
    storage_step();
    const bool lost = xy_forever::xyf_boot::link_lost();
    if (lost && !m.shown_lost) {
        XYF_SIM_LOG("menu: storage link lost: %s%s", xy_forever::xyf_boot::status(),
                    lost_ends_menu() ? "" : " (USB still answers)");
        m.shown_lost = true;
        m.status = " ";
        dirty = 1;
    } // shown at once
    if (lost_ends_menu()) {
        r.exit_reason = exit_link;
        return false;
    }
    lesson_step(lost);
    XYF_LAP(lap_mods_prepare);
    jobs_step(m);
    if (const Pass p = converge_step(r, m, lost)) return p == pass_next;
    if (xy_forever::mods_io::page_waits() && (lost || xy_forever::usb_menu::host_greeted())) {
        xy_forever::mods_io::page_wait_end(lost ? "the link is lost" : "a computer connected");
        dirty = 1;
    }
    if (app.pressed) { // a key: a failure's or a note's line goes (not a running job's, an offer)
        app.pressed = false;
        if (!m.status_runs && !app.undo_offer && !(m.status[0] == ' ' && !m.status[1])) {
            XYF_SIM_LOG("menu: line gone: %s (a key) at %u ms", m.status, ms_since(r.start_cycles));
            m.status = " ";
            dirty = 1;
        }
    }
    boot_waits = xyf::menu::waiting_boot(app, boot_waits); // home left: the waiting boot goes
    if (boot_waits && !app_action && !xy_forever::usb_menu::page_busy()) { // its save written
        app_action = boot_waits;
        boot_waits = 0;
    }
    take_picks(); // this pass's clicks, before the action
    if (const uint32_t action = app_action)
        if (const Pass p = action_step(r, m, lost, action)) return p == pass_next;
    XYF_LAP(lap_action);
    if (usb_view_changed()) dirty = 1; // the USB mark, the activity line or the About page's image changed
    const bool saves = saver_step();
    XYF_LAP(lap_saver);
    kept_step(m);
    passing_step(r, m);
#if defined(XYF_SIGNAL_PROBE)
    if (signal_pass()) return true;
#endif
    if (dirty || redraw_owed) {
        dirty = redraw_owed = 0;
        app.line_runs = m.status_runs;
        show(0, m.status);
    } else {
        if (saves || moving_frame_due(!xy_forever::xyf_boot::link_idle())) present(moves);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
        bluetooth_asks();
#endif
    }
    XYF_LAP(lap_present);
    // after a failed check the menu waits for a choice (never the broken default).
    // The boot menu never times out.
    pass_pause(xy_forever::mods_io::converging()); // a plan's steps run every pass, no pause
    return true;
}

// The menu, on an open key link: its passes until it ends. A boot: the starting screen (the logo) right after home or a
// boot's progress screen (nothing drawn between). A lost link to A: nothing more (the fault screen follows).
void run_menu(Result& r) {
    Menu m = {" ", false, false};
    menu_begin(r, m);
    while (menu_pass(r, m)) {}
    menu_screen = 0;
    if (r.exit_reason != exit_play) return;
    starting_name();
    show(2, " ");
}

// a menu pass's keys and frame from inside a long wait (Where::wait) or a job's own long work (the pack import's
// checkpoint). Keys: read every wait_keys_ms, as a quick menu loop pass reads them, and applied to what the menu shows
// as the loop applies them (the menu's state only: a pick or an action a key asks for is the loop's, after the wait).
// Then a frame when that changed the screen, or a plan's progress screen's next one is due (moving_pace). So a key shows
// at once, and a plan's bar moves, while B waits on storage or works. Only while the menu loop has the screen, never
// from an interrupt, inside a frame, inside a key's handling or inside itself.
// Look every 2 ms, or every quarter ms on the setup's and the tutorial's waiting pages, whose picture moves.
const uint32_t wait_keys_ms = 16, look_units = 780, first_look_units = 98;
uint32_t looked_at XYF_DATA = 0;
}
namespace xy_forever { namespace key_ui {
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
void bluetooth_pass(const char* line) {
    key_polling = 1;
    poll_keys(); // (on_key drops them)
    key_polling = 0;
    int32_t turns[4];
    xy_forever::knob_input::pass(ms_since(result.start_cycles), false, turns); // the power controller's answers
    if (!line) return bluetooth_frame(0, 0); // the wait for the power: nothing is on the line
    XYF_SIM_LOG("menu: Bluetooth shows: %s", line);
}
#endif
void host_starts() { start_hosted = true; }
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
void bluetooth_brought(uint32_t brought, const char* version) {
    xyf::menu::Bluetooth& b = app.bluetooth;
    if (!brought || brought < uint32_t(b.brought)) return; // (in the order of the versions)
    if (app.screen == xyf::menu::Screen::bluetooth && b.offers && b.target == xyf_core::ble::App(brought))
        return; // it asks already
    b.brought = xyf_core::ble::App(brought);
    xyf::menu::firmware_name(b.by, sizeof(b.by), "OP-XY", version, xyf::store::kind_official);
    offer_from = ms_since(result.start_cycles);
}
#endif
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
void bluetooth_frame(uint32_t done, uint32_t all) {
    if (!xyf::menu::bluetooth_runs(app) || presenting || key_polling || wait_pass) return;
    wait_pass = 1; // work: within its budget, and never in step with the display's pulse (key_ui_pace.ipp)
    if (frame_due(xyf::motion::full, true) && page_ready() && xyf::screen::kind(screen_facts()) == xyf::screen::menu) {
        const uint32_t now = xyf::clock::ms(), to = all ? xyf::ui::scale(xyf::ui::hold_full, done, all) : 0u;
        if (to > bar_way.to) xyf::motion::head_for(bar_way, to, now, false);
        app.bluetooth.bar = uint16_t(xyf::motion::place(bar_way, now));
        present(moves);
    }
    wait_pass = 0;
}
#endif
void job_frame(bool waits) {
    const uint32_t t = cycles_div1024(); // (nothing else first: a tight loop calls this at every turn)
    const uint32_t gone = t - looked_at;
    if (gone < first_look_units || !where_screen || presenting || key_polling || wait_pass) return;
    if (gone < look_units && !xyf::tutorial::waits(lesson) && !xy_forever::mods_io::page_waits()) return;
    if (in_interrupt()) return;
    looked_at = t;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (xyf::menu::bluetooth_runs(app))
        return bluetooth_frame(0, 0); // a save between two frames: the waves, nothing else
#endif
    wait_pass = 1;
    if (menu_screen && ms_since(keys_at) >= wait_keys_ms) {
        read_keys();
        turn_knobs(ms_since(result.start_cycles));
        if (xyf::key_repeat::due(held, ms_since(result.start_cycles)) && !lesson_shown()) dispatch(held.key, 1);
    }
    if (menu_screen && ms_since(result.start_cycles) >= kept_ms) show_home();
    const bool marks = menu_screen && marks_changed();
    const bool moving = moving_frame_due(waits);
    const bool still = saver.on; // the saver's frames are the loop's (a key that wakes it sets dirty and ends it)
    if (dirty) { // the loop's pass still draws its own state at its end (its status line may have changed meanwhile)
        dirty = 0;
        if (!tutorial_visible()) redraw_owed = 1; // (which has no status line)
        present(changed);
    } else if (!still && (moving || marks)) present(marks ? changed : moves);
    wait_pass = 0;
}
void checking_wait(uint32_t ms) {
    if (ms < checking_ms || where_screen || !display_checked()) return;
    if (checking_for && !frame_due(xyf::motion::full, true)) return;
    const bool first = !checking_for;
    checking_for = 1 + ms - checking_ms;
    if (first) show(5, "");
    else present(moves);
}
bool checking_shows() { return checking_for != 0; }
void checking_done() { checking_for = 0; }
void start_picture(const char* firmware) {
    if (*starting_what || !display_checked()) return;
    for (uint32_t i = 0; i + 1 != sizeof(starting_what) && firmware[i]; ++i) starting_what[i] = firmware[i];
    show(2, " ");
}
void start_picture_stays() {
    if (display_checked()) display_finish();
}
// a key event from the host (menu over USB), as if from the PSoC.
void inject_key(uint32_t key, uint32_t pressed) {
    if (key >= xyf::menu::key_turn_first && key <= xyf::menu::key_turn_last) { // a knob turn, one row
        const uint32_t knob = ((key - xyf::menu::key_turn_first) >> 1) + 1;
        if (pressed) dispatch(xyf::menu::turn_key(knob, (key & 1u) != 0), 1);
    } else {
        key_injected = 1;
        on_key(key, pressed);
        key_injected = 0;
    }
}
void take_clicks() { take_picks(); }
void tutorial_asked(uint32_t action, uint32_t step, xyf::tutorial::Report& report) {
    namespace T = xyf::tutorial;
    const uint32_t now = ms_since(result.start_cycles);
    if (action == 3) T::look(lesson, now);
    else if (action == 1) {
        const bool was = lesson_shown();
        T::leave(lesson, T::none);
        if (was) lesson_changed();
    } else if (T::follow(lesson, now)) lesson_changed();
    if (action == 2) {
        lesson_start(false);
        T::begin(lesson, step);
        lesson_changed();
    }
    T::report(lesson, report);
}
void refresh_catalog() {
    XYF_SIM_LOG("menu: the library read again");
    xyf::menu::rescan(app, xy_forever::xyf_boot::catalog()); // the data, never the page shown
    // home's values (the startup firmware, pending, the marks) back at once: a key later in this pass (the host's,
    // after a write's window close) reads them, and knob 2 stepped from no firmware to the top row
    const bool same_changes = xy_forever::mods_io::library_read(app);
    // An action asked for just before, which the loop has not run yet, stays only while it is for what the owner saw: a
    // delete mark for that firmware, an undo for those changes. The others check it when they run: a start, the startup
    // firmware at its m4 (action_step) or its own by name (converge_once); the uninstall, its page's check.
    using xyf::menu::Action;
    const Action asked = Action(app_action);
    if (asked == Action::mark_base ? !xyf::menu::still_marks(app) :
                                     !same_changes && (asked == Action::undo_change || asked == Action::undo_all)) {
        XYF_SIM_LOG("menu: action %u dropped: the library changed", app_action);
        app_action = 0;
    }
    dirty = 1;
}
void host_view() {
    if (saver.on) return; // the wake redraws
    if (menu_screen && usb_view_changed()) present(changed);
}
void burst_frame() {
    if (lesson_shown() || xyf::ui::moves() || app.hold) job_frame();
}
void job_view() {
    if (menu_screen && !saver.on) present(changed);
}
}}
namespace {
