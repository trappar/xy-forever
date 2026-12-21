// Part of key_ui.cpp: B's menu loop (xy_forever_key_ui's run_menu), its pass in steps, included in place (in
// key_ui's anonymous namespace).
// The menu loop's own state: the status line (home's line), whether it is a running job's (#413: a key leaves it),
// and whether it already shows the lost link.
struct Menu {
    const char* status;
    bool status_runs;
    bool shown_lost;
};
// What a step of the pass leaves: the rest of the pass, the next pass (the loop's `continue`), or the menu's end
// (r.exit_reason set).
enum Pass { pass_on = 0, pass_next, pass_leave };

// The menu's first frame: its pages from the catalog, the first start's note, the progress screen at once when A
// doubted the saved inputs; then the knobs and the saver start.
void menu_begin(Result& r, Menu& m) {
    last_key_ms = r.link_ms;
    set_leaving(false); // #455: (a choice that could not boot comes back here)
    xyf::menu::start(app, xy_forever::xyf_boot::catalog(), true);
    app.storage = xy_forever::xyf_boot::storage_view(); // 193: the first row waits for the library
    if (const char* note = xy_forever::usb_menu::start_note()) { // the first start after an install
        m.status = note;
        xyf::menu::pass_line(app, note);
    }
    // #197: A doubted the saved inputs at a plain power-on: the progress screen from the first frame, then the boot
    if (const uint32_t doubt = xy_forever::xyf_boot::take_converge())
        xy_forever::mods_io::converge_begin(xy_forever::mods_io::why_power_on, doubt);
    show(0, m.status);
    xy_forever::knob_input::start(!r.identity_mismatch && (r.stages & stage_identity));
    xyf::saver::start(saver, xyf::clock::ms());
    menu_screen = 1; // key_ui::host_view may redraw from here
}

// Once A serves: the rows, marks, the save on leaving; a settings line becomes the status.
void settings_step(Menu& m) {
    const char* line = 0;
    if (xy_forever::usb_menu::settings_view(app, line)) dirty = 1;
    if (line) {
        m.status = line;
        m.status_runs = false;
        dirty = 1;
    }
}

// Held keys: a held - / + repeats; #187: m4 held on Uninstall (#318): the band, then the uninstall (as a key's).
// #417: the OS the Uninstall page names, checked as the uninstall checks it.
void held_step(Result& r) {
    if (xyf::key_repeat::due(held, ms_since(r.start_cycles))) dispatch(held.key, 1); // a held - / + repeats
    {
        const xyf::menu::Action held = xyf::menu::hold_step(app, ms_since(r.start_cycles));
        if (held == xyf::menu::Action::uninstall) app_action = uint32_t(held);
        else if (held != xyf::menu::Action::none) dirty = 1;
    }
    {
        const uint32_t os = xy_forever::usb_menu::uninstall_check(app.screen == xyf::menu::Screen::uninstall);
        if (os != app.uninstall_os) dirty = 1;
        app.uninstall_os = os;
    }
}

// Test 065: home answers every USB command; CONTINUE leaves home to boot the default. True: it left.
bool home_step(Result& r) {
    if (const uint32_t leave = xy_forever::usb_menu::home_pump()) {
        // 1: CONTINUE (the startup firmware); 2 + i: library.boot of catalog entry i.
        set_leaving(true); // #455, #456: nothing drawn but the starting screen
        if (leave == 1) xy_forever::xyf_boot::choose_default();
        else xy_forever::xyf_boot::choose_dev(boot_entry = leave - 2);
        r.exit_reason = exit_play;
        return true;
    }
    return false;
}

// 193: the library's state (the first row, the rows that need it); #187: home's storage wait moves (#418: its dot
// blinks about every 0.5 s).
void storage_step(Result& r) {
    if (const uint32_t view = xy_forever::xyf_boot::storage_view()) {
        if (view != app.storage) {
            app.storage = view;
            dirty = 1;
        }
    }
    using xyf::menu::Screen;
    const uint32_t v = app.storage;
    if (app.screen == Screen::main &&
        (v == xyf::menu::storage_starting || v == xyf::menu::storage_checking || v == xyf::menu::storage_repairing)) {
        const uint32_t step = ms_since(r.start_cycles) >> 9;
        if (step != app.wait_phase) {
            app.wait_phase = step;
            dirty = 1;
        }
    }
}

// The boot plan's and the content switch's work: the progress screen, pending, the first row, the status line.
void jobs_step(Menu& m) {
    if (xy_forever::mods_io::pump() && xy_forever::mods_io::converging()) dirty = 1; // the progress screen
    if (xy_forever::mods_io::menu_state(app)) dirty = 1; // pending, the first row
    if ((xy_forever::mods_io::converging() || uninstall_runs()) && frame_due(frame_ms))
        dirty = 1; // #416: the progress screen moves (#418: the uninstall's too)
    XYF_LAP(lap_mods_pump);
    uint32_t kind = 0;
    if (const char* line = xy_forever::usb_menu::content_line(kind)) {
        m.status = line;
        m.status_runs = kind == xy_forever::usb_menu::line_progress;
        dirty = 1;
    }
    app.undo_offer = xy_forever::usb_menu::content_offer(); // PLAY on the first row undoes
}

// The converge sequence ended (#197): boot the default (the desired state), or back to the menu with the reason (the
// changes stay pending).
Pass converge_step(Result& r, Menu& m, bool lost) {
    const uint32_t saved = xy_forever::mods_io::converge_state();
    if (!saved) return pass_on;
    if (saved == xy_forever::mods_io::converge_boot) {
        // A finished converge can still have its boot deferred when a USB rehearsal starts.
        if (lost || !xy_forever::xyf_boot::link_idle() || xy_forever::usb_menu::page_busy()) return pass_next;
        present(); // #418: the progress screen's last frame (the plan done: every dot lit) first
        set_leaving(true); // #455, #456: then nothing more (the menu log's write waits draw no frame)
        const uint32_t once = xy_forever::mods_io::converge_entry(); // #204: a boot once
        xy_forever::mods_io::converge_done();
        xy_forever::usb_menu::menu_log_leave("leave: the saved setup applied, booting",
                                             once != ~0u ? "once" : "the startup firmware");
        if (once != ~0u) xy_forever::xyf_boot::choose_dev(boot_entry = once);
        else xy_forever::xyf_boot::choose_default();
        r.exit_reason = exit_play;
        return pass_leave;
    }
    if (saved == xy_forever::mods_io::converge_failed || saved == xy_forever::mods_io::converge_note) {
        bool passes = false;
        m.status = xy_forever::mods_io::converge_reason(&passes);
        m.status_runs = false;
        xyf::menu::pass_line(app, passes ? m.status : 0); // #413: a note only for information
        xy_forever::mods_io::converge_done();
        dirty = 1;
        // #289: the first start's setup ends: its record "done" (#407: no question)
        if (xy_forever::mods_io::setup_ended()) xy_forever::usb_menu::setup_end();
    }
    return pass_on;
}

// A menu action that the action step did not hold back: leave to boot, a page's change, the boot plan, a setting.
Pass action_effect(Result& r, Menu& m, uint32_t action, bool boots) {
    using xyf::menu::Action;
    if (action == uint32_t(Action::continue_boot)) {
        set_leaving(true); // #455, #456: nothing drawn but the starting screen
        xy_forever::usb_menu::menu_log_leave("leave: boot the startup firmware (PLAY)");
        xy_forever::xyf_boot::choose_default();
        r.exit_reason = exit_play;
        return pass_leave;
    }
    if (action == uint32_t(Action::undo)) { // the source-missing line's offer: the previous entry back
        if (const char* line = xy_forever::usb_menu::content_undo()) m.status = line;
        return pass_next;
    }
    if (action == uint32_t(Action::pick_startup)) { // #407: the Firmware page's knob 2
        xy_forever::mods_io::startup_pick(app.entry);
        return pass_next;
    }
    if (action == uint32_t(Action::mark_base)) { // the Firmware page's m4: a delete mark, or its undo
        app.base_note = xy_forever::mods_io::base_mark(app.entry);
        return pass_next;
    }
    if (action == uint32_t(Action::undo_change)) { // #293: a Changes row put back (#413: its row
        bool done = false; // goes; a line only when it cannot be)
        const char* said = xy_forever::mods_io::undo_change(app.entry, done);
        app.changes_note = done ? 0 : said;
        xy_forever::usb_menu::menu_log_event("changes: undo:", said ? said : "-");
        return pass_next;
    }
    if (boots) { // #197: the inputs set, then converge (the progress screen)
        xy_forever::mods_io::converge_begin(xy_forever::mods_io::why_apply);
        return pass_next;
    }
    // #187: a value's knob on the Settings pages: #191, in effect at once and saved on its own at a
    // quiet moment; the line says why not.
    if (action == uint32_t(Action::set_setting)) {
        app.settings_note = xy_forever::usb_menu::settings_set(app.entry, app.setting_pick);
        return pass_next;
    }
    if (action == uint32_t(Action::uninstall)) { // #318: the Uninstall page's hold, to its end
        app.settings_note = xy_forever::usb_menu::menu_uninstall();
        dirty = 1;
        return pass_next;
    }
    app.screen = xyf::menu::Screen::main; // show the result line
    m.status = "Not available in this build.";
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
    // #470, #508: the key found nothing pending, then home_pump took a change over USB before the
    // action runs here, or the active workspace does not match the default: converge first
    if (action == uint32_t(Action::continue_boot) &&
        (xy_forever::mods_io::unsaved() || xy_forever::mods_io::workspace_mismatch()))
        action = uint32_t(Action::apply);
    const bool boots = action == uint32_t(Action::continue_boot) || action == uint32_t(Action::apply);
    if (lost && boots) {
        app.screen = xyf::menu::Screen::main;
        m.status = " "; // the status line shows the lost link
        return pass_next;
    }
    if (boots) { // not while a USB job runs
        if (const char* busy = xy_forever::usb_menu::menu_busy()) {
            app.screen = xyf::menu::Screen::main;
            // #418: a save still written (a setting, a pack turned on): the boot waits for it, then
            // goes on by itself; only a job that does not end by itself refuses
            if (xy_forever::usb_menu::page_finishing()) boot_waits = action;
            else m.status = busy;
            return pass_next;
        }
        if (xy_forever::usb_menu::settings_waiting()) { // #455: a setting saved now, in this boot
            xy_forever::usb_menu::settings_now();
            boot_waits = action;
            return pass_next;
        }
    }
    if (action != uint32_t(Action::redraw)) boot_waits = 0; // another key: the waiting boot goes
    return action_effect(r, m, action, boots);
}

// #315: the saver's start, frames and end; while it has the screen, nothing else redraws (one full redraw on the
// wake shows the menu as it is then).
void saver_step() {
    // A screen that stays, USB work, a boot plan or a content change: it ends, idle starts again.
    const bool build = xy_forever::usb_menu::page_busy() || xy_forever::mods_io::converging();
    const bool frame =
        xyf::saver::pass(saver, xyf::clock::ms(), xyf::settings::saver_ms(xy_forever::usb_menu::settings().saver),
                         xyf::saver::holds(app, xy_forever::usb_menu::trust_prompt()) || build ||
                             xy_forever::usb_menu::host_activity() != 0 || xy_forever::usb_menu::host_requested());
    if (saver.on) dirty = frame;
    else if (frame) dirty = 1;
}

// #413: home's passing line (pass_line) goes passing_ms after it is first drawn, drawn once more.
void passing_step(Result& r, Menu& m) {
    if (app.passing && app.passing != m.status) xyf::menu::pass_line(app, 0); // replaced or gone
    if (const char* gone = xyf::menu::passing_step(app, ms_since(r.start_cycles))) {
        m.status = " ";
        dirty = 1;
        xy_forever::usb_menu::menu_log_event("screen: gone:", gone);
    }
}

// One pass of the menu loop: keys, A's link and USB, the jobs, an action, the frame, the pause. False: the menu ends
// (r.exit_reason says why).
bool menu_pass(Result& r, Menu& m) {
    read_keys();
    settings_step(m);
    XYF_LAP(lap_settings);
    turn_knobs(ms_since(r.start_cycles)); // after the stock poll
    XYF_LAP(lap_knobs);
    held_step(r);
    if (home_step(r)) return false;
    XYF_LAP(lap_receive);
    if (xy_forever::xyf_boot::tick()) dirty = 1;
    XYF_LAP(lap_tick);
    storage_step(r);
    const bool lost = xy_forever::xyf_boot::link_lost();
    if (lost && !m.shown_lost) {
        m.shown_lost = true;
        m.status = " ";
        dirty = 1;
    } // #3: shown at once
    if (lost_ends_menu()) {
        r.exit_reason = exit_link;
        return false;
    }
    XYF_LAP(lap_mods_prepare);
    jobs_step(m);
    if (const Pass p = converge_step(r, m, lost)) return p == pass_next;
    if (app.pressed) { // #413: a key: a failure's or a note's line goes (not a running job's, an offer)
        app.pressed = false;
        if (!m.status_runs && !app.undo_offer && !(m.status[0] == ' ' && !m.status[1])) {
            m.status = " ";
            dirty = 1;
        }
    }
    boot_waits = xyf::menu::waiting_boot(app, boot_waits); // #411: home left: the waiting boot goes
    if (boot_waits && !app_action && !xy_forever::usb_menu::page_busy()) { // #418: its save written
        app_action = boot_waits;
        boot_waits = 0;
    }
    if (const uint32_t action = app_action)
        if (const Pass p = action_step(r, m, lost, action)) return p == pass_next;
    XYF_LAP(lap_action);
    if (usb_view_changed()) dirty = 1; // the USB mark, the activity line or the Info page's image changed
    saver_step();
    XYF_LAP(lap_saver);
    passing_step(r, m);
    if (dirty || redraw_owed) {
        dirty = redraw_owed = 0;
        show(0, m.status);
    }
    XYF_LAP(lap_present);
    // Test 059: after a failed check the menu waits for a choice (never the broken default).
    // Test 066 (project rule): the boot menu never times out.
    const bool plan = xy_forever::mods_io::converging(); // #416: a plan's steps run every pass, no pause
    // #144: shorter while MTP traffic runs; #416: none while a job works
    if (const uint32_t pause = plan ? 0u : xy_forever::usb_menu::menu_pause_us()) delay_us(pause);
    return true;
}

// The menu, on an open key link: its passes until it ends, then the starting screen (the logo) right after home or a
// boot's progress screen (#455: nothing drawn between).
void run_menu(Result& r) {
    Menu m = {" ", false, false};
    menu_begin(r, m);
    while (menu_pass(r, m)) {}
    menu_screen = 0;
    starting_name();
    // It ends to boot (exit_play: the screen names what starts) or on a lost link to A without USB (exit_link: the
    // fault screen follows).
    if (r.exit_reason != exit_play) starting_why = "internal link lost.";
    show(2, r.exit_reason == exit_play ? " " : "Internal link lost.");
}
