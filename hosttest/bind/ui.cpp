// XY Forever's screens on the host (tests and previews; tests/ui_preview.py): the pages, the crash screen, the
// menu state machine driven by keys (target/xyf_menu*.cpp), and the Mods page's model and view (xyf_mods*.cpp).
// Framebuffers are writable buffers of ui_framebuffer_halfwords() uint16 values (array.array('H'), ...).
// C strings the device code keeps a pointer to are copied here first: they outlive the call.
#include <cstring>
#include <string>
#include <vector>
#include <nanobind/nanobind.h>
#include <nanobind/stl/vector.h>
#include "hosttest/bind/glue.hpp"
#include "target/crash_screen.hpp"
#include "target/ui_gfx.hpp"
#include "target/ui_frame.hpp"
#include "target/ui_pages.hpp"
#include "target/ui_screens.hpp"
#include "target/xyf_menu_view.hpp"
#include "target/xyf_mods_view.hpp"
#include "target/xyf_step_times.hpp"
#include "target/xyf_saver.hpp"
#include "target/xyf_settings.hpp"

namespace nb = nanobind;
using namespace xyf;
using xyf_glue::bytes_or_none;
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

// The chrome every page draws with (ui_pages.hpp): the version, the USB mark, the activity line, the image.
ui::Chrome bridge_chrome = {"v0.1.0", false, nullptr, false, "image f458e3cc", false, false};
char bridge_version[32];
char bridge_activity[64];

// The menu flow (ui_flow).
catalog::Catalog cat;
menu::State flow_state;
std::string flow_note, flow_label, flow_continue_note, flow_safe_label;

// The Mods page (ui_mods).
mods::Page page;
mods::Progress run;                             // the progress screen (shown while progress_shown)
bool progress_shown;
mods::Frame frame;
std::string progress_title, progress_head;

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
            bridge_chrome.mtp = (usb & 2u) != 0;   // 188: bit 1 MTP
            bridge_chrome.hollow = (usb & 4u) != 0;
            bridge_chrome.mtp_hollow = (usb & 8u) != 0;
            bridge_chrome.activity = bridge_activity[0] ? bridge_activity : nullptr;
        },
        nb::arg("version"), nb::arg("usb"), nb::arg("activity"));
    m.def("ui_render_logo", [](nb::handle fb, int x, int y) {
        Frame f(fb);
        gfx::clear(f, gfx::black);
        gfx::logo(f, x, y, gfx::accent, gfx::white);
    });
    m.def("ui_framebuffer_halfwords", [] { return unsigned(gfx::framebuffer_halfwords); });
    m.def("ui_plain", [](CStr s) { // #418: a line as the screen shows it
        char out[128];
        return nb::bytes(ui::plain(out, sizeof(out), s));
    });
    // #418: the texts the frame cut to fit since the last call (the previews' fit check)
    m.def("ui_cuts", [] {
        const unsigned n = ui::font::cuts;
        ui::font::cuts = 0;
        return n;
    });
    m.def("ui_render_menu", [](nb::handle fb, unsigned selected, CStr status) {
        ui::Menu menu = {{"Continue: OP-XY 1.2.1", "Boot without mods", "Mods", "Settings"},
                         4,
                         selected,
                         status,
                         "- / +  choose      PLAY  select",
                         &bridge_chrome,
                         0};
        ui::draw_menu(Frame(fb), menu);
    });
    m.def("ui_render_message", [](nb::handle fb) {
        ui::Message message = {"About",
                               {"XY Forever", "v0.1.0", "image f458e3cc", "Real bootloader: 1.2.1 (never updated)",
                                "Hold PLAY at power-on to open this menu."},
                               5,
                               "PLAY  back",
                               &bridge_chrome};
        ui::draw_message(Frame(fb), message);
    });
    // B's crash screen (target/key_ui_crash.ipp) for a recorded SEQSTAT, RETX and RETS, and B's where word (#114); #187:
    // in the frame (the product's), or old: the 5x7 message the offline stage-2 modes keep.
    m.def("ui_render_crash", [](nb::handle fb, unsigned seqstat, unsigned retx, unsigned rets, unsigned where,
                                unsigned old) {
        static crash::Text text;
        const crash::Record record = {1, seqstat, retx, rets};
        crash::describe(record, where, text);
        const ui::Chrome still = {bridge_chrome.version, false, nullptr, false, bridge_chrome.image, false, false};
        if (old) ui::draw_message(Frame(fb), crash::message(text, &still));
        else crash::draw(Frame(fb), text, &still);
    });
    // #187: the full-screen states in the frame (key_ui draw_screen): starting, the question band, a message.
    m.def("ui_render_starting",
          [](nb::handle fb, CStr what, CStr why) { ui::draw_starting(Frame(fb), what, why.p && *why.p ? why.p : 0); });
    m.def("ui_render_ask", [](nb::handle fb) {
        namespace st = xyf::settings;
        ui::draw_ask(Frame(fb), st::ask_title, st::ask_line, "", st::ask_no, st::ask_yes);
    });
    m.def("ui_render_lines", [](nb::handle fb, CStr title, CStr a, CStr b, CStr c, CStr foot) {
        const char* const lines[3] = {a, b, c};
        ui::draw_lines(Frame(fb), title, lines, 3, foot.p && *foot.p ? foot.p : nullptr, &bridge_chrome);
    });
    m.def("ui_render_lines_back", [](nb::handle fb, CStr title, CStr line, CStr back) { // #418: m1's label
        const char* const lines[1] = {line};
        ui::draw_lines(Frame(fb), title, lines, 1, nullptr, &bridge_chrome, back);
    });
    // The menu with a long wait's code in the corner (key_ui present: the screen, then where::draw).
    m.def("ui_render_where", [](nb::handle fb, unsigned code) {
        Frame f(fb);
        ui::Menu menu = {{"Continue: OP-XY 1.2.1", "Boot without mods", "Mods", "Settings"},
                         4,
                         0,
                         "",
                         "- / +  choose      PLAY  select",
                         &bridge_chrome,
                         0};
        ui::draw_menu(f, menu);
        where::draw(f, code);
    });
    m.def("ui_render_text", [](nb::handle fb, int x, int y, CStr s, int scale) {
        Frame f(fb);
        gfx::clear(f, gfx::black);
        gfx::text(f, x, y, s, gfx::white, scale);
    });
    // The pages (ui_pages.hpp).
    m.def("ui_render_library", [](nb::handle fb, unsigned selected, unsigned count) {
        static const ui::ListRow rows[] = {
            {"OP-XY 1.2.1", "official", true},          {"OP-XY 1.2.5", "official", false},
            {"open-xy: granular", "6 machines", false}, {"open-xy: braids", "3 machines", false},
            {"My test build", "custom", false},         {"OP-XY 1.2.4", "official", false},
            {"open-xy: karplus", "1 machine", false}};
        ui::List list = {"Firmware library",
                         rows,
                         count > 7 ? 7 : count,
                         selected,
                         "- / +  choose      PLAY  boot once      SHIFT+PLAY  set default",
                         &bridge_chrome};
        ui::draw_list(Frame(fb), list);
    });
    // #21: one row, always selected
    m.def("ui_render_home", [](nb::handle fb, unsigned) { ui::draw_home_empty(Frame(fb), &bridge_chrome); });
    // #315: the screen saver's frame after `frames` frames from its start (key_ui draw_screen); its mark's box.
    // then: more frames after that one, each drawn as key_ui does (only the mark's old and new boxes), the last
    // frame's touched columns returned too.
    m.def("ui_render_saver", [](nb::handle fb, unsigned frames, unsigned then) {
        saver::State s;
        saver::start(s, 0);
        saver::pass(s, 60000, 60000, false);
        uint32_t now = 60000;
        for (unsigned i = 0; i != frames; ++i) saver::pass(s, now += saver::frame_ms, 60000, false);
        saver::Span span = saver::draw(Frame(fb), s, false);
        for (unsigned i = 0; i != then; ++i) {
            saver::pass(s, now += saver::frame_ms, 60000, false);
            span = saver::draw(Frame(fb), s, false);
        }
        return nb::make_tuple(int(s.x), int(s.y), saver::mark_w, saver::mark_h, unsigned(saver::colors[s.color]),
                              span.from, span.to);
    });
    m.def("ui_scale", [](uint32_t a, uint32_t b, uint32_t c) { return ui::scale(a, b, c); });
    m.def("ui_list_first", [](unsigned count, unsigned selected) { return unsigned(ui::list_first(count, selected)); });
}

nb::object text_or_empty(const char* s);

void bind_flow(nb::module_ m) {
    // mode: 0 = built-in copy only, 1 = library + built-in, 2 = nothing bootable.
    m.def("flow_start", [](unsigned mode) {
        std::memset(&cat, 0, sizeof(cat));
        cat.count = 4;
        cat.default_index = 1;
        const char* ids[] = {"granular", "opxy-121", "opxy-125", "noimage"};
        const char* names[] = {"open-xy: granular", "OP-XY 1.2.1", "OP-XY 1.2.5", "My test build"};
        const uint8_t kinds[] = {2, 1, 1, 3}, flags[] = {7 | 32, 1, 1, 0}; // granular: a mod set (#407)
        for (unsigned i = 0; i != 4; ++i) {
            std::strcpy(cat.items[i].id, ids[i]);
            std::strcpy(cat.items[i].name, names[i]);
            cat.items[i].kind = kinds[i];
            cat.items[i].flags = flags[i];
        }
        cat.items[0].machines = 6;
        menu::start(flow_state, mode == 1 ? &cat : 0, mode != 2);
        flow_state.mods_off = false; // the mod rows' tests (#393: flow_mods_off, the launch build's)
    });
    m.def("flow_mods_off", [] { flow_state.mods_off = true; });
    m.def("flow_key", [](unsigned key) {
        const unsigned a = unsigned(menu::key(flow_state, key, true));
        menu::key(flow_state, key, false);
        return a;
    });
    m.def("flow_hold", [](unsigned key, unsigned pressed) { menu::key(flow_state, key, pressed != 0); });
    // the Settings page's line; its Mod memory row (settings::Memory) and pending mark, as key_ui and
    // xyf_mods_io menu_state set them.
    m.def("flow_settings", [](unsigned memory, unsigned pending, CStr note) {
        flow_state.memory = memory;
        flow_state.memory_pending = pending != 0;
        flow_state.settings_note = kept(flow_note, note, false);
    });
    // #21: the settings.txt settings' values (usb_service settings_view): Menu at power-on, USB mode, a newer record;
    // Ask before USB control and Screen saver follow from them (each of their values drawn across the calls).
    m.def("flow_settings_rows", [](unsigned power_on, unsigned usb, unsigned newer) {
        flow_state.setting_value[settings::row_power_on] = uint8_t(power_on);
        flow_state.setting_value[settings::row_usb] = uint8_t(usb);
        flow_state.setting_value[settings::row_confirm] = uint8_t(usb & 1);           // #65: on / off
        flow_state.setting_value[settings::row_saver] = uint8_t((power_on * 2 + usb) % settings::saver_modes);
        if (newer) flow_state.settings_note = settings::note_newer;
    });
    // #187: where the Settings pages are (the section, the selected setting or fact: settings::Row) and the last
    // set_setting (entry, value).
    m.def("flow_setting", [] {
        return nb::make_tuple(unsigned(flow_state.settings_section), unsigned(menu::settings_row(flow_state)),
                              unsigned(flow_state.entry), unsigned(flow_state.setting_pick));
    });
    m.def("flow_storage", [](unsigned view) { flow_state.storage = view; });      // 193: xyf::menu::StorageView
    m.def("flow_wait_phase", [](unsigned phase) { flow_state.wait_phase = phase; }); // #418: the wait's blink
    m.def("flow_draw", [](nb::handle fb, CStr status) { menu::draw(Frame(fb), flow_state, status, &bridge_chrome); });
    // the saved configuration as xyf_mods_io::menu_state sets it (#197: pending, the first row's note).
    m.def("flow_config", [](CStr label, unsigned pending, CStr note) {
        flow_state.continue_label = kept(flow_label, label, false);
        flow_state.pending = pending != 0;
        flow_state.continue_note = kept(flow_continue_note, note, false);
    });
    // The safe-mode row as menu_state sets it (label "": no setup with mods saved) and whether it restores.
    m.def("flow_safe", [](CStr label, unsigned restore) {
        flow_state.safe_label = kept(flow_safe_label, label, false);
        flow_state.safe_restore = restore != 0;
    });
    // #187: home's values and dots as menu_state sets them: the base's name, the mods on (mods ~0: not read yet),
    // a bit per menu::MainItem the next boot changes, and the changes count.
    m.def("flow_home", [](CStr firmware, unsigned mods, unsigned marks, unsigned changes) {
        static xyf::catalog::Item item; // the name, then the version after its last space ("" : the default's)
        const char* f = firmware;
        std::string text(f ? f : "");
        const size_t space = text.rfind(' ');
        const std::string name = space == std::string::npos ? text : text.substr(0, space),
                          version = space == std::string::npos ? "" : text.substr(space + 1);
        item = {};
        name.copy(item.name, sizeof(item.name) - 1);
        version.copy(item.version, sizeof(item.version) - 1);
        flow_state.firmware = text.empty() ? nullptr : &item;
        flow_state.mods_known = mods != ~0u;
        flow_state.mods_on = mods;
        flow_state.home_marks = marks;
        flow_state.changes_count = changes;
    });
    // #187: knob `knob` turned `rows` rows (< 0: back), as key_ui sends it; the last answer.
    m.def("flow_turn", [](unsigned knob, int rows) {
        unsigned a = 0;
        for (int i = rows < 0 ? -rows : rows; i; --i)
            a = unsigned(menu::key(flow_state, menu::turn_key(knob, rows > 0), true));
        return a;
    });
    m.def("flow_selected", [] { return unsigned(flow_state.main_selected); });
    m.def("flow_screen", [] { return unsigned(flow_state.screen); });
    // #292: the Content page as usb_service_pack_list.ipp leaves it: rows (name, flags: menu::PackFlag), the selected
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
        flow_state.pack_reload = false;
        flow_state.disk_short = false;
    });
    m.def("flow_pack_state", [] {
        return nb::make_tuple(unsigned(flow_state.pack_selected), unsigned(flow_state.pack_op), bool(flow_state.hold),
                              text_or_empty(flow_state.pack_result));
    });
    // #187: a pass of key_ui's loop at ms (the hold band's fill), its answer; the fill and the pack's page's row.
    m.def("flow_hold_step", [](unsigned ms) { return unsigned(menu::hold_step(flow_state, ms)); });
    m.def("flow_hold_fill",
          [] { return nb::make_tuple(unsigned(flow_state.hold_fill), unsigned(flow_state.pack_fact)); });
    m.def("flow_pack_done", [] { flow_state.pack_op = menu::pack_op_none; });
    // #187: the Changes page as xyf_mods_io menu_state leaves it: rows (title, new value, what stays when undone: b''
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
    // #187: the Firmware page: the base that boots next and the one running (flow_start's catalog indices), the add-ons
    // the next one turns off; then the selected base and fact.
    m.def("flow_bases", [](unsigned next, unsigned running, unsigned off) {
        flow_state.firmware = &cat.items[next];
        flow_state.running = &cat.items[running];
        flow_state.base_off = off;
    });
    // #417: what the Uninstall page says it restores, for flow_start(1)'s library with its OS 1.2.1 entry named version
    // 1.2.1 (official 1), or replaced by a previous entry "Open-XY 0.0.8" (0)
    // #417: and as the uninstall's check found it (State::uninstall_os: 0 not known, 1 checking, 2 OS 1.2.1, 3 previous,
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
    // The Uninstall page's line when the previous entry (name, version, kind) is what it restores: firmware_text's rule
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
    m.def("flow_item_flags", [](unsigned index, unsigned flags) { cat.items[index].flags = uint8_t(flags); });
    m.def("flow_differ", [](unsigned differ) { flow_state.differ = differ; }); // #407: found.json's differs (~0u: none)
    m.def("flow_base_state",
          [] { return nb::make_tuple(unsigned(flow_state.base_selected), unsigned(flow_state.base_fact)); });
}

void mods_update(uint16_t* fb) {
    if (progress_shown) mods::draw_progress(fb, run, &bridge_chrome, frame);
    else mods::draw(fb, page, &bridge_chrome, frame);
}

nb::object text_or_empty(const char* s) { return nb::bytes(s ? s : ""); }

void bind_mods(nb::module_ m) {
    m.def("mods_reset", [] {
        std::memset(&page, 0, sizeof(page));
        std::memset(&run, 0, sizeof(run));
        progress_shown = false;
        mods::reset(page);
    });
    m.def("mods_base", [](nb::bytes text) {
        return int(mods::parse_base(page, static_cast<const char*>(text.data()), unsigned(text.size())));
    });
    m.def("mods_services", [](nb::bytes text) {
        return int(mods::parse_services(page, static_cast<const char*>(text.data()), unsigned(text.size())));
    });
    m.def("mods_add", [](CStr folder) { return int(mods::add_package(page, folder)); });
    m.def("mods_package", [](unsigned index, nb::bytes text) {
        return int(mods::parse_package(page, index, static_cast<const char*>(text.data()), unsigned(text.size())));
    });
    // The folder names (xyf_mods_io keeps these: mods.apply takes them) and the list view.
    m.def("mods_ready", [](CStr profile, CStr generation) {
        std::strncpy(page.profile, profile, sizeof(page.profile) - 1);
        std::strncpy(page.generation, generation, sizeof(page.generation) - 1);
        page.view = mods::View::list;
        page.line = mods::line_none;
    });
    m.def("mods_reading", [](unsigned done) {
        char a[12];
        mods::decimal(a, done);
        page.view = mods::View::reading;
        mods::say(page, mods::line_info, "Reading mod packages: ", a, "...");
    });
    // as key_ui: the progress screen has the keys while shown
    m.def("mods_key", [](unsigned key, unsigned pressed) {
        return unsigned(progress_shown ? mods::progress_key(run, key, pressed != 0) :
                                         mods::key(page, key, pressed != 0));
    });
    m.def("mods_used", [] { return unsigned(mods::used(page)); });
    m.def("mods_limit", [] { return unsigned(page.limit); });
    // Mod memory: the 4 MiB layout's region, the choice (pending, saved), the limit in use, the shared part,
    // the Settings row and its PLAY.
    m.def("mods_expanded_limit", [] { return unsigned(page.expanded_limit); });
    m.def("mods_set_memory", [](unsigned expanded, unsigned saved) {
        page.expanded = expanded != 0;
        page.expanded_saved = saved != 0;
    });
    m.def("mods_expanded", [] { return unsigned(page.expanded); });
    m.def("mods_memory_limit", [] { return unsigned(mods::memory_limit(page)); });
    m.def("mods_shared", [] { return unsigned(mods::shared(page)); });
    m.def("mods_memory_row", [](unsigned read) { return unsigned(mods::memory_row(page, read != 0)); });
    m.def("mods_flip_memory", [](unsigned read) { return text_or_empty(mods::flip_memory(page, read != 0)); });
    m.def("mods_shown", [] { return unsigned(page.shown); });
    m.def("mods_count", [] { return unsigned(page.count); });
    m.def("mods_position", [] { return unsigned(mods::position(page)); });
    m.def("mods_request", [] {
        if (run.cancel) return unsigned(mods::request_cancel);
        const unsigned r = page.request;
        page.request = mods::request_none;
        return r;
    });
    m.def("mods_note", [] { return bytes_or_none(run.note); });
    // after mods_saving (#197: from the home menu)
    m.def("mods_progress_title", [](CStr title) { run.title = kept(progress_title, title); });
    m.def("mods_progress_head", [](CStr head) { run.head = kept(progress_head, head); }); // #187: the sequence
    // #375: a boot plan's pack step (xyf_mods_save plan_step): step of steps, its done of total, its bar from now
    m.def("mods_plan_step", [](unsigned step, unsigned steps, unsigned done, unsigned total) {
        if (run.step_now != step) run.bar_step = ~0u;
        if (run.step_now != step) run.bar = 0;
        run.step_now = run.plan_now = step;
        run.steps = run.plan_steps = steps;
        run.job_done = done;
        run.job_total = total;
        run.counted = 1; // #418: every plan step counts
    });
    // #418: the plan's steps by expected time (xyf_mods_save plan_step): before this one, this one's, the plan's
    m.def("mods_plan_weights", [](unsigned before, unsigned weight, unsigned total) {
        run.plan_before = before;
        run.plan_weight = weight;
        run.plan_total = total;
    });
    m.def("step_import_ms", [](unsigned bytes) { return unsigned(xyf::step_times::import_time(bytes)); });
    // a plan's pack steps' times as the plan has them (xyf_mods_save: pack_step_time): (work, tfw, bytes, files) each,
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
    m.def("step_ms", [](CStr name) { // the table's other steps (xyf_step_times.hpp)
        namespace st = xyf::step_times;
        const std::string n(name);
        return unsigned(n == "content" ? st::content_ms :
                        n == "record"  ? st::record_ms :
                        n == "build"   ? st::build_ms :
                                         0u);
    });
    // the first start's step i of 5 by its expected time (xyf_mods_save setup_step)
    m.def("mods_setup_weights", [](unsigned i) {
        namespace st = xyf::step_times;
        run.plan_before = st::before(st::setup_ms, i - 1, 5);
        run.plan_weight = st::setup_ms[i - 1];
        run.plan_total = st::before(st::setup_ms, 5, 5);
    });
    // #418: a plan's step now of steps (xyf_mods_save plan_step, setup_step: the sequence's own steps, not a pack's), and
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
    m.def("mods_counted", [](unsigned counted) { run.counted = counted; }); // #418: 0 a moment between counts
    m.def("mods_plan_bar", [] { return unsigned(mods::plan_bar(run)); });
    m.def("mods_count_text", [] {
        char out[32];
        return nb::bytes(mods::count_text(run, out, sizeof(out)));
    });
    // #418: the uninstall's progress screen (key_ui draw_uninstall): its step of 5, part of parts, its count done of
    // total in unit (2 bytes, 1 files, 0 none), the frame's ms
    m.def("mods_uninstall", [](CStr line, unsigned step, unsigned part, unsigned parts, unsigned done, unsigned total,
                               unsigned unit, unsigned ms) {
        progress_shown = true;
        mods::uninstall_progress(run, kept(progress_title, line), step, 5, part, parts, done, total, unit, ms);
        return unsigned(run.bar);
    });
    m.def("mods_refusal", [] { return text_or_empty(mods::build_refusal(page)); });
    m.def("mods_save_refusal", [] { return text_or_empty(mods::save_refusal(page)); });
    m.def("mods_changed", [] { return unsigned(mods::changed(page)); });
    // the toggles as the saved selection (xyf_mods_io read_record)
    m.def("mods_mark_saved", [] {
        for (unsigned i = 0; i != page.count; ++i)
            page.packages[i].flags = (page.packages[i].flags & ~mods::flag_saved) |
                                     (page.packages[i].flags & mods::flag_on ? mods::flag_saved : 0);
    });
    // the save's progress
    m.def("mods_saving", [](unsigned build, unsigned stage, unsigned done, unsigned total) {
        if (!progress_shown) run.bar = run.bar_step = run.bar_since = 0;
        if (!progress_shown) run.title = run.head = "Saving changes";
        progress_shown = true;
        run.job = 0x10001;
        run.reading = 0;
        run.note[0] = 0;
        run.save = mods::save_on | (build ? mods::save_build : 0);
        run.save_stage = stage;
        if (stage) {
            run.job_done = done;
            run.job_total = total;
            run.job_commit = 0;
            run.counted = 1; // #418: installing content its files, saving its record
        }
    });
    // #183: the base's content read before a build (xyf_mods_save.ipp reading_screen)
    m.def("mods_reading", [](unsigned done, unsigned total) {
        progress_shown = true;
        run.job = 0x20001;
        run.reading = 1;
        run.bar = run.bar_step = run.bar_since = 0;
        run.title = "Reading OS 1.2.1 content";
        run.note[0] = 0;
        run.save = mods::save_on;
        run.save_stage = run.job_commit = 0;
        run.job_phase = 1;
        run.job_done = done;
        run.job_total = total;
    });
    m.def("mods_text", [] { return bytes_or_none(page.text); });
    // #292: the package's own page (#187: knob 2's push on Mods), the base verdict and a package's facts; #187: a
    // kind's page (knob 1's push), the selected fact on a mod's page, safe mode (xyf_mods_io menu_state sets it).
    m.def("mods_detail", [] { return page.detail; });
    m.def("mods_kind_page", [] { return page.kind_page; });
    m.def("mods_fact", [] { return unsigned(page.fact); });
    m.def("mods_safe", [](unsigned safe) { page.safe = safe != 0; });
    // #293: the changes list's mark on a package (its id), as xyf_mods_io changes_marks sets it
    m.def("mods_set_changes", [](CStr id, unsigned on) {
        for (unsigned i = 0; i != page.count; ++i)
            if (!std::strcmp(mods::text_at(page, page.packages[i].id), id))
                page.packages[i].flags =
                    uint8_t((page.packages[i].flags & ~mods::flag_changes) | (on ? mods::flag_changes : 0));
    });
    m.def("mods_base_other", [](CStr sha256) {
        mods::set_base_other(page, sha256);
        return page.base_other;
    });
    m.def("mods_needs_os", [] { return bytes_or_none(page.needs_os); });
    m.def("mods_facts", [] { // the selected package's
        const mods::Package& p = page.packages[page.selected < page.count ? page.selected : 0];
        return nb::make_tuple(nb::bytes(mods::text_at(page, p.version)), nb::bytes(mods::text_at(page, p.author)),
                              nb::bytes(mods::runs_on(page, p)), mods::available(page, p));
    });
    m.def("mods_author", [](CStr source) {
        char out[24];
        mods::author_of(source, out, sizeof(out));
        return nb::bytes(out);
    });
    m.def("mods_line", [] { return unsigned(page.line); });
    m.def("mods_row_id",
          [](unsigned row) { return bytes_or_none(mods::text_at(page, page.packages[page.rows[row]].id)); });
    // the display: the filter, the rows it lists (id, kind, name), every row in display order.
    m.def("mods_filter", [] { return unsigned(page.filter); });
    m.def("mods_all_on", [] { return unsigned(mods::all_on(page)); });
    m.def("mods_listed", [] { return unsigned(page.listed); });
    m.def("mods_list_id",
          [](unsigned row) { return bytes_or_none(mods::text_at(page, page.packages[page.list[row]].id)); });
    m.def("mods_list_kind", [](unsigned row) { return unsigned(page.packages[page.list[row]].kind); });
    m.def("mods_list_on", [](unsigned row) { return unsigned(page.packages[page.list[row]].flags & mods::flag_on); });
    m.def("mods_sorted_name",
          [](unsigned row) { return bytes_or_none(mods::text_at(page, page.packages[page.sorted[row]].name)); });
    m.def("mods_sorted_kind", [](unsigned row) { return unsigned(page.packages[page.sorted[row]].kind); });
    m.def("mods_sorted_id",
          [](unsigned row) { return bytes_or_none(mods::text_at(page, page.packages[page.sorted[row]].id)); });
    // mods_payload(base, unverified, capacity) -> mods.apply's request bytes (b'': it does not fit)
    m.def("mods_payload", [](CStr base, unsigned unverified, unsigned capacity) {
        char name[16];
        std::vector<unsigned char> out(capacity ? capacity : 1);
        const unsigned n = mods::request(page, base, unverified != 0, page.expanded, mods::flag_on, name, sizeof(name),
                                         out.data(), capacity);
        return nb::bytes(reinterpret_cast<const char*>(out.data()), n);
    });
    m.def("mods_job", [](unsigned job, unsigned phase, unsigned done, unsigned total, CStr name, unsigned cancelling,
                         unsigned commit) {
        if (!progress_shown) run.note[0] = 0; // as xyf_mods_io start
        if (!progress_shown || run.job != job) run.bar = run.bar_step = run.bar_since = 0;
        progress_shown = true;
        run.job = job;
        run.job_phase = phase;
        run.job_done = done;
        run.job_total = total;
        run.job_commit = commit;
        std::strncpy(run.job_name, name, sizeof(run.job_name) - 1);
        run.cancel = cancelling ? 1 : 0;
    });
    m.def("mods_stop_later", [] { mods::stop_later(run); });
    m.def("mods_ended", [](unsigned phase, unsigned error, unsigned status, unsigned debris) {
        progress_shown = false;
        run.cancel = 0;
        mods::job_ended(page, run.job_name, phase, error, status, debris);
    });
    m.def("mods_refused", [](unsigned status, unsigned missing) { mods::start_refused(page, status, missing); });
    m.def("mods_compare", [](CStr a, CStr b) { return int(mods::compare_generation(a, b)); });
    // A full repaint (as after any other screen), or an incremental update of what the framebuffer holds.
    m.def("mods_update", [](nb::handle fb) { mods_update(Frame(fb)); });
    m.def("mods_draw", [](nb::handle fb) {
        frame.drawn = 0;
        mods_update(Frame(fb));
    });
    m.def("mods_progress", [](unsigned ms) { return unsigned(mods::progress(run, ms)); });
    m.def("mods_set_bar", [](unsigned bar) { run.bar = bar; });
    m.def("mods_stage_share", [](unsigned i) { return unsigned(mods::stage_share(i)); });
    m.def("mods_stage_ms", [](unsigned i) { return unsigned(mods::stage_ms(i)); });
}

} // namespace

void bind_ui(nb::module_ m) {
    bind_screens(m);
    bind_flow(m);
    bind_mods(m);
}
