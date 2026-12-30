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
ui::Chrome bridge_chrome = {"v0.1.0", false, nullptr, false, "image f458e3cc", false, false, 0, nullptr};
char bridge_version[32];
char bridge_activity[64];

// The menu flow (ui_flow).
catalog::Catalog cat;
menu::State flow_state;
std::string flow_note;

// The progress screen.
mods::Progress run;
mods::Frame frame;
std::string progress_title;

void bind_screens(nb::module_ m) {
    m.def(
        "ui_chrome",
        [](CStr version, unsigned usb, CStr activity) {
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
        },
        nb::arg("version"), nb::arg("usb"), nb::arg("activity"));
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
    // B's crash screen (target/ui/key_ui_crash.ipp) for a recorded SEQSTAT, RETX and RETS, and B's where word,
    // in the frame.
    m.def("ui_render_crash", [](nb::handle fb, unsigned seqstat, unsigned retx, unsigned rets, unsigned where) {
        static crash::Text text;
        const crash::Record record = {1, seqstat, retx, rets};
        crash::describe(record, where, text);
        const ui::Chrome still = {
            bridge_chrome.version, false, nullptr, false, bridge_chrome.image, false, false, 0, nullptr};
        crash::draw(Frame(fb), text, "Turn the OP-XY off and on.", &still);
    });
    // the full-screen states in the frame (key_ui draw_screen): starting, the question band, a message.
    m.def("ui_render_starting",
          [](nb::handle fb, CStr what, CStr why) { ui::draw_starting(Frame(fb), what, why.p && *why.p ? why.p : 0); });
    m.def("ui_render_checking", [](nb::handle fb, unsigned step) { ui::draw_checking(Frame(fb), step); });
    m.def("ui_render_waiting", [](nb::handle fb, unsigned step) { ui::draw_waiting(Frame(fb), step, &bridge_chrome); });
    m.def("ui_render_ask", [](nb::handle fb) {
        namespace st = xyf::settings;
        ui::draw_ask(Frame(fb), st::ask_title, st::ask_line, "", st::ask_no, st::ask_yes);
    });
    m.def("ui_render_lines", [](nb::handle fb, CStr title, CStr a, CStr b, CStr c, CStr foot) {
        const char* const lines[3] = {a, b, c};
        ui::draw_lines(Frame(fb), title, lines, 3, foot.p && *foot.p ? foot.p : nullptr, &bridge_chrome);
    });
    // an uninstall's end (key_ui draw_screen): what is so, what to do next, the line every page has (b'': none), m1 back
    m.def("ui_render_end", [](nb::handle fb, CStr title, CStr end, CStr next, CStr again) {
        const char* const lines[2] = {end, next};
        ui::Chrome chrome = bridge_chrome;
        if (*again.p) chrome.activity = again;
        ui::draw_lines(Frame(fb), title, lines, 2, nullptr, &chrome, "back");
    });
    m.def("ui_render_text", [](nb::handle fb, int x, int y, CStr s, int scale) {
        Frame f(fb);
        gfx::clear(f, gfx::black);
        gfx::text(f, x, y, s, gfx::white, scale);
    });
    // the screen saver's frame after `frames` frames from its start (key_ui draw_screen); its box (warns: with the power warning under the mark).
    // then: more frames after that one, each drawn as key_ui does (only the mark's old and new boxes), the last
    // frame's touched columns returned too.
    m.def(
        "ui_render_saver",
        [](nb::handle fb, unsigned frames, unsigned then, bool warns) {
            saver::State s;
            saver::start(s, 0);
            saver::warn(s, warns);
            saver::pass(s, 60000, 60000, false);
            uint32_t now = 60000;
            for (unsigned i = 0; i != frames; ++i) saver::pass(s, now += saver::frame_ms, 60000, false);
            saver::Span span = saver::draw(Frame(fb), s);
            for (unsigned i = 0; i != then; ++i) {
                saver::pass(s, now += saver::frame_ms, 60000, false);
                span = saver::draw(Frame(fb), s);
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
    // where the Settings pages are (the section, the selected setting or fact: settings::Row), the settings picked (bits)
    // and the selected one's value.
    m.def("flow_setting", [] {
        const uint32_t row = menu::settings_row(flow_state);
        return nb::make_tuple(unsigned(flow_state.settings_section), unsigned(row),
                              unsigned(flow_state.settings_picked), unsigned(menu::setting_value(flow_state, row)));
    });
    m.def("flow_storage", [](unsigned view) { flow_state.storage = view; });      // xyf::menu::StorageView
    m.def("flow_packs_wait", [](bool wait) { flow_state.packs_wait = wait; }); // storage is there, the packs unread
    m.def("flow_wait_phase", [](unsigned phase) { flow_state.wait_phase = phase; }); // the wait's blink
    m.def("flow_draw", [](nb::handle fb, CStr status) { menu::draw(Frame(fb), flow_state, status, &bridge_chrome); });
    // no startup firmware chosen, with a setup saved; the catalog's first n entries only; the disk refusal; the lines a
    // key's save or refusal leaves on Changes, Mods and Content (as menu_state and the pages set them).
    m.def("flow_unchosen", [] {
        flow_state.firmware = nullptr;
        flow_state.unchosen = true;
        flow_state.continue_label = "choose a firmware";
    });
    m.def("flow_undo_offer", [](bool offer) { flow_state.undo_offer = offer; });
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
    // home's values and dots as menu_state sets them: the base's name, a bit per menu::MainItem the next boot
    // changes, and the changes count.
    m.def("flow_home", [](CStr firmware, unsigned marks, unsigned changes) {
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
        flow_state.changes_count = changes;
        flow_state.pending = changes != 0; // as menu_state has it
    });
    // knob `knob` turned `rows` rows (< 0: back), as key_ui sends it; the last answer.
    m.def("flow_turn", [](unsigned knob, int rows) {
        unsigned a = 0;
        for (int i = rows < 0 ? -rows : rows; i; --i)
            a = unsigned(menu::key(flow_state, menu::turn_key(knob, rows > 0), true));
        return a;
    });
    m.def("flow_selected", [] { return unsigned(flow_state.main_selected); });
    m.def("flow_screen", [] { return unsigned(flow_state.screen); });
    // the Content page as usb_menu_pack_list.cpp leaves it: rows (name, flags: menu::PackFlag), the selected
    // pack's facts (size, runs on, version, by), the disk figure and the line; then what the keys asked (pack_op) and
    // the selection.
    m.def("flow_packs", [](nb::list rows, nb::list facts, CStr disk, CStr note) {
        static std::string names[menu::max_packs], fact_texts[menu::pack_facts_count], disk_text, note_text;
        static const char* name_ptrs[menu::max_packs];
        static const char* fact_ptrs[menu::pack_facts_count];
        static uint8_t flags[menu::max_packs];
        const unsigned count = unsigned(nb::len(rows)) < menu::max_packs ? unsigned(nb::len(rows)) : menu::max_packs;
        for (unsigned i = 0; i != count; ++i) {
            nb::tuple row = nb::cast<nb::tuple>(rows[i]);
            names[i] = nb::cast<nb::bytes>(row[0]).c_str();
            name_ptrs[i] = names[i].c_str();
            flags[i] = uint8_t(nb::cast<unsigned>(row[1]));
        }
        for (unsigned i = 0; i != menu::pack_facts_count && i < nb::len(facts); ++i) {
            fact_texts[i] = nb::cast<nb::bytes>(facts[i]).c_str();
            fact_ptrs[i] = fact_texts[i].c_str();
        }
        disk_text = disk;
        note_text = note;
        flow_state.pack_names = name_ptrs;
        flow_state.pack_flags = flags;
        flow_state.pack_facts = fact_ptrs;
        flow_state.pack_count = count;
        flow_state.disk_text = disk_text.c_str();
        flow_state.pack_note = note_text.empty() ? nullptr : note_text.c_str();
        flow_state.pack_ready = true;
        flow_state.pack_failed = note_text.rfind("Can't read", 0) == 0; // as content_scan leaves it
        flow_state.pack_reload = false;
        flow_state.disk_short = false;
    });
    m.def("flow_pack_state", [] {
        return nb::make_tuple(unsigned(flow_state.pack_selected), unsigned(flow_state.pack_op), bool(flow_state.hold),
                              text_or_empty(flow_state.pack_result));
    });
    // the Mods page as usb_menu_open_xy.cpp leaves it once read: settings.json's text, the files (name without .xymod,
    // bytes), the two status files' texts. Then the selection,
    // the mods that are on, whether a turn waits for its save, and the line (why one can't be turned on).
    m.def(
        "flow_mods",
        [](nb::bytes settings, nb::list files, nb::bytes audio, nb::bytes gui, bool held) {
            namespace ox = xyf::open_xy;
            static ox::Table table;
            static ui::Cell cells[menu::mods_columns * ox::max_files];
            ox::clear(table);
            ox::read_settings(table, settings.c_str(), uint32_t(settings.size()));
            for (nb::handle h : files) {
                const nb::tuple f = nb::cast<nb::tuple>(h);
                const nb::bytes id = nb::cast<nb::bytes>(f[0]), data = nb::cast<nb::bytes>(f[1]);
                const std::string name = std::string(id.c_str(), id.size()) + ".xymod";
                if (!ox::list_file(table, name.c_str(), uint32_t(name.size()), uint32_t(data.size()))) continue;
                uint32_t at = 0, bytes = 0;
                ox::Row& r = table.rows[ox::row_of(table, id.c_str(), uint32_t(id.size()), false)];
                if (!ox::head(r, reinterpret_cast<const uint8_t*>(data.c_str()), uint32_t(data.size()), at, bytes))
                    ox::unread(r);
            }
            ox::list_end(table);
            ox::read_status(table, 0, audio.c_str(), uint32_t(audio.size()));
            ox::read_status(table, 1, gui.c_str(), uint32_t(gui.size()));
            ox::status_end(table);
            table.held = held;
            ox::sort(table);
            flow_state.mods = &table;
            flow_state.mods_cells = cells;
            flow_state.mods_edited = false;
        },
        nb::arg(), nb::arg(), nb::arg(), nb::arg(), nb::arg("held") = false);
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
    m.def("flow_mods_state", [] {
        nb::list on;
        for (uint32_t i = 0; flow_state.mods && i != flow_state.mods->files; ++i) {
            const open_xy::Row& r = flow_state.mods->rows[flow_state.mods->order[i]];
            if (open_xy::on(r)) on.append(nb::bytes(r.id, std::strlen(r.id)));
        }
        return nb::make_tuple(unsigned(flow_state.mods_selected), on, bool(flow_state.mods_edited),
                              text_or_empty(flow_state.mods_line));
    });
    // a pass of key_ui's loop at ms (the hold band's fill), its answer; the fill and the pack's page's row.
    m.def("flow_hold_step", [](unsigned ms) { return unsigned(menu::hold_step(flow_state, ms)); });
    m.def("flow_hold_fill",
          [] { return nb::make_tuple(unsigned(flow_state.hold_fill), unsigned(flow_state.pack_fact)); });
    m.def("flow_pack_done", [] { flow_state.pack_op = menu::pack_op_none; });
    // the Changes page as mods_io menu_state leaves it: rows (title, new value, what stays when undone: b''
    // none), the count home shows; then the selection, the last undo_change's entry and the hold.
    m.def("flow_changes", [](nb::list rows) {
        static std::string texts[3][40];
        static const char* ptrs[3][40];
        const unsigned count = unsigned(nb::len(rows)) < 40 ? unsigned(nb::len(rows)) : 40;
        for (unsigned i = 0; i != count; ++i) {
            nb::tuple row = nb::cast<nb::tuple>(rows[i]);
            for (unsigned k = 0; k != 3; ++k) {
                texts[k][i] = nb::cast<nb::bytes>(row[k]).c_str();
                ptrs[k][i] = k == 2 && texts[k][i].empty() ? nullptr : texts[k][i].c_str();
            }
        }
        flow_state.changes_count = flow_state.changes_shown = count;
        flow_state.change_titles = ptrs[0];
        flow_state.change_values = ptrs[1];
        flow_state.change_keeps = ptrs[2];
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
    // The Firmware page's delete marks and the rows m4 can mark (bits by catalog index), as menu_state sets them; the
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

// The progress screen (key_ui draws it while a boot plan or the uninstall runs).
void bind_mods(nb::module_ m) {
    m.def("mods_reset", [] { std::memset(&run, 0, sizeof(run)); });
    // as key_ui: the progress screen has the keys while shown
    m.def("mods_key",
          [](unsigned key, unsigned pressed) { return unsigned(mods::progress_key(run, key, pressed != 0)); });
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
    // A full repaint (as after any other screen), or an incremental update of what the framebuffer holds.
    m.def("mods_update", [](nb::handle fb) { return mods::draw_progress(Frame(fb), run, &bridge_chrome, frame); });
    m.def("mods_draw", [](nb::handle fb) {
        frame.drawn = 0;
        mods::draw_progress(Frame(fb), run, &bridge_chrome, frame);
    });
    m.def("mods_progress", [](unsigned ms) { return unsigned(mods::progress(run, ms)); });
}

} // namespace

void bind_ui(nb::module_ m) {
    bind_screens(m);
    bind_flow(m);
    bind_mods(m);
}
