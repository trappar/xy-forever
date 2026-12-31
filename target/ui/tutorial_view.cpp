#include "ui/tutorial.hpp"
#include "ui/menu_view.hpp"
#include "ui/mods_view.hpp"
// The tutorial's pages: the practice ones are menu_view's, with the band.
namespace xyf { namespace tutorial {
namespace {
namespace font = ui::font;
namespace tone = ui::tone;
const int middle = 240;
void draw_offer(uint16_t* fb, const ui::Chrome& chrome) {
    ui::page_start(fb);
    ui::head(fb, "tutorial", 0, false, &chrome, false);
    ui::op_xy(fb, 121, 33, ui::lit_menu);
    font::middle(fb, middle, 143, "learn XY Forever?", font::body, tone::fg);
    font::middle(fb, middle, 163, "It takes about a minute. You practice on examples.", font::small, tone::grey);
    font::middle(fb, middle, 182, "STOP ends it. You can start it again from settings.", font::small, tone::fg);
    ui::label(fb, 0, "skip");
    ui::label(fb, 3, "start");
}
void draw_play_page(uint16_t* fb, const ui::Chrome& chrome, const ui::Band& band) {
    ui::page_start(fb);
    ui::head(fb, "back to XY Forever", 0, false, &chrome, false);
    ui::op_xy(fb, 121, 31, ui::lit_power);
    font::middle(fb, middle, 141, "Hold PLAY while you switch the OP-XY on.", font::body, tone::fg);
    font::middle(fb, middle, 159, "That opens XY Forever. Without PLAY, your firmware starts.", font::small,
                 tone::grey);
    ui::band(fb, band);
}
void draw_end(uint16_t* fb, const ui::Chrome& chrome) {
    ui::page_start(fb);
    ui::head(fb, "tutorial", 0, false, &chrome, false);
    ui::picture(fb, ui::picture_done, 34);
    font::middle(fb, middle, 143, "that's XY Forever", font::body, tone::fg);
    ui::pair(fb, 165, "Mods:", ui::mods_website);
    ui::pair(fb, 186, "Firmware and sound packs:", ui::website);
    ui::label(fb, 0, "again");
    ui::label(fb, 3, "done");
}
}

gfx::Span draw(uint16_t* fb, State& t, const ui::Chrome& menu_chrome, uint32_t now, mods::Frame& progress) {
    if (t.page == offer) {
        draw_offer(fb, menu_chrome);
        return gfx::whole;
    }
    ui::Chrome chrome; // of what the real pages say only the version, the image and the battery, and its own mark
    chrome.version = menu_chrome.version;
    chrome.image = menu_chrome.image;
    chrome.battery = menu_chrome.battery;
    chrome.usb = chrome.mtp = chrome.hollow = chrome.mtp_hollow = chrome.alarm = false;
    chrome.activity = chrome.power = 0;
    chrome.tutorial = true;
    Practice& p = *t.practice;
    if (t.page == making) { // the bar full a little before the end, so that it is seen full
        const uint32_t gone = now - t.since, full = making_ms - 60;
        p.run.ms = now;
        p.run.bar = gone < full ? ui::scale(mods::bar_full, gone, full) : mods::bar_full;
        p.run.job_done = gone < full ? ui::scale(p.run.job_total, gone, full) : p.run.job_total;
        return mods::draw_progress(fb, p.run, &chrome, p.way, progress);
    }
    set_band(t);
    if (t.page == starting) {
        char name[64];
        ui::draw_starting(fb, menu::firmware_name(name, sizeof(name), *menu::next_startup(p.menu)), 0);
    } else if (t.page == play) draw_play_page(fb, chrome, p.band);
    else if (t.page == end) draw_end(fb, chrome);
    else menu::draw(fb, p.menu, 0, &chrome);
    return gfx::whole;
}

gfx::Span draw_play(uint16_t* fb, const State& t, uint32_t now, ui::Hold& h) {
    const uint32_t held = now - t.since;
    return ui::band_fill(fb, held < play_ms ? held : play_ms, play_ms, h);
}
}}
