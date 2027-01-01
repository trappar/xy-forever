#include "ui/tutorial.hpp"
#include "ui/menu_view.hpp"
// The tutorial's pages: the practice ones are menu_view's, with the band and the tip.
namespace xyf { namespace tutorial {
namespace {
namespace font = ui::font;
namespace tone = ui::tone;
const int middle = 240;
void draw_offer(uint16_t* fb, const ui::Chrome& chrome) {
    ui::page_start(fb);
    ui::head(fb, "tutorial", 0, false, &chrome, false);
    ui::op_xy(fb, 102, 30, ui::lit_menu);
    font::middle(fb, middle, 146, "learn XY Forever?", font::body, tone::fg);
    font::middle(fb, middle, 163, "The tutorial takes about one minute. It does not change your OP-XY.", font::small,
                 tone::grey);
    font::middle(fb, middle, 180, "Press STOP to end it. You can start it again in settings.", font::small, tone::grey);
    ui::label(fb, 0, "skip");
    ui::label(fb, 3, "start");
}
void draw_play_page(uint16_t* fb, const ui::Chrome& chrome, const ui::Band& band) {
    ui::page_start(fb);
    ui::head(fb, "open XY Forever", 0, false, &chrome, false);
    ui::op_xy(fb, 102, 30, ui::lit_power);
    font::middle(fb, middle, 146, "Hold PLAY while you switch on your OP-XY.", font::body, tone::fg);
    font::middle(fb, middle, 161, "If you do not hold PLAY, your OP-XY starts normally.", font::small, tone::grey);
    ui::band(fb, band);
}
void draw_opened(uint16_t* fb) {
    ui::page_start(fb);
    ui::big_logo(fb, 80);
}
void draw_end(uint16_t* fb, const ui::Chrome& chrome, bool followed) {
    ui::page_start(fb);
    ui::head(fb, "tutorial", 0, false, &chrome, false);
    ui::picture(fb, ui::picture_done, followed ? 31 : 34);
    font::middle(fb, middle, followed ? 135 : 145, "The tutorial is complete.", font::body, tone::fg);
    if (followed) font::middle(fb, middle, 154, "Continue on your computer.", font::body, tone::fg);
    font::middle(fb, middle, followed ? 172 : 165, "Add firmware, sound packs, and mods to your OP-XY at", font::small,
                 tone::grey);
    font::middle(fb, middle, followed ? 190 : 184, ui::website, font::body, tone::fg);
    ui::label(fb, 0, "again");
    ui::label(fb, 3, "done");
}
}

void draw(uint16_t* fb, State& t, const ui::Chrome& menu_chrome) {
    if (t.page == offer) return draw_offer(fb, menu_chrome);
    ui::Chrome chrome; // of what the real pages say only the version, the image and the battery, and its own mark
    chrome.version = menu_chrome.version;
    chrome.image = menu_chrome.image;
    chrome.battery = menu_chrome.battery;
    chrome.usb = chrome.mtp = chrome.hollow = chrome.mtp_hollow = chrome.alarm = false;
    chrome.activity = chrome.power = 0;
    chrome.tutorial = true;
    Practice& p = *t.practice;
    set_band(t);
    if (t.page == opened) draw_opened(fb);
    else if (t.page == play) draw_play_page(fb, chrome, p.band);
    else if (t.page == end) draw_end(fb, chrome, t.followed);
    else menu::draw(fb, p.menu, 0, &chrome);
}

gfx::Span draw_play(uint16_t* fb, const State& t, uint32_t now, ui::Hold& h) {
    const uint32_t held = now - t.since;
    return ui::band_fill(fb, held < play_ms ? held : play_ms, play_ms, h);
}
}}
