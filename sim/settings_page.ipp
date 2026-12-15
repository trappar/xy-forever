// The simulator drives the same Settings and content-pack readers as key_ui.
#if defined(XYF_SETTINGS)
void sim_settings_pass(bool& settings_logged) {
    using namespace xy_forever;
    const char* settings_line = 0;
    const bool settings_moved = usb_service::settings_view(sim_app, settings_line);   // as key_ui.cpp
    if (settings_line) xyf_sim::log("menu: line: %s", settings_line);
    const bool settings_first = !settings_logged && usb_service::settings_load();   // the record read: once
    if (settings_first || (settings_moved && settings_logged && xyf::menu::in_settings(sim_app.screen))) {
        const xyf::settings::Record& s = usb_service::settings();
        xyf_sim::log("settings: confirm=%u power_on=%u usb=%u saver=%u newer=%u; note=%s", s.confirm, s.power_on, s.usb,
                     s.saver, s.newer, sim_app.settings_note ? sim_app.settings_note : "");
        settings_logged = true;
    }
    // #292: the Content page once read (or changed): its rows, the line, the budget
    using xyf::menu::Screen;
    // #187: home's content value ("-": blank, the packs not read) when it changes
    static uint32_t home_packs = ~0u;
    uint32_t packs_on = 0;
    for (uint32_t i = 0; sim_app.pack_ready && sim_app.pack_flags && i != sim_app.pack_count; ++i)
        packs_on += sim_app.pack_flags[i] & xyf::menu::pf_on ? 1u : 0u;
    const uint32_t home = sim_app.pack_ready && sim_app.pack_flags ? packs_on : 0xffffu;
    if (sim_app.screen == Screen::main && home != home_packs) {
        home_packs = home;
        if (home == 0xffffu) xyf_sim::log("menu: home content: -");
        else xyf_sim::log("menu: home content: %u on", home);
    }
    static Screen pack_screen = Screen::main;       // the list or a pack's page: logged again when it turns
    const bool on_packs = sim_app.screen == Screen::content || sim_app.screen == Screen::pack;
    const bool turned = on_packs && sim_app.screen != pack_screen;
    pack_screen = sim_app.screen;
    static bool pack_reading = false; // the page says "reading" (no rows): logged as it starts to
    if (on_packs && !sim_app.pack_ready && !pack_reading) xyf_sim::log("pack page: reading");
    pack_reading = on_packs && !sim_app.pack_ready;
    if ((settings_moved || turned) && on_packs && sim_app.pack_ready) {
        if (sim_app.pack_result) xyf_sim::log("pack result: %s", sim_app.pack_result);
        for (uint32_t i = 0; i < sim_app.pack_count; ++i)
            xyf_sim::log("pack row: %s | %u | %s | %s | %s | %s", sim_app.pack_names[i],
                         unsigned(sim_app.pack_flags[i]), i == sim_app.pack_selected ? sim_app.pack_facts[0] : "",
                         i == sim_app.pack_selected ? sim_app.pack_facts[1] : "",
                         i == sim_app.pack_selected ? sim_app.pack_facts[2] : "",
                         i == sim_app.pack_selected ? sim_app.pack_facts[3] : "");
        xyf_sim::log("pack page: %u rows, %s, %s", sim_app.pack_count, sim_app.disk_text ? sim_app.disk_text : "",
                     sim_app.screen == Screen::pack ? "a pack's page" : "the list");
    }
}
#endif
