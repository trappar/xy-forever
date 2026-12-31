// Part of key_ui.cpp and of the simulator's B menu (host/sim/key_ui.cpp), included in place: when a picture may be drawn.
// tests/native/present_test.cpp runs it over work of its own. The includer provides cycles_div1024(), dma_runs() (the
// last picture is still on its way to the display) and what runs and shows (key_ui_keys.ipp).
//
// The work goes first (docs/hardware/display.md, "What runs under a moving screen"). While something runs, all pictures
// together get a fiftieth of its time: each one is paid for with what it took, drawing, flushing and sending, and its
// share of the memory the transfer reads, and the next one waits until that is earned. So a dearer picture or a busier
// job gives fewer pictures by itself. And nothing in an operation ever waits for the display: a picture whose turn it is
// while the last one is still being sent is left out.
// "almost there" is the exception: its owner walks to the computer meanwhile and nobody waits for the setup beneath, so its
// pictures come at full pace and aren't paid for. It too never waits for the display.
bool picture_first() {
    return xy_forever::mods_io::page_waits() && !xy_forever::usb_menu::files_moving() && !measured_pace;
}
// The pace of the screen that moves by itself now (motion.hpp; still: none does). The one place it is set, and the rule
// is: a computer that sends or reads files comes first (usb_menu files_moving). A picture of dots then has 20 steps a
// second, a plan's progress or a held key's bar a step now and then. What else runs thins the pictures out by itself.
uint32_t moving_pace() {
    namespace motion = xyf::motion;
    const bool plan = xy_forever::mods_io::converging(), waits = xy_forever::mods_io::page_waits();
    uint32_t pace = motion::still;
    if (uninstall_runs() || (plan_covers() && !waits))
        pace =
            progress_way.on && xyf::clock::ms() - progress_way.since < motion::glide_ms ? motion::work : motion::rest;
    else if (app.hold || saver.on || xyf::ui::moves() || lesson_moves())
        pace = plan && !picture_first() ? motion::work : motion::full;
    if (measured_pace == 4) return motion::still;
    if (measured_pace == 5 && pace != motion::still) return motion::full;
    if (pace == motion::still || !xy_forever::usb_menu::files_moving()) return pace;
    return xyf::ui::moves() ? motion::dots : motion::transfer;
}
// Something runs that a picture must not hold up: a wait for A or a job's own work asked for it (job_frame), a plan,
// the uninstall, a computer's transfer, a job or a write window (the pass has no idle pause then). Not the storage check
// before the menu: B only waits for A's answer there.
volatile uint32_t wait_pass XYF_DATA = 0;
bool operation() {
    namespace U = xy_forever::usb_menu;
    if (measured_pace == 5 || checking_for) return false;
    return wait_pass || xy_forever::mods_io::converging() || uninstall_runs() || U::files_moving() || U::page_busy() ||
           U::menu_pause_us() != U::idle_pause_us;
}
uint32_t presented_at XYF_DATA = 0; // when the last picture was sent (cycles_div1024)
// In clock units times `share`: full, what is saved up at most (5 ms of pictures); owed, how far a changed screen (a key,
// the next step) may go into debt, which the moving ones then wait for.
const uint32_t share = 50, sending_units = 78; // 0.2 ms: 15 ms of the transfer's reads slow B's own by about 1 percent
const int32_t purse_full = 97656, purse_owed = -195312;
struct Purse {
    uint32_t at;
    int32_t credit;
};
Purse purse XYF_DATA = {0, purse_full};
void purse_earns() {
    const uint32_t t = cycles_div1024(), gone = t - purse.at, room = uint32_t(purse_full - purse.credit);
    purse.at = t;
    purse.credit = gone < room ? purse.credit + int32_t(gone) : purse_full;
}
// A picture took so long, and was sent or not (nothing new on it).
void picture_paid(uint32_t units, bool sent) {
    if (!operation() || picture_first()) return;
    purse_earns();
    purse.credit -= int32_t((units + (sent ? sending_units : 0u)) * share);
}
// The next picture of a moving screen is due. waits: B only waits just now, where a picture costs the work least; in
// the middle of B's own work it comes a step later, so that the next wait can take it.
bool frame_due(uint32_t pace, bool waits) {
    const uint32_t gone = cycles_div1024() - presented_at;
#if defined(XYF_DISPLAY_SYNC)
    if (pace == xyf::motion::full && !operation()) pace -= xyf::motion::lead; // drawn before the display's pause
#endif
    if (gone < pace || dma_runs()) return false;
    if (!operation() || picture_first()) return true;
    if (!waits && gone < pace + xyf::motion::work) return false;
    purse_earns();
    return purse.credit > 0;
}
// A picture of a screen that changed may go now; if not, it stays owed.
bool change_due() {
    if (!operation()) return true;
    if (dma_runs()) return false;
    purse_earns();
    return purse.credit > purse_owed;
}
