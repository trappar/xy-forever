// Part of sim/devices.cpp: the menu's and the Mods page's keys (as key_ui dispatch), included in place.
#if defined(XYF_MODS_PAGE) && defined(XYF_SETTING_OPTIONS)
// As key_ui's undo_change action (#293, #187): the Changes row's input put back (#413: a line only when it cannot be).
void undo_change() {
    bool done = false;
    const char* said = xy_forever::mods_io::undo_change(sim_app.entry, done);
    sim_app.changes_note = done ? 0 : said;
    xyf_sim::log("menu: undo change %u: %s", sim_app.entry, said ? said : "-");
}
#endif
#if defined(XYF_MODS_PAGE)
// The menu's action (key_ui's): what a key on the menu did, or a boot that waited for a save (#418).
uint32_t sim_boot_waits = 0;
void sim_act(xyf::menu::Action action) {
    using namespace xy_forever;
    using xyf::menu::Action;
    if (action == xyf::menu::Action::open_mods) {
        sim_mods = true;
        mods_io::open();
        log_page();
        return;
    }
    if (action == Action::continue_boot && (mods_io::unsaved() || mods_io::workspace_mismatch()))
        action = Action::apply; // #470, #508: as key_ui
    const bool boots = action == Action::continue_boot || action == Action::safe_mode || action == Action::restore ||
                       action == Action::apply;
    if (boots && !mods_io::saving()) { // as key_ui (the page's own write: converge waits)
        if (const char* busy = usb_service::menu_busy()) { // key_ui: the line, back on the home rows
            sim_app.screen = xyf::menu::Screen::main;
            // #418: as key_ui: a save still written: the boot waits for it (sim_boot_waits), then goes on
            if (usb_service::page_finishing()) {
                sim_boot_waits = uint32_t(action);
                xyf_sim::log("menu: boot waits for a save");
            } else sim_set_line(busy);
            return;
        }
#if defined(XYF_SETTINGS)
        if (usb_service::settings_waiting()) { // #455: as key_ui: a setting saved now, in this boot
            usb_service::settings_now();
            sim_boot_waits = uint32_t(action);
            xyf_sim::log("menu: boot waits for a setting's save");
            return;
        }
#endif
    }
    if (action != Action::none && action != Action::redraw) sim_boot_waits = 0; // as key_ui: another action
    if (action == xyf::menu::Action::continue_boot) { // as key_ui
        sim_leaving = true;                           // #455
        usb_service::boot_claim(true);                // #456: as key_ui's set_leaving
        xyf_sim::log("menu: continue");
#if defined(XYF_MENU_LOG)
        usb_service::menu_log_leave("leave: boot the default (PLAY)"); // as key_ui
#endif
        sim_leave = true;
        return;
    }
#if defined(XYF_SETTINGS)
#if defined(XYF_SETTING_OPTIONS)
    if (action == xyf::menu::Action::set_setting) { // as key_ui (#187: a value's knob)
        if (sim_app.entry != xyf::settings::row_memory)
            sim_app.settings_note = usb_service::settings_set(sim_app.entry, sim_app.setting_pick);
        else sim_app.settings_note = mods_io::memory_flip(); // (or why not)
        xyf_sim::log("settings: set row %u to %u: note=%s", sim_app.entry, sim_app.setting_pick,
                     sim_app.settings_note ? sim_app.settings_note : "");
        return;
    }
#endif
#endif
    if (boots) { // as key_ui: the inputs set, then converge
        xyf_sim::log("menu: %s", action == Action::safe_mode ? "safe mode" :
                                 action == Action::restore   ? "restore" :
                                                               "apply");
        mods_io::converge_begin(action == Action::safe_mode ? mods_io::why_safe :
                                action == Action::restore   ? mods_io::why_restore :
                                                              mods_io::why_apply);
        log_progress(); // the progress screen's first frame
        return;
    }
#if defined(XYF_CONTENT_SWITCH)
    if (action == xyf::menu::Action::undo) { // as key_ui (the first row's PLAY)
        const char* line = usb_service::content_undo();
        xyf_sim::log("menu: undo: %s", line ? line : "-");
        return;
    }
#endif
#if defined(XYF_SETTING_OPTIONS)
    if (action == xyf::menu::Action::undo_change) { // as key_ui (#293: a row that can't be undone here)
        undo_change();
        return;
    }
    if (action == xyf::menu::Action::pick_base) { // as key_ui (#407: the Firmware page's knob 2)
        xy_forever::mods_io::base_pick(sim_app.entry);
        xyf_sim::log("menu: base picked: %s", sim_app.catalog->items[sim_app.entry].id);
        return;
    }
    if (action == xyf::menu::Action::mark_base) { // as key_ui (the Firmware page's m4)
        sim_app.base_note = xy_forever::mods_io::base_mark(sim_app.entry);
        xyf_sim::log("menu: firmware mark: %s: note=%s", sim_app.catalog->items[sim_app.entry].id,
                     sim_app.base_note ? sim_app.base_note : "");
        return;
    }
#endif
    if (action == xyf::menu::Action::redraw) info_drawn();
    if (action == xyf::menu::Action::redraw && sim_app.note) // 193: a row refused while storage starts
        xyf_sim::log("menu: line: %s", sim_app.note);
    else if (action == xyf::menu::Action::redraw)
        xyf_sim::log("menu: screen %u row %u setting %u", uint32_t(sim_app.screen), sim_app.main_selected,
#if defined(XYF_SETTING_OPTIONS)
                     xyf::menu::settings_row(sim_app)); // #187: the setting (xyf_settings.hpp Row) or fact
#else
                     sim_app.settings_selected);
#endif
    else if (action != xyf::menu::Action::none)
        xyf_sim::log("menu: action %u (not simulated: no effect)", uint32_t(action));
}
#endif
// The page on screen gets the key (key_ui dispatch): the Mods page or the menu.
void dispatch(uint32_t key, uint32_t pressed) {
#if defined(XYF_SETTINGS)
    if (xy_forever::usb_service::uninstall_key(key, pressed != 0)) return;
#endif
#if defined(XYF_MODS_PAGE)
    using namespace xy_forever;
    // as key_ui (#187): m1 is STOP on the progress screen; the Mods page takes the keys as they come
    if (mods_io::converging()) {                                       // as key_ui: the progress screen has the keys
        const uint32_t stop = key == xyf::menu::key_track1 ? uint32_t(xyf::menu::key_stop) : key;
        const xyf::mods::Effect effect = mods_io::progress_key(stop, pressed != 0);
        xyf_sim::log("progress: key %u %s: %s", key, pressed ? "pressed" : "released", effect ? "acts" : "nothing");
        if (effect != xyf::mods::effect_none) log_progress();
        return;
    }
    if (sim_mods) {                                                    // as key_ui's on_key
        const xyf::mods::Effect effect = mods_io::key(key, pressed != 0);
        if (effect == xyf::mods::effect_leave) sim_mods = false;
        if (effect != xyf::mods::effect_none) log_page();
        return;
    }
    if (sim_menu) {
        const xyf::menu::Action action = xyf::menu::key(sim_app, key, pressed != 0);
        sim_line_key(); // #413: before the key's own line
        sim_act(action);
        return;
    }
#endif
    xyf_sim::log("key %u %s (the menu is not simulated: no effect)", key, pressed ? "pressed" : "released");
}
