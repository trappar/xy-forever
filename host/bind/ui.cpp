// XY Forever's screens on the host (tests and previews; tests/ui_preview.py): the pages, the crash screen, the
// menu state machine driven by keys (target/ui/menu*.cpp), and the progress screen's model and view (ui/mods*.cpp,
// boot/mods_io.cpp).
// Framebuffers are writable buffers of ui_framebuffer_halfwords() uint16 values (array.array('H'), ...).
// C strings the device code keeps a pointer to are copied here first: they outlive the call.
#include <cstring>
#include <string>
#include <vector>
#include <nanobind/nanobind.h>
#include <nanobind/stl/vector.h>
#include "host/bind/glue.hpp"
#include "target/ui/battery.hpp"
#include "target/ui/crash_screen.hpp"
#include "target/ui/gfx.hpp"
#include "target/ui/frame.hpp"
#include "target/ui/pages.hpp"
#include "target/ui/menu_view.hpp"
#include "target/ui/mods_view.hpp"
#include "target/ui/step_times.hpp"
#include "target/ui/tutorial.hpp"
#include "target/ui/saver.hpp"
#include "target/records/settings.hpp"
#include "target/records/store.hpp"

namespace nb = nanobind;
using namespace xyf;
using xyf_glue::CStr;

namespace {

// A framebuffer argument, checked to hold a whole frame.
class Frame : public xyf_glue::Buffer {
public:
    explicit Frame(nb::handle h) : Buffer(h, true) {
        if (bytes() < gfx::framebuffer_halfwords * sizeof(uint16_t)) throw nb::value_error("framebuffer too small");
    }
    operator uint16_t*() const { return data<uint16_t>(); }
};

// A copy that outlives the call (null stays null; "" too unless keep_empty is false: then null).
const char* kept(std::string& store, const char* s, bool keep_empty = true) {
    if (!s || (!keep_empty && !*s)) return nullptr;
    store = s;
    return store.c_str();
}

// The chrome every page draws with (pages.hpp): the version, the USB mark, the activity line, the image.
ui::Chrome bridge_chrome = {"v0.1.0", false, nullptr, false, "image f458e3cc", false, false, 0, nullptr, false, false};
char bridge_version[32];
char bridge_activity[64];

// The menu flow (ui_flow).
catalog::Catalog cat;
menu::State flow_state;
std::string flow_note;

// The progress screen.
mods::Progress run;
mods::Frame frame;
mods::Way way;
std::string progress_title;

const unsigned at_rest = ~0u; // as the page is drawn, before its light moves
void bind_screens(nb::module_ m) {
    m.def(
        "ui_chrome",
        [](CStr version, unsigned usb, CStr activity, bool alarm) {
            unsigned i = 0;
            for (; version.p && version.p[i] && i + 1 < sizeof(bridge_version); ++i) bridge_version[i] = version.p[i];
            bridge_version[i] = 0;
            for (i = 0; activity.p && activity.p[i] && i + 1 < sizeof(bridge_activity); ++i)
                bridge_activity[i] = activity.p[i];
            bridge_activity[i] = 0;
            bridge_chrome.version = bridge_version;
            bridge_chrome.usb = (usb & 1u) != 0;
            bridge_chrome.mtp = (usb & 2u) != 0;   // bit 1 MTP
            bridge_chrome.hollow = (usb & 4u) != 0;
            bridge_chrome.mtp_hollow = (usb & 8u) != 0;
            bridge_chrome.activity = bridge_activity[0] ? bridge_activity : nullptr;
            bridge_chrome.alarm = alarm;
        },
        nb::arg("version"), nb::arg("usb"), nb::arg("activity"), nb::arg("alarm") = false);
    // the battery mark (percent < 0: not known; ma: into the battery) and whether the OP-XY powers the computer
    m.def(
        "ui_battery",
        [](int percent, bool supplies, int ma) {
            battery::State s = {};
            s.percent = percent < 0 ? 0 : uint32_t(percent);
            s.current_ma = ma;
            s.supplies = supplies;
            bridge_chrome.battery = percent < 0 ? 0 : battery::mark(s);
            bridge_chrome.power = supplies ? battery::warning_text : nullptr;
        },
        nb::arg("percent"), nb::arg("supplies"), nb::arg("ma") = 0);
    m.def("ui_render_logo", [](nb::handle fb, int x, int y) {
        Frame f(fb);
        gfx::clear(f, gfx::black);
        gfx::logo(f, x, y, gfx::accent, gfx::white);
    });
    m.def("ui_framebuffer_halfwords", [] { return unsigned(gfx::framebuffer_halfwords); });
    m.def("ui_plain", [](CStr s) { // a line as the screen shows it
        char out[128];
        return nb::bytes(ui::plain(out, sizeof(out), s));
    });
    // the texts the frame cut to fit since the last call (the previews' fit check)
    m.def("ui_width", [](CStr s) { // the bottom line's width in the body face (note_width: what fits there)
        char out[128];
        ui::plain(out, sizeof(out), s.p);
        return ui::font::width(out, ui::font::body);
    });
    m.def("ui_touches", [] { // the texts and shapes that touch another one since the last call
        const unsigned n = ui::font::touches;
        ui::font::touches = 0;
        return n;
    });
    m.def("ui_cuts", [] {
        const unsigned n = ui::font::cuts;
        ui::font::cuts = 0;
        return n;
    });
    m.def("ui_small", [] { // the lines too long for the body face since the last call
        const unsigned n = ui::font::small_lines;
        ui::font::small_lines = 0;
        return n;
    });
    // The font and the shapes unpacked again for the next picture, `lost` bytes of each missing.
    m.def("ui_assets_again", [](unsigned lost) { ui::assets_again(lost); });
    // B's crash screen (target/ui/key_ui_crash.ipp) for a recorded SEQSTAT, RETX and RETS, and B's where word,
    // in the frame.
    m.def("ui_render_crash", [](nb::handle fb, unsigned seqstat, unsigned retx, unsigned rets, unsigned where) {
        static crash::Text text;
        const crash::Record record = {1, seqstat, retx, rets};
        crash::describe(record, where, text);
        const ui::Chrome still = {
            bridge_chrome.version, false, nullptr, false, bridge_chrome.image, false, false, 0, nullptr, false, false};
        crash::draw(Frame(fb), text, "Turn the OP-XY off and on.", &still);
    });
    // the full-screen states in the frame (key_ui draw_screen): starting, the question band, a message.
    m.def(
        "ui_render_starting", [](nb::handle fb, CStr what, CStr stays) { ui::draw_starting(Frame(fb), what, stays); },
        nb::arg(), nb::arg(), nb::arg("stays") = "");
    // the screens with a moving picture, at ms (key_ui draw_screen); ui_light: from what fb holds, the dot columns it drew.
    m.def("ui_render_checking", [](nb::handle fb, unsigned ms) {
        ui::draw_checking(Frame(fb));
        if (ms != at_rest) ui::light(Frame(fb), ms);
    });
    m.def("ui_render_waiting", [](nb::handle fb, unsigned ms) {
        ui::draw_waiting(Frame(fb), &bridge_chrome);
        if (ms != at_rest) ui::light(Frame(fb), ms);
    });
    m.def("ui_render_empty", [](nb::handle fb, unsigned picture, bool boxed, unsigned ms) {
        ui::page_start(Frame(fb));
        ui::empty_page(Frame(fb), ui::Picture(picture), "", 0, 0, boxed);
        if (ms != at_rest) ui::light(Frame(fb), ms);
    });
    m.def("ui_host_marks", [](nb::handle fb, unsigned hollow) {
        const gfx::Span span = ui::host_marks(Frame(fb), hollow & 1u, hollow & 2u);
        return nb::make_tuple(span.from, span.to);
    });
    m.def("ui_light", [](nb::handle fb, unsigned ms) {
        const gfx::Span s = ui::light(Frame(fb), ms);
        return uint64_t(s.dots[1]) << 32 | s.dots[0];
    });
    m.def("ui_moves", [] { return ui::moves(); });
    // the hold's bar, over what is there
    m.def("ui_hold", [](nb::handle fb, unsigned held, bool fresh) {
        static ui::Hold h;
        if (fresh) h.on = 0;
        const gfx::Span s = ui::hold_bar(Frame(fb), "uninstall XY Forever? keep holding", held, menu::hold_ms, h);
        return nb::make_tuple(s.from, s.to);
    });
    m.def("ui_render_ask", [](nb::handle fb, unsigned ms) {
        namespace st = xyf::settings;
        ui::draw_message(Frame(fb), "USB", ui::picture_ask, st::ask_title, st::ask_line, 0, &bridge_chrome, st::ask_no,
                         st::ask_yes);
        if (ms != at_rest) ui::light(Frame(fb), ms);
    });
    m.def("ui_render_fault", [](nb::handle fb, CStr why, CStr next) {
        ui::draw_message(Frame(fb), "XY Forever", ui::picture_wrong, "can't start", why, next, 0, 0);
    });
    // an uninstall's end (key_ui draw_screen): what is so, why, what to do next
    m.def("ui_render_end", [](nb::handle fb, CStr title, CStr why, CStr next) {
        ui::draw_message(Frame(fb), "uninstall", ui::picture_wrong, title, why, next, &bridge_chrome, "back");
    });
    m.def("ui_render_text", [](nb::handle fb, int x, int y, CStr s, int scale) {
        Frame f(fb);
        gfx::clear(f, gfx::black);
        gfx::text(f, x, y, s, gfx::white, scale);
    });
    // the screen saver's frame after `frames` frames from its start (key_ui draw_screen); its box (warns: with the power warning under the mark).
    // its place is in half pixels. then: more frames after that one, each drawn as key_ui does (only the mark's old and new boxes), the last
    // frame's touched columns returned too.
    m.def(
        "ui_render_saver",
        [](nb::handle fb, unsigned frames, unsigned then, bool warns) {
            saver::State s;
            saver::Drawn drawn = {};
            saver::start(s, 0);
            saver::warn(s, warns);
            saver::pass(s, 60000, 60000, false, 0);
            for (unsigned i = 0; i != frames; ++i) saver::pass(s, 60000, 60000, false, 1);
            gfx::Span span = saver::draw(Frame(fb), s, drawn);
            for (unsigned i = 0; i != then; ++i) {
                saver::pass(s, 60000, 60000, false, 1);
                span = saver::draw(Frame(fb), s, drawn);
            }
            return nb::make_tuple(int(s.x), int(s.y), saver::box_w(s), saver::box_h(s),
                                  unsigned(saver::colors[s.color]), span.from, span.to);
        },
        nb::arg("fb"), nb::arg("frames"), nb::arg("then"), nb::arg("warns") = false);
    m.def("ui_scale", [](uint32_t a, uint32_t b, uint32_t c) { return ui::scale(a, b, c); });
}

nb::object text_or_empty(const char* s);

void bind_flow(nb::module_ m) {
    // library: 1 the sample library, 0 none read yet.
    m.def("flow_start", [](unsigned library) {
        std::memset(&cat, 0, sizeof(cat));
        cat.count = 4;
        cat.default_index = 1;
        const char* ids[] = {"granular", "opxy-121", "opxy-125", "noimage"};
        const char* names[] = {"open-xy: granular", "OP-XY 1.2.1", "OP-XY 1.2.5", "My test build"};
        const uint8_t kinds[] = {2, 1, 1, 3}, flags[] = {7 | 32, 1, 1, 0}; // granular: a mod set (not a base)
        for (unsigned i = 0; i != 4; ++i) {
            std::strcpy(cat.items[i].id, ids[i]);
            std::strcpy(cat.items[i].name, names[i]);
            cat.items[i].kind = kinds[i];
            cat.items[i].flags = flags[i];
        }
        cat.items[1].image_kib = cat.items[2].image_kib = 2318;
        menu::start(flow_state, library ? &cat : 0);
    });
    // The public site's sample library, in Firmware page order. Every entry can boot on its own.
    m.def("flow_example_library", [] {
        cat = {4,
               0,
               {
                   {"opxy-121", "OP-XY", "1.2.1", store::kind_official, catalog::flag_usable, 0},
                   {"opxy-126", "OP-XY", "1.2.6", store::kind_official, catalog::flag_usable, 0},
                   {"open-xy", "Open-XY", "0.0.8", store::kind_open_xy, catalog::flag_usable, 0},
                   {"custom", "Custom firmware", "", store::kind_custom, catalog::flag_usable, 0},
               }};
        menu::start(flow_state, &cat);
    });
    m.def("flow_key", [](unsigned key) {
        const unsigned a = unsigned(menu::key(flow_state, key, true));
        menu::key(flow_state, key, false);
        return a;
    });
    m.def("flow_hold",
          [](unsigned key, unsigned pressed) { return unsigned(menu::key(flow_state, key, pressed != 0)); });
    // the Settings page's line, as key_ui sets it.
    m.def("flow_settings", [](CStr note) { flow_state.settings_note = kept(flow_note, note, false); });
    // the settings.txt settings' values (usb_menu settings_view): Menu at power-on, USB mode, a newer record;
    // Ask before USB control and Screen saver follow from them (each of their values drawn across the calls).
    m.def("flow_settings_rows", [](unsigned power_on, unsigned usb, unsigned newer) {
        flow_state.setting_value[settings::row_power_on] = uint8_t(power_on);
        flow_state.setting_value[settings::row_usb] = uint8_t(usb);
        flow_state.setting_value[settings::row_confirm] = uint8_t(usb & 1);           // on / off
        flow_state.setting_value[settings::row_saver] = uint8_t((power_on * 2 + usb) % settings::saver_modes);
        if (newer) flow_state.settings_note = settings::note_newer;
    });
    // Settings' selected row (settings::Row), the settings picked (bits)
    // and the selected one's value.
    m.def("flow_setting", [] {
        const uint32_t row = flow_state.settings_selected;
        return nb::make_tuple(unsigned(row), unsigned(flow_state.settings_picked),
                              unsigned(menu::setting_value(flow_state, row)));
    });
    m.def("flow_storage", [](unsigned view) { flow_state.storage = view; });      // xyf::menu::StorageView
    m.def("flow_packs_wait", [](bool wait) { flow_state.packs_wait = wait; }); // storage is there, the packs unread
    static std::string passing_text; // flow_passing's: that status line is only for information
    m.def("flow_passing", [](CStr line) { passing_text = line.p; });
    m.def("flow_draw", [](nb::handle fb, CStr status) {
        flow_state.passing = !passing_text.empty() && passing_text == status.p ? status.p : nullptr;
        menu::draw(Frame(fb), flow_state, status, &bridge_chrome);
        flow_state.passing = nullptr;
    });
    // no startup firmware chosen, with a setup saved; the catalog's first n entries only; the disk refusal; the lines a
    // key's save or refusal leaves on Review, Mods and Sound packs (as menu_state and the pages set them).
    m.def("flow_unchosen", [] {
        flow_state.firmware = nullptr;
        flow_state.unchosen = true;
        flow_state.continue_label = "choose a firmware";
    });
    m.def("flow_undo_offer", [](bool offer) { flow_state.undo_offer = offer; });
    m.def("flow_line", [](bool runs) { flow_state.line_runs = runs; }); // the status line is a running job's
    m.def("flow_note", [] { return text_or_empty(menu::page_note(flow_state)); });
    m.def("flow_said", [](CStr status) { // what the status box says
        char room[open_xy::problem_bytes];
        return text_or_empty(menu::status_line(flow_state, status, &bridge_chrome, room));
    });
    // a library: (id, name, version, kind, flags, KiB) each; the default (~0: none)
    m.def("flow_library", [](nb::list rows, unsigned startup) {
        std::memset(&cat, 0, sizeof(cat));
        for (nb::handle h : rows) {
            const nb::tuple r = nb::cast<nb::tuple>(h);
            catalog::Item& item = cat.items[cat.count++];
            std::strncpy(item.id, nb::cast<nb::bytes>(r[0]).c_str(), sizeof(item.id) - 1);
            std::strncpy(item.name, nb::cast<nb::bytes>(r[1]).c_str(), sizeof(item.name) - 1);
            std::strncpy(item.version, nb::cast<nb::bytes>(r[2]).c_str(), sizeof(item.version) - 1);
            item.kind = uint8_t(nb::cast<unsigned>(r[3]));
            item.flags = uint8_t(nb::cast<unsigned>(r[4]));
            item.image_kib = uint16_t(nb::cast<unsigned>(r[5]));
        }
        cat.default_index = startup;
        menu::start(flow_state, &cat);
    });
    m.def("flow_marks", [](unsigned marks) { flow_state.home_marks = marks; });
    m.def("flow_library_count", [](unsigned n) { cat.count = n; });
    m.def("flow_refusal", [](CStr why) {
        static std::string text;
        flow_state.refusal_disk = kept(text, why, false);
        flow_state.disk_short = flow_state.refusal_disk != nullptr;
    });
    m.def("flow_changes_note", [](CStr note) {
        static std::string text;
        flow_state.changes_note = kept(text, note, false);
    });
    m.def("flow_mods_note", [](CStr note) {
        static std::string text;
        flow_state.mods_note = kept(text, note, false);
    });
    m.def("flow_pack_result", [](CStr result) {
        static std::string text;
        flow_state.pack_result = kept(text, result, false);
    });
    // home's values as menu_state sets them: the base's name, a bit per menu::MainItem the next boot
    // changes.
    m.def("flow_home", [](CStr firmware, unsigned marks) {
        static xyf::catalog::Item item; // the name, then the version after its last space ("" : the default's)
        const char* f = firmware;
        std::string text(f ? f : "");
        const size_t space = text.rfind(' ');
        const std::string name = space == std::string::npos ? text : text.substr(0, space),
                          version = space == std::string::npos ? "" : text.substr(space + 1);
        item = {};
        name.copy(item.name, sizeof(item.name) - 1);
        version.copy(item.version, sizeof(item.version) - 1);
        item.kind = name == "Open-XY" ? store::kind_open_xy : store::kind_official;
        item.flags = catalog::flag_usable | (name == "Open-XY" ? catalog::flag_loader : 0);
        flow_state.firmware = text.empty() ? nullptr : &item;
        flow_state.home_marks = marks;
    });
    // knob `knob` turned `rows` rows (< 0: back), as key_ui sends it; the last answer.
    m.def("flow_turn", [](unsigned knob, int rows) {
        unsigned a = 0;
        for (int i = rows < 0 ? -rows : rows; i; --i)
            a = unsigned(menu::key(flow_state, menu::turn_key(knob, rows > 0), true));
        return a;
    });
    // the Bluetooth chip: its version (0 none, 1, 2), the version of an unfinished install, which files are there (bits)
    m.def(
        "flow_bluetooth",
        [](unsigned now, unsigned unfinished, unsigned have, bool asks) {
            using App = menu::Bluetooth::App;
            menu::Bluetooth& b = flow_state.bluetooth;
            b.now = App(now);
            b.unfinished = App(unfinished);
            b.answered = now != 0;
            for (unsigned i = 0; i != 3; ++i) b.have[i] = have >> i & 1;
            b.asks = asks;
        },
        nb::arg(), nb::arg(), nb::arg(), nb::arg() = false);
    // the install page: its phase (menu.hpp Bluetooth::Phase), the power (0 not read, 1 too low, 2 enough), USB power
    m.def("flow_bluetooth_page",
          [](unsigned phase, unsigned power, bool cable, unsigned percent, CStr title, CStr line) {
              static std::string texts[2];
              menu::Bluetooth& b = flow_state.bluetooth;
              b.phase = menu::Bluetooth::Phase(phase);
              b.powered = power == 2;
              b.low = power == 1;
              b.cable = cable;
              b.bar = uint16_t((percent * ui::hold_full + 99) / 100);
              b.title = kept(texts[0], title, false);
              b.line = kept(texts[1], line, false);
          });
    m.def("flow_bluetooth_asks", [](CStr by, unsigned starts) { // the question after a firmware was added
        menu::Bluetooth& b = flow_state.bluetooth;
        uint32_t i = 0;
        for (; by.p[i] && i + 1 != sizeof(b.by); ++i) b.by[i] = by.p[i];
        b.by[i] = 0;
        return unsigned(menu::bluetooth_offer(flow_state, menu::Bluetooth::App::v102, menu::Bluetooth::Start(starts)));
    });
    m.def("flow_bluetooth_state", [] {
        const menu::Bluetooth& b = flow_state.bluetooth;
        return nb::make_tuple(unsigned(b.target), unsigned(b.selected), b.uninstalls);
    });
    // The install's bar at `bar` drawn over fb's last one, as the next picture does: the columns drawn, and whether the
    // page is then as one drawn new.
    static ui::Hold held_bar;
    m.def("flow_bar_full", [] { return unsigned(ui::hold_full); });
    m.def("flow_bar_columns", [](nb::handle to, unsigned bar) {
        uint16_t* const fb = Frame(to);
        flow_state.bluetooth.bar = uint16_t(bar);
        const gfx::Span span = menu::draw_hold(fb, flow_state, held_bar);
        return span.to < span.from ? 0 : span.to - span.from + 1;
    });
    m.def("flow_bar_same", [](nb::handle to, unsigned bar) {
        uint16_t* const fb = Frame(to);
        if (!bar) held_bar.on = 0;
        flow_state.bluetooth.bar = uint16_t(bar);
        menu::draw_hold(fb, flow_state, held_bar);
        static uint16_t fresh[gfx::framebuffer_halfwords];
        for (uint32_t i = 0; i != gfx::framebuffer_halfwords; ++i) fresh[i] = fb[i];
        ui::Hold none = {};
        menu::draw_hold(fresh, flow_state, none);
        for (uint32_t i = 0; i != gfx::framebuffer_halfwords; ++i)
            if (fresh[i] != fb[i]) return false;
        return true;
    });
    m.def("flow_device", [] { return unsigned(flow_state.device_selected); });
    m.def("flow_base", [] { return unsigned(flow_state.base_selected); });
    m.def("flow_held", [](unsigned ms) { flow_state.hold_for = ms; }); // a held button's time, for a picture
    m.def("flow_selected", [] { return unsigned(flow_state.main_selected); });
    m.def("flow_screen", [] { return unsigned(flow_state.screen); });
    // the Sound packs page as usb_menu_pack_list.cpp leaves it: rows (name, flags: menu::PackFlag, KiB: 0 not
    // known), the disk figure and the line; then what the keys asked (pack_op) and
    // the selection.
    m.def("flow_packs", [](nb::list rows, CStr disk, CStr note) {
        static std::string names[menu::max_packs], disk_text, note_text;
        static const char* name_ptrs[menu::max_packs];
        static uint32_t kib[menu::max_packs];
        static uint8_t flags[menu::max_packs];
        const unsigned count = unsigned(nb::len(rows)) < menu::max_packs ? unsigned(nb::len(rows)) : menu::max_packs;
        for (unsigned i = 0; i != count; ++i) {
            nb::tuple row = nb::cast<nb::tuple>(rows[i]);
            names[i] = nb::cast<nb::bytes>(row[0]).c_str();
            name_ptrs[i] = names[i].c_str();
            flags[i] = uint8_t(nb::cast<unsigned>(row[1]));
            kib[i] = nb::cast<unsigned>(row[2]);
        }
        disk_text = disk;
        note_text = note;
        flow_state.pack_names = name_ptrs;
        flow_state.pack_flags = flags;
        flow_state.pack_kib = kib;
        flow_state.pack_count = count;
        flow_state.disk_text = disk_text.c_str();
        flow_state.pack_note = note_text.empty() ? nullptr : note_text.c_str();
        flow_state.pack_ready = true;
        flow_state.pack_failed = note_text.rfind("Can't read", 0) == 0; // as content_scan leaves it
        flow_state.pack_reload = false;
        flow_state.disk_short = false;
    });
    m.def("flow_packs_more", [](bool more) { flow_state.pack_more = more; }); // packs past the last row
    m.def("flow_pack_state", [] {
        return nb::make_tuple(unsigned(flow_state.pack_selected), unsigned(flow_state.pack_op), bool(flow_state.hold),
                              text_or_empty(flow_state.pack_result));
    });
    // the Mods page as usb_menu_open_xy.cpp leaves it once read: settings.json's text, the files (name without .xymod,
    // bytes), the two status files' texts. Then the selection,
    // the mods that are on, whether a turn waits for its save, and the line (why one can't be turned on).
    m.def(
        "flow_mods",
        [](nb::bytes settings, nb::list files, nb::bytes audio, nb::bytes gui, uint32_t held) {
            namespace ox = xyf::open_xy;
            static ox::Table table;
            ox::clear(table);
            ox::read_settings(table, settings.c_str(), uint32_t(settings.size()));
            uint32_t i = 0;
            for (nb::handle h : files) {
                ++i;
                const nb::tuple f = nb::cast<nb::tuple>(h);
                const nb::bytes id = nb::cast<nb::bytes>(f[0]), data = nb::cast<nb::bytes>(f[1]);
                const std::string name = std::string(id.c_str(), id.size()) + ".xymod";
                if (!ox::list_file(table, name.c_str(), uint32_t(name.size()), uint32_t(data.size()))) continue;
                uint32_t at = 0, bytes = 0;
                ox::Row& r = table.rows[ox::row_of(table, id.c_str(), uint32_t(id.size()), false)];
                if (!ox::head(r, reinterpret_cast<const uint8_t*>(data.c_str()), uint32_t(data.size()), at, bytes))
                    ox::unread(r);
                r.print = ox::print_of(i, r.size, 0, 0);
            }
            ox::list_end(table);
            ox::read_status(table, 0, audio.c_str(), uint32_t(audio.size()));
            ox::read_status(table, 1, gui.c_str(), uint32_t(gui.size()));
            ox::status_end(table);
            table.held = uint8_t(held);
            ox::sort(table);
            flow_state.mods = &table;
            flow_state.mods_edited = false;
        },
        nb::arg(), nb::arg(), nb::arg(), nb::arg(), nb::arg("held") = 0);
    // the filter chosen and the mods it lists, by ID
    m.def("flow_mods_list", [] {
        nb::list ids;
        const open_xy::Table& t = *flow_state.mods;
        for (uint32_t i = 0; i != t.shown; ++i) {
            const char* id = t.rows[t.list[i]].id;
            ids.append(nb::bytes(id, std::strlen(id)));
        }
        return nb::make_tuple(nb::bytes(open_xy::filter_names[t.filter], std::strlen(open_xy::filter_names[t.filter])),
                              ids);
    });
    // the selected mod's description, as its manifest (the whole text) has it
    m.def("flow_mods_about", [](nb::bytes manifest) {
        static char text[open_xy::about_bytes];
        open_xy::about(manifest.c_str(), uint32_t(manifest.size()), text, sizeof(text));
        static char guide[open_xy::guide_bytes];
        open_xy::about(manifest.c_str(), uint32_t(manifest.size()), guide, sizeof(guide), true);
        flow_state.mods_guide = guide;
        flow_state.mods_about = text;
        flow_state.mods_about_row = flow_state.mods->list[flow_state.mods_selected] + 1u;
        menu::guide_step(flow_state);
        return nb::bytes(text, std::strlen(text));
    });
    // the mods the next boot deletes, by ID
    m.def("flow_mods_marked", [] {
        nb::list ids;
        for (uint32_t i = 0; i != flow_state.mods->files; ++i) {
            const open_xy::Row& r = flow_state.mods->rows[flow_state.mods->order[i]];
            if (open_xy::gone(r)) ids.append(nb::bytes(r.id, std::strlen(r.id)));
        }
        return ids;
    });
    m.def("flow_mods_state", [] {
        nb::list on;
        for (uint32_t i = 0; flow_state.mods && i != flow_state.mods->files; ++i) {
            const open_xy::Row& r = flow_state.mods->rows[flow_state.mods->order[i]];
            if (open_xy::on(r)) on.append(nb::bytes(r.id, std::strlen(r.id)));
        }
        return nb::make_tuple(unsigned(flow_state.mods_selected), on, bool(flow_state.mods_edited),
                              text_or_empty(flow_state.mods_line));
    });
    // a pass of key_ui's loop at ms, its answer; the hold's time.
    m.def("flow_hold_step", [](unsigned ms) { return unsigned(menu::hold_step(flow_state, ms)); });
    m.def("flow_hold_for", [] { return unsigned(flow_state.hold_for); });
    m.def("flow_pack_done", [] { flow_state.pack_op = menu::pack_op_none; });
    // Review as mods_io menu_state leaves it: rows (changes::Kind, on, the name), what the last boot started (a catalog
    // index, or -1); then the selection, the last undo_change's entry and the hold.
    m.def("flow_changes", [](nb::list rows, int was) {
        static changes::List list;
        static changes::Row own[changes::max_rows];
        changes::use(list, own, changes::max_rows);
        unsigned i = 0;
        for (nb::handle h : rows) {
            nb::tuple row = nb::cast<nb::tuple>(h);
            changes::add(list, uint8_t(nb::cast<unsigned>(row[0])), nb::cast<unsigned>(row[1]) != 0, i++,
                         nb::cast<nb::bytes>(row[2]).c_str());
        }
        flow_state.changes = &list;
        flow_state.change_was = was < 0 ? nullptr : &cat.items[was];
        flow_state.pending = list.count != 0; // as menu_state has it
    });
    m.def("flow_change_state", [] {
        return nb::make_tuple(unsigned(flow_state.changes_selected), unsigned(flow_state.entry), bool(flow_state.hold));
    });
    // the Firmware page: the startup base (a flow_start catalog index).
    // the last boot's startup firmware (the catalog's default); an entry waiting for its import (as catalog.cpp has it)
    m.def("flow_default", [](unsigned index) { cat.default_index = index; });
    m.def("flow_pending", [](unsigned index) {
        cat.items[index].flags = catalog::flag_pending | catalog::flag_content_missing;
        cat.items[index].image_kib = 0;
    });
    m.def("flow_image", [](unsigned index, unsigned kib) { cat.items[index].image_kib = uint16_t(kib); });
    m.def("flow_startup", [](unsigned next) { flow_state.firmware = &cat.items[next]; });
    m.def("flow_uninstall_check", [](unsigned check) { flow_state.uninstall_os = check; });
    m.def("flow_uninstall_says", [](CStr why, CStr next) { // a failed check's (state 7)
        static std::string texts[2];
        texts[0] = why.p;
        texts[1] = next.p;
        flow_state.uninstall_why = texts[0].empty() ? nullptr : texts[0].c_str();
        flow_state.uninstall_next = texts[1].empty() ? nullptr : texts[1].c_str();
    });
    m.def("flow_uninstall_note", [](CStr note) {
        static std::string text;
        text = note;
        flow_state.settings_note = text.empty() ? nullptr : text.c_str();
    });
    // what the Uninstall page says it restores, for flow_start(1)'s library with its OS 1.2.1 entry named version
    // 1.2.1 (official 1), or replaced by a previous entry "Open-XY 0.0.8" (0)
    // and as the uninstall's check found it (State::uninstall_os: 0 not known, 1 checking, 2 OS 1.2.1, 3 previous,
    // 4 none)
    m.def("flow_uninstall_restores", [](unsigned official, unsigned check) {
        flow_state.uninstall_os = check;
        catalog::Item saved = cat.items[1];
        if (official) std::strcpy(cat.items[1].version, "1.2.1");
        else {
            std::strcpy(cat.items[1].id, "previous");
            std::strcpy(cat.items[1].name, "Open-XY");
            std::strcpy(cat.items[1].version, "0.0.8");
            cat.items[1].kind = 2;
        }
        char out[96];
        const std::string text = menu::uninstall_restores(out, sizeof(out), flow_state);
        cat.items[1] = saved;
        flow_state.uninstall_os = 0;
        return nb::bytes(text.data(), text.size());
    });
    // The Uninstall page's line when the previous entry (name, version, kind) is what it restores: firmware_name's rule
    m.def("flow_previous_text", [](CStr name, CStr version, unsigned kind) {
        flow_state.uninstall_os = 3;
        catalog::Item saved = cat.items[1];
        std::strcpy(cat.items[1].id, "previous");
        std::strcpy(cat.items[1].name, name);
        std::strcpy(cat.items[1].version, version);
        cat.items[1].kind = kind;
        char out[96];
        const std::string text = menu::uninstall_restores(out, sizeof(out), flow_state);
        cat.items[1] = saved;
        flow_state.uninstall_os = 0;
        return nb::bytes(text.data(), text.size());
    });
    // The Firmware page's delete marks and the rows m2 can mark (bits by catalog index), as menu_state sets them; the
    // page's line (a refusal's).
    m.def("flow_base_marks", [](unsigned marks, unsigned deletable) {
        flow_state.base_marks = marks;
        flow_state.base_deletable = deletable;
    });
    m.def("flow_base_note", [](CStr note) {
        static std::string text;
        flow_state.base_note = kept(text, note, false);
    });
    m.def("flow_base_note_now", [] {
        const char* n = flow_state.base_note;
        return nb::bytes(n ? n : "", n ? std::strlen(n) : 0);
    });
    m.def("flow_entry", [] { return unsigned(flow_state.entry); });
    // the startup firmware picked by a key: its catalog index, ~0 for none.
    m.def("flow_picked", [] {
        const xyf::catalog::Catalog* c = flow_state.catalog;
        for (uint32_t i = 0; c && i != c->count; ++i)
            if (flow_state.picked[0] && !strcmp(c->items[i].id, flow_state.picked)) return unsigned(i);
        return ~0u;
    });
    m.def("flow_item_flags", [](unsigned index, unsigned flags) { cat.items[index].flags = uint8_t(flags); });
    m.def("flow_base_selected", [] { return unsigned(flow_state.base_selected); });
}

nb::object text_or_empty(const char* s) { return nb::bytes(s ? s : ""); }

// The tutorial (tutorial.hpp), its practice tables in one block as on the device. tutorial_at: that step as the page begins
// it, linked or not.
tutorial::Practice practice;
tutorial::State lesson = {};
void bind_tutorial(nb::module_ m) {
    m.def("tutorial_at", [](unsigned step, bool first, bool linked) {
        lesson = {};
        lesson.practice = &practice;
        tutorial::open(lesson, first);
        tutorial::follow(lesson, 0);
        tutorial::begin(lesson, step);
        if (!linked) tutorial::pass(lesson, tutorial::follow_ms);
    });
    m.def("tutorial_key", [](unsigned key) { return tutorial::key(lesson, key, true); });
    m.def("tutorial_turn",
          [](unsigned knob, bool on) { return tutorial::key(lesson, menu::turn_key(knob, on), true); });
    m.def("tutorial_draw", [](nb::handle fb) { tutorial::draw(Frame(fb), lesson, bridge_chrome); });
}

// The progress screen (key_ui draws it while a boot plan or the uninstall runs).
void bind_mods(nb::module_ m) {
    m.def("mods_reset", [] { std::memset(&run, 0, sizeof(run)); });
    // as key_ui: the progress screen has the keys while shown
    m.def("mods_key",
          [](unsigned key, unsigned pressed) { return unsigned(mods::progress_key(run, key, pressed != 0)); });
    m.def("mods_setup", [](bool setup) { run.setup = setup; }); // the first start's
    m.def("mods_progress_title", [](CStr title) { run.title = kept(progress_title, title); });
    // a boot plan's pack step (mods_save plan_step): step of steps, its done of total, its bar from now
    m.def("mods_plan_step", [](unsigned step, unsigned steps, unsigned done, unsigned total) {
        if (run.step_now != step) run.bar = 0;
        run.step_now = run.plan_now = step;
        run.steps = run.plan_steps = steps;
        run.job_done = done;
        run.job_total = total;
        run.counted = 1; // every plan step counts
    });
    // the plan's steps by expected time (mods_save plan_step): before this one, this one's, the plan's
    m.def("mods_plan_weights", [](unsigned before, unsigned weight, unsigned total) {
        run.plan_before = before;
        run.plan_weight = weight;
        run.plan_total = total;
    });
    // a plan's pack steps' times as the plan has them (mods_save: pack_step_time): (work, tfw, bytes, files) each,
    // work 0 import, 1 delete, 2 freeing space, 3 on/off
    m.def("pack_steps_ms", [](const std::vector<std::vector<unsigned>>& steps) {
        namespace st = xyf::step_times;
        std::vector<unsigned> out;
        uint32_t freed = 0;
        for (const auto& s : steps) {
            const auto w = st::Work(s[0]);
            if (w == st::w_delete && !s[1]) freed += s[3];
            out.push_back(st::pack_step_time(w, s[1] != 0, s[2], s[3], freed));
        }
        return out;
    });
    m.def("step_ms", [](CStr name) { // the table's other steps (step_times.hpp)
        namespace st = xyf::step_times;
        const std::string n(name);
        return unsigned(n == "content" ? st::content_ms : n == "record" ? st::record_ms : 0u);
    });
    // the first start's step i of setup_steps by its expected time (mods_save setup_step)
    m.def("mods_setup_weights", [](unsigned i) {
        namespace st = xyf::step_times;
        run.plan_before = st::before(st::setup_ms, i - 1, st::setup_steps);
        run.plan_weight = st::setup_ms[i - 1];
        run.plan_total = st::before(st::setup_ms, st::setup_steps, st::setup_steps);
    });
    // a plan's step now of steps (mods_save plan_step, setup_step: the sequence's own steps, not a pack's), and
    // the running job's done of total (mb: bytes, as an adoption's; phase: its pass)
    m.def("mods_plan", [](unsigned now, unsigned steps) {
        run.plan_now = now;
        run.plan_steps = steps;
    });
    m.def("mods_count", [](unsigned done, unsigned total, unsigned mb, unsigned phase) {
        run.job_done = done;
        run.job_total = total;
        run.mb = mb;
        run.job_phase = phase;
    });
    m.def("mods_passes", [](unsigned passes) { run.passes = passes; });
    m.def("mods_counted", [](unsigned counted) { run.counted = counted; }); // 0 a moment between counts
    m.def("mods_plan_bar", [] { return unsigned(mods::plan_bar(run)); });
    m.def("mods_count_text", [] {
        char out[32];
        return nb::bytes(mods::count_text(run, out, sizeof(out)));
    });
    // the uninstall's progress screen (key_ui draw_uninstall): its stage (1-based), its count done of total in unit
    // (2 bytes, 1 files, 0 none), the frame's ms
    m.def("mods_uninstall", [](CStr line, unsigned stage, unsigned done, unsigned total, unsigned unit, unsigned ms) {
        mods::uninstall_progress(run, kept(progress_title, line), stage, done, total, unit, ms);
        return unsigned(run.bar);
    });
    // a boot plan's sequence: stage 0 its plan's steps, 1 installing content (its files), 2 saving (its record)
    m.def("mods_saving", [](unsigned stage, unsigned done, unsigned total) {
        if (!run.save) {
            run.bar = 0;
            run.title = run.head = "Saving changes";
        }
        run.job = 0x10001;
        run.reading = 0;
        run.note[0] = 0;
        run.save = mods::save_on;
        run.save_stage = stage;
        if (stage) {
            run.job_done = done;
            run.job_total = total;
            run.counted = 1; // installing content its files, saving its record
        }
    });
    // A full repaint (as after any other screen); an update of what the framebuffer holds, the dot at rest where it goes;
    // a frame on its way there (at mods_progress' ms). The last two: whether they drew anything.
    m.def("mods_update", [](nb::handle fb) {
        gfx::Span span = mods::draw_progress(Frame(fb), run, &bridge_chrome, way, frame);
        const bool drew = span.to >= span.from;
        const unsigned ms = run.ms;
        run.ms = way.since + motion::glide_ms;
        span = mods::draw_progress(Frame(fb), run, &bridge_chrome, way, frame);
        way.from = way.to;
        run.ms = ms;
        return drew || span.to >= span.from;
    });
    m.def("mods_frame", [](nb::handle fb) {
        const gfx::Span span = mods::draw_progress(Frame(fb), run, &bridge_chrome, way, frame);
        return nb::make_tuple(span.from, span.to);
    });
    m.def("mods_draw", [](nb::handle fb) {
        frame.drawn = way.on = 0;
        mods::draw_progress(Frame(fb), run, &bridge_chrome, way, frame);
    });
    m.def("mods_progress", [](unsigned ms) { return unsigned(mods::progress(run, ms)); });
}

} // namespace

void bind_ui(nb::module_ m) {
    bind_screens(m);
    bind_flow(m);
    bind_tutorial(m);
    bind_mods(m);
}
