#ifndef XYF_FRAME_HPP
#define XYF_FRAME_HPP
#include <stdint.h>
#include "ui/gfx.hpp"
#include "ui/pages.hpp"
// What the menu's pages are drawn with: text, rounded boxes, the small shapes, the top bar, the status box, the labels
// over m1 to m4, and the pages that only say something (a picture in dots over centred text). Text is Inter
// (third_party/inter), rasterised at three sizes by scripts/gen/font_tables.py; the shapes and pictures are
// scripts/gen/menu_shapes.py's. Same rules as gfx: full repaint, integers only, no stock calls, no divide or memset.
namespace xyf { namespace ui {
// amber: the next boot changes it. red: it deletes something, or something is wrong. Nothing else has a colour.
namespace tone {
static const gfx::Color fg = 0xf79e, grey = 0x9cf3, dim = 0x5aeb, line = 0x39e8, fill = 0x4228, amber = 0xfda6,
                        red = 0xfb0c, chip = 0xb596, info = 0x73ae, unlit = 0x2945,
                        dim_amber = 0x8ac2, // the progress screen's pulsing dot at its darkest
    band = 0xef5d, ink = 0x18c3, soft = 0x52cb; // the tutorial's light band, and what stands on it
}
namespace font {
enum Face : uint32_t { body = 0, small = 1, tiny = 2 };   // 18, 13 and 11 px
// Pixel width of s in face (0: none).
int width(const char* s, Face face);
// s, or into out (text_bytes) when it is wider than max: cut in the middle ("Open-XY 0.0...ld 14"), so that a version
// or a number at the end stays.
static const uint32_t text_bytes = 96;
const char* fit(char* out, const char* s, Face face, int max);
// s with its baseline at y from x, in fg over bg (the pixels under the text must be bg: the edges blend into it).
// Returns the end x. Only the overload with a width limit needs room to fit the text (max > 0).
int draw(uint16_t* fb, int x, int y, const char* s, Face face, gfx::Color fg, gfx::Color bg = gfx::black);
int draw(uint16_t* fb, int x, int y, const char* s, Face face, gfx::Color fg, gfx::Color bg, int max);
// The same with its right end at x (returns its left end), or its middle.
int right(uint16_t* fb, int x, int y, const char* s, Face face, gfx::Color fg, gfx::Color bg = gfx::black, int max = 0);
void middle(uint16_t* fb, int x, int y, const char* s, Face face, gfx::Color fg, gfx::Color bg = gfx::black,
            int max = 0);
// s (0: none) wrapped at its spaces to max px, in k lines from y, 16 px apart (the body face's 22); the last one ends in
// an ellipsis when there is more. A word wider than a line is broken.
void paragraph(uint16_t* fb, int x, int y, const char* s, int max, uint32_t k, gfx::Color fg, Face face = small);
#if !defined(__bfin__)
// (host only) for the previews' checks: the texts cut to fit or past the screen's edge; the status texts too long for
// the body face; the texts that touch another one since the last clear (page_start).
extern uint32_t cuts, small_lines, touches;
#endif
}
// A dot between two facts ("synth . 1.2.0"), and the ellipsis, in a text: bytes UTF-8 never has, or the font's own.
static const char middle_dot[] = "\xfe", ellipsis_text[] = "\x7f";
// The screen black (what every page starts with).
void page_start(uint16_t* fb);
// A box w x h px with round corners (r 1 to 4) over what is there; outline: its edge only, black inside.
void round(uint16_t* fb, int x, int y, int w, int h, gfx::Color c, int r = 3);
void outline(uint16_t* fb, int x, int y, int w, int h, gfx::Color c, int r = 3);
// fg over bg at w of 256.
gfx::Color mixed(gfx::Color bg, gfx::Color fg, uint32_t w);
// The small shapes (shapes.ipp, in its order), blended over what is there.
enum Shape : uint32_t {
    shape_logo = 0, // 50 x 28: Home's
    shape_firmware, // 17 x 17: the sections' icons
    shape_packs,
    shape_mods,
    shape_settings,
    shape_box, // 15 x 15: a row's state. A box where any number can be on, a ring where one can
    shape_box_on,
    shape_ring,
    shape_ring_on,
    shape_bad, // can't be used: a "!"
    shape_bad_ring,
    shape_bad_on, // on, and something is wrong with it
    shape_x,      // the next boot deletes it
    shape_check,
    shape_arrow,
    shape_chevron
};
void shape(uint16_t* fb, Shape s, int x, int y, gfx::Color c);
// The top bar of a page, on a black screen: its title, one fact at the right (detail, 0: none; bad: in red), the marks.
void head(uint16_t* fb, const char* title, const char* detail, bool bad, const Chrome* chrome, bool shift);
// Home's: the logo; the marks unless bare.
void home_head(uint16_t* fb, const Chrome* chrome, bool shift, bool bare);
// The label over m1 to m4 (i 0..3; 0 or "": none), a count beside it. lit: on a light box, as the band.
void label(uint16_t* fb, uint32_t i, const char* text, gfx::Color c = tone::fg, uint32_t count = 0, bool lit = false);
// The status box above the labels (y 169 to 190). Its page shows nothing else there.
enum Says : uint32_t { says_wrong = 0, says_info, says_busy };
void notice(uint16_t* fb, const char* text, Says kind);
// The tutorial's two texts (tutorial.hpp). The light band, in the status box's place: what to do, and the control to use when
// the text names one. The tip, a light box beside what it explains: the selected row of Home, the selected item of a list,
// the whole list, or the page (menu_view.cpp puts it there).
enum Control : uint8_t {
    control_turn = 0,
    control_push,
    control_button,
    control_play,
    control_none
}; // knob, button, PLAY
enum About : uint8_t { about_row = 0, about_item, about_list, about_page };
struct Band {
    uint8_t control, number, step, steps; // number: the knob's or the button's; step of steps
    const char *says, *tip; // tip 0: none
    uint8_t about;
    bool white; // a moment after a press it didn't ask for
};
void band(uint16_t* fb, const Band& b);
// The tip's box, 22 px high, its top left at x, y. Its point: at its left, at its top, or none.
enum Point : uint8_t { point_left = 0, point_up, point_none };
static inline int tip_width(const char* text) { return font::width(text, font::body) + 16; }
void tip(uint16_t* fb, int x, int y, const char* text, Point point);
// PLAY's triangle, 8 x 9 px, around x, y.
void play_sign(uint16_t* fb, int x, int y, gfx::Color c);
// The OP-XY from above, 275 x 98 px from x, y, with what the page is about lit: the first two knobs and the four buttons, or
// PLAY and the power switch, both named.
enum Lit : uint32_t { lit_menu = 0, lit_power };
void op_xy(uint16_t* fb, int x, int y, Lit lit);
// The pictures in dots. Those before picture_wrong move (light). usb: a computer and the OP-XY, a click that connects
// them; ask: the same, the computer knocks; wait: a heartbeat; wrong: the chip in red with a "!"; same: an equals sign; done:
// a check.
enum Picture : uint32_t {
    picture_packs = 0,
    picture_mods,
    picture_firmware,
    picture_usb,
    picture_ask,
    picture_wait,
    picture_wrong,
    picture_same,
    picture_done
};
// An empty page: the picture, what is missing, and where it comes from (says, then the address; 0: nowhere). boxed: the status box
// shows.
void empty_page(uint16_t* fb, Picture p, const char* title, const char* says, const char* site, bool boxed);
// Its parts: the picture with its top at y; what to do, then the address, centred together.
void picture(uint16_t* fb, Picture p, int y);
void pair(uint16_t* fb, int y, const char* says, const char* site);
// A message: the picture, what is so, why, and what to do next (0: nothing), an address after it (0: none).
void message(uint16_t* fb, Picture p, const char* title, const char* why, const char* next = 0, const char* site = 0);
// The rule for every picture made of dots: a dot never leaves the grid nor changes its shape. What moves is the light:
// dots fade in and out where they are.
// Whether the page drawn last (page_start) has a picture that moves. light: that picture at ms on fb, which holds the page:
// only the dots whose shade differs from fb's are drawn; the columns they are in. A new picture: its function and its
// loop, in frame.cpp's list.
bool moves();
gfx::Span light(uint16_t* fb, uint32_t ms);
// Whether two buffers that hold the page show that picture in the same light.
bool same_light(const uint16_t* a, const uint16_t* b);
// The USB and MTP marks of that page again, filled or hollow (they blink while a computer works); their columns.
gfx::Span host_marks(uint16_t* fb, bool usb_hollow, bool mtp_hollow);
extern const char website[], product_name[];
static const char mods_website[] = "open-xy.com";
// A key held (the Uninstall page's m2): a red box in the status box's place that fills with the time, held ms of total.
// h: what fb holds of it (on 0: nothing); only the columns that filled since are drawn: the ones it returns.
struct Hold {
    uint16_t on, full, part;  // full: columns filled; part: how much of the next one is, of 16
    uint16_t under[24];       // that column without it
};
gfx::Span hold_bar(uint16_t* fb, const char* text, uint32_t held, uint32_t total, Hold& h);
// The same for PLAY held on the tutorial's band, which darkens as it fills.
gfx::Span band_fill(uint16_t* fb, uint32_t held, uint32_t total, Hold& h);
// A message as a page of its own: its title in the top bar, back and yes: m1's and m4's labels (0: none).
void draw_message(uint16_t* fb, const char* heading, Picture p, const char* title, const char* why, const char* next,
                  const Chrome* chrome, const char* back, const char* yes = 0);
// B's crash screen: the title, the line (what to do), then `count` (at most 5) codes in grey, one a row.
void draw_crash(uint16_t* fb, const char* title, const char* line, const char* const* codes, uint32_t count,
                const Chrome* chrome);
// a start's long storage check, whose length nobody knows: a light that moves on (light, picture_wait).
void draw_checking(uint16_t* fb);
static const char checking_line[] = "This can take a moment after a power cut or file transfer.";
// a first start whose install page has not connected yet: what to do, a moving light (light, picture_usb), m4's way on
// without a computer. The page's button has that name (web/src/pages/install.tsx CONNECT).
void draw_waiting(uint16_t* fb, const Chrome* chrome);
extern const char setup_title[];
static const char waiting_line[] = "Go back to the install page and click Connect.", waiting_skip[] = "skip connecting";
// the screen B leaves for the OS: the logo, "starting <what>" centred under it.
void draw_starting(uint16_t* fb, const char* what, const char* stays); // stays: the startup firmware, not what starts
// the logo alone in the middle at y (About, the starting screen).
void big_logo(uint16_t* fb, int y);
// the Dots design's dot, 6 x 6 px with its corners cut, top left at x, y: the progress screen's grid.
static const int dot_px = 6;
void dot(uint16_t* fb, int x, int y, gfx::Color c);
// a title as the screen shows it (one case rule): s into out (bytes, cut) with its first word lowercased when
// it is a plain capitalised word ("Applying"; not "OS", "Open-XY", "USB:"), and without its trailing periods.
const char* plain(char* out, uint32_t bytes, const char* s);
}}
#endif
