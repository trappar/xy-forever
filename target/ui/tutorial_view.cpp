#include "ui/tutorial.hpp"
#include "ui/menu_view.hpp"
// The tutorial's screens: the real pages (menu_view.cpp) on its practice tables, and the waiting page.
namespace xyf { namespace tutorial {
namespace {
// Without a page that follows it: where that page is.
void draw_waiting(uint16_t* fb, const State& t) {
    namespace font = ui::font;
    namespace tone = ui::tone;
    const int middle = 240;
    const bool inside = t.step != start; // in the middle of it
    ui::page_start(fb);
    ui::picture(fb, ui::picture_usb, 26);
    if (t.linked) font::middle(fb, middle, 148, "Continue on your computer.", font::body, tone::fg);
    else {
        font::middle(fb, middle, 140, inside ? "The tutorial continues on your computer." : "learn XY Forever?",
                     font::body, tone::fg);
        font::middle(fb, middle, 161, "Connect the USB cable. On your computer, open", font::small, tone::grey);
        font::middle(fb, middle, 182, "xy-forever.trappar.com/tutorial", font::body, tone::fg);
    }
    if (inside && t.linked) return; // (no button does anything then)
    ui::label(fb, 0, inside ? "end" : t.first ? "skip" : "back");
}
}

void draw(uint16_t* fb, State& t, const ui::Chrome& menu_chrome) {
    if (waits(t)) return draw_waiting(fb, t);
    ui::Chrome chrome; // of what the real pages say only the battery, and its own mark
    chrome.version = menu_chrome.version;
    chrome.image = menu_chrome.image;
    chrome.battery = menu_chrome.battery;
    chrome.usb = chrome.mtp = chrome.hollow = chrome.mtp_hollow = chrome.alarm = false;
    chrome.activity = chrome.power = 0;
    chrome.tutorial = true;
    menu::draw(fb, t.practice->menu, 0, &chrome);
    if (t.stage == asks) ui::question(fb, "Do you want to end the tutorial?", "To end it, press STOP again.");
}
}}
