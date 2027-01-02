// Part of key_ui.cpp and of the simulator's B menu (host/sim/key_ui.cpp): the menu's keys, the screen's facts and whether the
// menu opens, with no hardware. Each includes it in place (in its anonymous namespace) and provides the hardware:
//  - poll_keys(): the key link's poll, which calls on_key for each key that came (the device: the stock PSoC poll; the
//    simulator: the PSoC frames and keys its control queued);
//  - present(picture), show(screen, status): a frame (the device: the display; the simulator: its log of what the frame
//    shows), moves when only what moves by itself does; each sets
//    presenting while it runs and presented_at when it sent the frame;
//  - in_interrupt(): B runs an interrupt handler now; pass_pause(plan): the end of a menu pass (key_ui_menu.ipp);
//  - result (key_ui.hpp), ms_since (on xyf::clock), byte (a device address's byte, XYF_PTR).
// XYF_SIM_LOG / XYF_SIM_ONLY (hw.hpp): the simulator's log, which its tests read; nothing on the device.
const uint32_t role_byte = 0x8807cac4u; // 0 = storage processor a, 1 = b
const uint32_t snapshot = 0x8807ce7eu; // key status reply (request 0x41)
const uint32_t play_key = 51;

// Callback state (written from the stock poll, in this thread).
volatile uint32_t play_released XYF_DATA = 0;
volatile uint32_t dirty XYF_DATA = 0;
#if defined(XYF_FRAME_LOG)
// The measuring build shows a moving screen on request, by injected keys no real key has (docs/operating/paces.md): 1
// "almost there", again: its next picture (frame.hpp Picture, the ones that move), 2 "checking storage", 3 the saver after measured_saver_ms idle. How they all move: 4 not at all, 5 at
// full pace whatever runs. 0: the menu again, moving as in the product. The signal test build takes the same keys for
// its own test (key_ui_signal.ipp).
volatile uint32_t measured XYF_DATA = 0, measured_pace XYF_DATA = 0, measured_picture XYF_DATA = 0;
const uint32_t measure_keys = 6, measured_saver_ms = 3000;
#if defined(XYF_SIGNAL_PROBE)
void signal_start(uint32_t key);
#endif
void measure_key(uint32_t key) {
    dirty = 1;
#if defined(XYF_SIGNAL_PROBE)
    signal_start(key);
#else
    if (key == 1)
        measured_picture = measured != 1                                  ? xyf::ui::picture_usb :
                           measured_picture + 1 != xyf::ui::picture_wrong ? measured_picture + 1 :
                                                                            xyf::ui::picture_packs;
    if (key < 4) measured = key;
    if (key > 3 || !key) measured_pace = key;
    frames.draw_min = frames.draw_max = frames.transfer_min = frames.transfer_max = 0; // their times from here on
    frames.present_min = frames.present_max = frames.wait_max = 0;
#endif
}
#else
const uint32_t measured = 0, measured_pace = 0, measured_saver_ms = 0;
#endif
uint32_t packs_from XYF_DATA = 0; // since when home waits for the packs (0: it does not)
volatile uint32_t redraw_owed XYF_DATA = 0; // a wait drew for a key (job_frame)
volatile uint32_t link_ms XYF_DATA = 0;
volatile uint32_t last_key_ms XYF_DATA = 0;
// XY Forever menu (menu.hpp): keys go to the state machine; the loop runs
// the action it returns.
xyf::menu::State app XYF_BOOT_ZERO = {};
volatile uint32_t app_action XYF_DATA = 0;
// The tutorial over the menu's pages (tutorial.hpp). While it shows, app gets no key: whatever is pressed ends in lesson.
static_assert(sizeof(xyf::tutorial::Practice) <= XYF_TUTORIAL_END - XYF_TUTORIAL_BEGIN, "the practice tables' room");
xyf::tutorial::State lesson XYF_BOOT_ZERO = {};
xyf::key_repeat::Held held XYF_DATA = {xyf::key_repeat::none, 0};
bool lesson_shown() { return xyf::tutorial::shown(lesson); }
bool tutorial_visible();
// A plan has the screen and the keys: any but a firmware's import a computer asked for, which runs under the tutorial.
bool plan_covers() {
    return xy_forever::mods_io::converging() && !(lesson_shown() && xy_forever::mods_io::importing());
}
// Home after the tutorial, however that ended: a press that boots counts only once Home was on the display for a while, as an
// answer to the USB question does (settings.hpp Gate; menu_drawn, read_keys). The Bluetooth question opens by itself: there
// every press does (dispatch).
xyf::settings::Gate home_gate XYF_DATA = {xyf::settings::idle, 0};
bool home_waits() { return home_gate.state >= xyf::settings::unseen; }
void lesson_changed() {
    if (!lesson_shown()) {
        xyf::settings::gate_open(home_gate);
        held.key = xyf::key_repeat::none; // a - / + still held repeats nothing on Home
    }
    dirty = 1;
    XYF_SIM_LOG("tutorial: stage %u step %u%s", lesson.stage, lesson.step, lesson.linked ? "" : ", no page");
}
// m4 starts the firmware the menu last showed when it is pressed, or nothing: the startup firmware the last frame of Home,
// Firmware or Review showed, and the one it was at the last m4 (id hashes, 0 none). action_step compares, right before the start.
uint32_t firmware_drawn XYF_DATA = 0, firmware_asked XYF_DATA = 0;
void lesson_start(bool offered) {
    if (lesson_shown()) return; // (the website was first)
    lesson.practice = XYF_PTR(xyf::tutorial::Practice*, XYF_TUTORIAL_BEGIN);
    xyf::tutorial::open(lesson, offered);
    // The install page that followed the setup asks in a moment, and so does a page that looked: no address until then.
    const uint32_t now = ms_since(result.start_cycles);
    if (!lesson.linked && ((offered && xy_forever::usb_menu::host_greeted()) || xyf::tutorial::page_comes(lesson, now)))
        xyf::tutorial::follow(lesson, now - xyf::tutorial::follow_ms + 3000);
    app.screen = xyf::menu::Screen::main; // what shows once it is over
    firmware_drawn = 0; // m4 starts nothing until Home shows a firmware again
    lesson_changed();
}
// The start that comes next was asked for over USB (host_starts, an injected m4).
bool start_hosted XYF_DATA = false;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
uint32_t keys_down[2] XYF_DATA = {}; // the real keys held now
#endif
uint32_t boot_waits XYF_DATA = 0; // a boot's action waiting for a save to be written
void menu_drawn() { // each menu frame (present)
    using xyf::menu::Screen;
    xyf::settings::gate_sent(home_gate, xyf::clock::ms());
    if (app.screen == Screen::main || app.screen == Screen::firmware || app.screen == Screen::changes
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
        || (app.screen == Screen::bluetooth && app.bluetooth.starts) // the start that waits for its answer
#endif
    )
        firmware_drawn = app.firmware ? xyf::state_write::id_hash(app.firmware->id) : 0u;
}
// (saver.hpp): the screen saver, on xyf::clock::ms() (wrap-safe across days of idle menu).
xyf::saver::State saver XYF_BOOT_ZERO = {};

// The USB mark, activity line and image line on screen (set by the frame's draw), and whether the menu loop has
// the screen (key_ui::host_view redraws only then). The image line counts only on the About page, the one that
// shows it: it redraws when the image's hash settles (image_label's pointer changes) while it is open.
volatile uint32_t usb_drawn XYF_DATA = 0;
const char* volatile usb_drawn_line XYF_DATA = 0;
const char* volatile image_drawn XYF_DATA = 0;
volatile uint32_t menu_screen XYF_DATA = 0;
volatile uint32_t trust_drawn XYF_DATA = 0; // the question on screen (present: once it is sent)
volatile uint32_t battery_drawn XYF_DATA = 0; // the battery's mark and warning on screen (battery.hpp view)
// The marks looked at: whether one came or went. marks_blink: one only turned hollow or filled, which needs no whole page.
bool marks_blink XYF_DATA = false;
// The tutorial's screens have no USB marks or activity line, and its page asks ten times a second.
bool marks_changed() {
    if (tutorial_visible()) {
        marks_blink = false;
        return false;
    }
    const uint32_t differ = xy_forever::usb_menu::host_marks() ^ usb_drawn;
    marks_blink = (differ & 12u) != 0;
    return (differ & 3u) != 0;
}
// The display does not show the question yet, or still does after its end: that picture goes at once, and again if its
// transfer did not start.
bool question_changed() {
    return xy_forever::usb_menu::trust_prompt() != (trust_drawn != 0) || xy_forever::usb_menu::question_unseen();
}
bool usb_view_changed() {
    if (question_changed()) return true;
    if (xyf::battery::view() != battery_drawn) return true;
    if (tutorial_visible()) return false;
    return marks_changed() || xy_forever::usb_menu::host_activity() != usb_drawn_line ||
           (xyf::menu::about_shown(app) && xy_forever::usb_menu::image_label() != image_drawn);
}
// the uninstall's progress screen (mods_view.hpp uninstall_progress) runs.
bool uninstall_runs() {
    uint32_t done, total, unit;
    return xy_forever::usb_menu::uninstall_progress(done, total, unit) != 0;
}
bool bluetooth_installs() {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    return xyf::menu::bluetooth_runs(app);
#else
    return false;
#endif
}
// the screen a frame shows (screen.hpp): leaving, set when the menu leaves for a boot (only the starting screen
// from then on).
volatile uint32_t leaving XYF_DATA = 0;
// and USB refuses anything new from then on (usb_menu boot_claim)
void set_leaving(bool on) {
    leaving = on ? 1u : 0u;
    xy_forever::usb_menu::boot_claim(on);
}
// A start without a restart finds Home on the display, its values right. It stays until this version knows them too, so that
// they do not go and come back: kept_step (key_ui_menu.ipp), or a key, or something a computer does.
volatile uint32_t home_kept XYF_DATA = 0;
void show_home() {
    if (home_kept) dirty = 1;
    home_kept = 0;
}
// The facts of the menu's screen (screen.hpp); the includer adds its own (the crash screen, the starting screen, the
// USB service's).
xyf::screen::Facts screen_facts() {
    xyf::screen::Facts f = {};
    f.leaving = leaving != 0;
    f.ask = xy_forever::usb_menu::trust_prompt();
    f.uninstall = xy_forever::usb_menu::uninstall_message() != 0;
    f.saver = saver.on != 0;
    f.waiting = xy_forever::mods_io::page_waits() || measured == 1;
    f.checking = measured == 2;
    f.converging = plan_covers() || xy_forever::xyf_boot::converge_due(); // (due: menu_begin starts it)
    f.progress = xy_forever::mods_io::progress_shown();
    f.tutorial = lesson_shown();
    f.kept = home_kept && !xy_forever::usb_menu::host_activity();
    return f;
}
// the storage check's screen (screen 5): how long it has shown (ms, from 1; 0: not shown)
volatile uint32_t checking_for XYF_DATA = 0;
// the starting screen (screen 2): what starts (the catalog entry the menu chose: boot_entry, else the default), and the
// startup firmware that stays when that is another one. "": not known yet, the logo alone (start_picture).
uint32_t boot_entry XYF_DATA = ~0u;
char starting_what[64] XYF_BOOT_ZERO = {}, starting_stays[48] XYF_BOOT_ZERO = {};
void starting_name() {
    const xyf::catalog::Catalog* c = xy_forever::xyf_boot::catalog();
    const uint32_t i = boot_entry != ~0u ? boot_entry : c ? c->default_index : ~0u;
    if (!c || i >= c->count) return;
    starting_stays[0] = 0;
    xyf::menu::firmware_name(starting_what, sizeof(starting_what), c->items[i]);
    const xyf::catalog::Item* const startup = boot_entry != ~0u ? xyf::menu::next_startup(app) : 0;
    if (startup && startup != &c->items[i]) xyf::menu::firmware_name(starting_stays, sizeof(starting_stays), *startup);
}
// a present is running (a wait inside it draws nothing).
volatile uint32_t presenting XYF_DATA = 0;
xyf::motion::Glide progress_way XYF_BOOT_ZERO = {}; // the progress screen's dot
void owe_picture() { dirty = 1; }
bool tutorial_visible() { return lesson_shown() && xyf::screen::kind(screen_facts()) == xyf::screen::tutorial; }
#include "key_ui_pace.ipp" // the pace of what moves, and when a picture may be drawn
// a frame of a screen that moves by itself is due (the saver's are the loop's: saver_step). waits: frame_due.
bool moving_frame_due(bool waits) {
    uint32_t pace = saver.on ? uint32_t(xyf::motion::still) : moving_pace();
    if (pace == xyf::motion::still && !saver.on && marks_blink) pace = xyf::motion::work;
    return pace != xyf::motion::still && frame_due(pace, waits);
}
// A lost link ends the menu only when nothing can answer: with USB on, B never resets itself; the
// live menu stays (its status line says so, commands that need A answer link) until a power cycle.
bool lost_ends_menu() { return xy_forever::xyf_boot::link_lost() && !xy_forever::usb_menu::home_usb(); }

void dispatch(uint32_t key, uint32_t pressed);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The Bluetooth line may be open: no picture of dots moves but the install's (bluetooth_frame). works_alone: and every key
// is dropped.
enum : uint32_t { works_asks = 1, works_alone };
volatile uint32_t bluetooth_works XYF_DATA = 0;
uint32_t bluetooth_since XYF_DATA = 0; // the install page's pulse begins
#endif
// Set while inject_key runs (the host's KEY command): an injected key never answers a confirm prompt.
volatile uint32_t key_injected XYF_DATA = 0;
// m2's hold on the Uninstall page ends with nothing done: something else has the keys, so its release would be missed.
void end_hold() {
    if (!app.hold) return;
    app.hold = false;
    dirty = 1;
    XYF_SIM_LOG("menu: hold ended");
}
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
xyf::emmc_status::Question emmc_question XYF_DATA = {};
#endif
void on_key(uint32_t key, uint32_t pressed) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (!key_injected && key < 64) {
        uint32_t& word = keys_down[key >> 5];
        word = pressed ? word | 1u << (key & 31) : word & ~(1u << (key & 31));
    }
    if (bluetooth_works == works_alone)
        return; // the chip is being written: every key is dropped, a held one's release too
#endif
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
    if (emmc_question.phase != xyf::emmc_status::idle) return emmc_question.key(key, pressed, key_injected != 0);
#endif
#if defined(XYF_FRAME_LOG)
    if (key_injected && key < measure_keys) return pressed ? measure_key(key) : void();
#endif
    Result& r = result;
    const uint32_t ms = ms_since(r.start_cycles);
    const uint32_t entry = (key & 0xffu) | ((pressed & 1u) << 8) | ((ms > 0xffffu ? 0xffffu : ms) << 16);
    if (r.events < max_events) r.event[r.events] = entry;
    ++r.events;
    r.last_event = entry;
    last_key_ms = ms;
    xy_forever::usb_menu::input_seen();
    xy_forever::knob_input::log_key(key, pressed != 0, key_injected != 0, ms); // the raw input log
    // SHIFT as it is held, whatever has the keys (a plan's progress screen, a question): the labels after it
    if (key == xyf::menu::key_shift && xyf::menu::key(app, key, pressed != 0) == xyf::menu::Action::redraw) dirty = 1;
    if (key == play_key) {
        if (!pressed) play_released = 1;
        // The held boot key's report must not select: a press counts once PLAY was
        // seen released, or if it arrives well after the link opened (the initial
        // state report reflects the held boot key).
        else if (!(play_released || ms > link_ms + 1000u)) return;
    }
    if (xyf::saver::input(saver, key, pressed != 0, xyf::clock::ms())) { // it woke the menu: nothing else
        XYF_SIM_ONLY(saver_key(key));
        dirty = 1;
        return;
    }
    if (xy_forever::usb_menu::confirm_key(key, pressed, key_injected != 0)) { // a prompt has the keys
        XYF_SIM_LOG("trust: key %u %s (%s)", key, pressed ? "pressed" : "released", key_injected ? "injected" : "real");
        end_hold();
        if (!pressed) xyf::key_repeat::event(held, key, false, ms); // a held - / + stops repeating
        return;
    }
    xyf::key_repeat::event(held, key, pressed != 0, ms);
    dispatch(key, pressed);
}

// A key to the screen shown: the progress screen or the menu (on_key, and the repeat of a held - / +).
#if defined(XYF_FRAME_LOG)
void dispatch_key(uint32_t key, uint32_t pressed);
void dispatch(uint32_t key, uint32_t pressed) { // a press that asks for a redraw or an action: its key latency
    dispatch_key(key, pressed);
    if (pressed && (dirty || app_action)) frame_log_mark(mark_key);
}
void dispatch_key(uint32_t key, uint32_t pressed) {
#else
void dispatch(uint32_t key, uint32_t pressed) {
#endif
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (bluetooth_works == works_alone) return; // (a turn of a knob)
#endif
    show_home();
    // The question over the page: a turn of a knob and a held key's repeat end here (on_key took the keys).
    if (xy_forever::usb_menu::confirm_key(key, 0, true)) return end_hold();
    if (xy_forever::usb_menu::uninstall_key(key, pressed != 0)) return end_hold();
    if (xy_forever::mods_io::page_waits()) { // the waiting screen: m4 alone acts
        end_hold();
        if (key != xyf::menu::key_track1 + 3 || !pressed) return;
        xy_forever::mods_io::page_wait_end("m4");
        dirty = 1;
        return;
    }
    // m1 stops the progress screen, as STOP.
    if (plan_covers()) { // the progress screen (STOP stops the running step)
        end_hold();
        const uint32_t stop = key == xyf::menu::key_track1 ? uint32_t(xyf::menu::key_stop) : key;
        const xyf::mods::Effect effect = xy_forever::mods_io::progress_key(stop, pressed != 0);
        XYF_SIM_LOG("progress: key %u %s: %s", key, pressed ? "pressed" : "released", effect ? "acts" : "nothing");
        if (effect != xyf::mods::effect_none) {
            XYF_SIM_ONLY(log_progress());
            dirty = 1;
        }
        return;
    }
    if (lesson_shown()) { // practice: nothing past here sees the key
        if (xyf::tutorial::key(lesson, key, pressed != 0)) lesson_changed();
        return;
    }
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    // A host's keys cannot open the install page, confirm on it or answer its question, only leave it. Where sending is off they can, and one
    // press holds the button to the end.
    if (home_waits() && app.screen == xyf::menu::Screen::bluetooth) return; // pressed before the question could be read
    const xyf::menu::Screen was = app.screen;
    bool refused = key_injected != 0;
#if defined(XYF_SIM) || (defined(XYF_BLE_SENDER) && defined(XYF_BLE_HOST_STARTS))
    if (refused && xyf::ble_sender::host_starts()) refused = false;
    XYF_SIM_ONLY(refused = refused || (key_injected && !xyf_sim::ble_sender()));
#endif
    if (key_injected && was == xyf::menu::Screen::bluetooth) {
        if (refused && (app.hold || app.bluetooth.offers || key != xyf::menu::key_track1)) return end_hold();
        if (key == xyf::menu::key_track1 + 1 && !pressed) return;
    }
#endif
    const xyf::menu::Action action = xyf::menu::key(app, key, pressed != 0);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (refused && action == xyf::menu::Action::bluetooth_check) {
        app.screen = was;
        return;
    }
#endif
    XYF_SIM_ONLY(log_key(action));
    if (home_waits() && xyf::menu::boots(action)) return; // too early: dropped
    // m4 on Home while a boot waits for a save: that one still goes, whatever firmware it is for. Not once the startup
    // firmware is another than at its m4, which takes it back: then this m4 is a new one.
    using xyf::menu::Action;
    const Action stay = Action::apply_stay;
    const bool boots = xyf::menu::boots(action),
               waits = boot_waits && boot_waits != uint32_t(stay) && app.screen == xyf::menu::Screen::main &&
                       (boot_waits == uint32_t(Action::boot_applied) || firmware_drawn == firmware_asked);
    if (action == xyf::menu::Action::redraw || action == xyf::menu::Action::pick_startup ||
        action == xyf::menu::Action::set_setting)
        dirty = 1; // a pick: shown at once; the loop takes it (take_picks)
    // one the loop has not run yet is never lost to a boot (a delete mark, an undo): press m4 again
    else if (action != xyf::menu::Action::none && !(boots && (app_action || (waits && action != stay)))) {
        app_action = uint32_t(action);
        firmware_asked = firmware_drawn;
        if (boots) start_hosted = key_injected != 0;
    }
}

// Knob turns (knob_input.hpp), not on the progress screen: each a turn_key with its knob (knob n turns column n on
// the redesigned pages; the others read any knob as - / +).
void turn_knobs(uint32_t now_ms) {
    const bool job = plan_covers() || xy_forever::mods_io::page_waits();
    const uint32_t frames = xy_forever::knob_input::result.frames;
    int32_t moves[4];
    xy_forever::knob_input::pass(now_ms, !job, moves);
    if (xy_forever::knob_input::result.frames != frames) xy_forever::usb_menu::input_seen();
    if (xy_forever::knob_input::result.frames != frames && // a turn is activity; one that wakes moves nothing
        xyf::saver::input(saver, xyf::saver::none, true, xyf::clock::ms())) {
        XYF_SIM_ONLY(saver_key(xyf::saver::none));
        dirty = 1;
        return;
    }
    for (uint32_t k = 0; k != 4; ++k) {
        if (moves[k]) last_key_ms = now_ms;
        const uint32_t step = xyf::menu::turn_key(k + 1, moves[k] > 0);
        for (int32_t i = moves[k] < 0 ? -moves[k] : moves[k]; i; --i) dispatch(step, 1);
    }
}

// The menu's key poll: the poll calls on_key for each key that came. Also from inside a long wait (job_frame);
// key_polling: a key's own handling runs (nothing polls or draws inside it); keys_at: the last poll.
volatile uint32_t key_polling XYF_DATA = 0;
uint32_t keys_at XYF_DATA = 0;
void read_keys() {
    namespace U = xy_forever::usb_menu;
    const bool question = U::question_waits(), home = home_waits(), runs = (question || home) && dma_runs(),
               settled = question && U::question_settled(runs),
               open = home && xyf::settings::gate_settled(home_gate, runs, xyf::clock::ms());
    key_polling = 1;
    poll_keys();
    key_polling = 0;
    if (settled) U::question_asks();
    if (open) xyf::settings::gate_ask(home_gate);
    keys_at = cycles_div1024();
    ++result.polls;
#if defined(XYF_FRAME_LOG)
    frame_log_mark(mark_input); // the gap between key polls
#endif
}

// The key status reply the bootloader left (0x8807ce7e, only 2-aligned: read bytewise, as a 32-bit load would fault).
void read_snapshot(Result& r) {
    r.frame_header =
        byte(snapshot) | byte(snapshot + 1) << 8 | byte(snapshot + 2) << 16 | uint32_t(byte(snapshot + 3)) << 24;
    for (uint32_t i = 0; i != 3; ++i)
        r.bitmap[i] = byte(snapshot + 4 + i * 4) | byte(snapshot + 5 + i * 4) << 8 | byte(snapshot + 6 + i * 4) << 16 |
                      uint32_t(byte(snapshot + 7 + i * 4)) << 24;
}

// Whether the menu is wanted: on B, with the key status reply, PLAY held (or the menu asked for). False: r.exit_reason
// says why not. The device then checks the stock code it calls (key_ui.cpp menu_opens).
bool menu_wanted(Result& r) {
    if (r.role != 1) {
        r.exit_reason = exit_role;
        return false;
    }
    if (byte(snapshot + 2) != 0x42 || byte(snapshot + 3) != 0x0a) {
        r.exit_reason = exit_snapshot;
        return false;
    }
    r.play_snapshot = (byte(snapshot + 4 + play_key / 8) >> (play_key % 8)) & 1u;
    // the host asked for the menu (CONTINUE mode 2/3) without PLAY.
    if (!r.play_snapshot && !xy_forever::usb_menu::menu_requested() && !xy_forever::xyf_boot::menu_forced() &&
        !xy_forever::usb_menu::home_active()) {
        r.exit_reason = exit_no_play;
        return false;
    }
    r.stages |= stage_play;
    return true;
}
