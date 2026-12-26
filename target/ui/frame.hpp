#ifndef XYF_FRAME_HPP
#define XYF_FRAME_HPP
#include <stdint.h>
#include "ui/gfx.hpp"
#include "ui/pages.hpp"
// The redesigned menu's frame: the OP-XY's own look. A header (home: the logo; a page: its title), a divider,
// a right-aligned detail (a budget, or why the menu cannot boot), the page as columns of rows (each as wide as its
// longest entry, a list with room for its dots; knob n moves column n and its selection takes that knob's shade), one
// line at the bottom, and the m1-m4 labels under it. Text is Inter (third_party/inter), rasterised at three sizes by scripts/gen/font_tables.py.
// Same rules as gfx: full repaint, integers only, no stock calls, no divide or memset.
namespace xyf { namespace ui {
namespace font {
enum Face : uint32_t { body = 0, small = 1, tiny = 2 };   // 18, 13 and 11 px
// Pixel width of s in face (0: none).
int width(const char* s, Face face);
// s with its baseline at y from x, in fg over bg (the pixels under the text must be bg: the edges blend into it).
// max > 0: cut to fit max px, with an ellipsis. Returns the end x.
int draw(uint16_t* fb, int x, int y, const char* s, Face face, gfx::Color fg, gfx::Color bg, int max = 0);
#if !defined(__bfin__)
extern uint32_t cuts; // (host only): the texts draw() cut to fit, for the previews' fit check
#endif
}
// The prototype's colours (RGB565).
namespace tone {
static const gfx::Color fg = 0xf79e, dim = 0x8c51, label = 0x7bef, ro = 0xad55, accent = 0xfcc3, outline = 0xdedb,
                        dark = 0x39c7, mid = 0x5aec, light = 0xef5d, divider = 0x39e8, rail = 0x39c7, track = 0x2945,
                        band = 0x2104, band_fill = 0x4a49,
                        dim_accent = 0x7a61; // the blinking dot's other phase (accent at half)
}
// The check mark (✓) in a text: a byte UTF-8 never has, drawn as the font's check mark (scripts/gen/font_tables.py).
static const char check_mark[] = "\xff";
// A cell: a row's name in a list column, or its value in a value column.
enum CellFlag : uint32_t {
    cell_dot = 1,      // an orange dot after it: the next boot changes it (or something under it)
    cell_accent = 2,   // its text in accent
    cell_dim = 4,      // its text grey: it can't be used now
    cell_turnable = 8, // a value its column's knob turns: lit on the selected row
    cell_count = 16    // a value: the orange count pill of `count`, not text
};
struct Cell { // 8 bytes: a page's cells live on the stack while it draws
    const char* text;
    uint16_t flags, count;
};
// A column: a list (its rows; knob n moves the selection) or the values of the list before it (selected: that
// list's row). Column i belongs to knob i + 1.
struct Column {
    const Cell* cells;
    uint32_t count, selected;
    bool list;
};
static const uint32_t max_columns = 4;
struct Frame {
    const char* title;            // 0: the logo (home, with its taller header)
    const char* detail;           // right-aligned in the header (0: none); detail_bad: in accent
    bool detail_bad, shift;       // shift: SHIFT is held (the mark; the labels are its)
    bool no_marks;                // the header without its marks, the shift mark included (a storage wait)
    const Column* columns;
    uint32_t column_count;
    const char* empty;            // a list with no rows says this instead
    const char* line;             // the bottom line (a note, in accent), else foot (grey, the small face)
    const char* foot;
    const char* labels[4];        // m1-m4
    uint32_t lit;                 // bit i: labels[i] is an action (white), else grey
    const Chrome* chrome;         // the marks; the activity takes the bottom line before all else
    int* list_keep; // 0, or the list column's width kept between frames: it never narrows (the Content page's
                    // values stay put while file names give way to pack names)
};
static const int frame_rows_top_home = 49, frame_rows_top = 28, frame_row_h = 23, frame_rows_end = 190;
static const int note_base = 187; // the bottom line's text (a note or the foot): clear of the rows, near the labels
// The rows a list shows at once (7 on home, under its logo, 8 on a page).
uint32_t frame_rows(const Frame& f);
// f with its title and chrome and nothing else: the caller sets what its page shows, then draw_frame.
void blank_frame(Frame& f, const char* title, const Chrome* chrome);
void draw_frame(uint16_t* fb, const Frame& f);
// The right edge of f's detail: left of the marks that are on, else the header's own.
int detail_right(const Frame& f);
// holding m4 (the guide's undo or uninstall prompt) over the page drawn: the page dimmed, a dark band with the title filling
// from the left (done of steps), an orange x, the line under it (sub) and m4's label.
void draw_hold(uint16_t* fb, const char* title, const char* sub, const char* label, uint32_t done, uint32_t steps);
// a question (the trust question: "ALLOW THIS COMPUTER?"): the screen black, the same band with its title, two grey lines under
// it, m1's answer (no) and m4's (yes) both lit.
void draw_ask(uint16_t* fb, const char* title, const char* sub, const char* sub2, const char* no, const char* yes);
// a message in the frame (a fault: "can't start", an uninstall's end): the title (its first letter
// lowercased), up to 7 lines one a row, empty ones skipped (a long one in the small face, cut to fit), the foot in grey at the bottom.
// back: m1's label (0: none).
void draw_lines(uint16_t* fb, const char* title, const char* const* lines, uint32_t count, const char* foot,
                const Chrome* chrome, const char* back = 0);
// B's crash screen: the title, then the cause and the fault address in the largest type (`cause`, `at`; `name`
// under the cause in the body face), `count` (at most 4) lines in the body face, the foot in grey at the bottom.
void draw_crash(uint16_t* fb, const char* title, const char* cause, const char* name, const char* at,
                const char* const* lines, uint32_t count, const char* foot, const Chrome* chrome);
// a start's long storage check, whose length nobody knows: the title, the line, and a row of dots with the one at step
// (from 0, round and round) lit.
void draw_checking(uint16_t* fb, uint32_t step);
static const char checking_line[] = "This can take a moment after a power cut or file transfer.";
// a first start whose install page has not connected yet: what to do, the same moving dot (a step every waiting_ms, a
// power of two), m4's way on without a computer. The page's button has that name (web/src/pages/install.tsx CONNECT).
void draw_waiting(uint16_t* fb, uint32_t step, const Chrome* chrome);
static const uint32_t waiting_ms = 256;
static const char waiting_line[] = "Go back to the install page and click Connect.", waiting_skip[] = "skip connecting";
// the screen B leaves for the OS: the logo, "starting <what>" centred under it, a grey line under that (why).
void draw_starting(uint16_t* fb, const char* what, const char* why);
// the Dots design's dot, 6 x 6 px with its corners cut, top left at x, y: the progress screen's grid, and what
// blinks while the menu waits (tone::accent and tone::dim_accent, about every 0.5 s).
static const int dot_px = 6;
void dot(uint16_t* fb, int x, int y, gfx::Color c);
// s into out (bytes) with its first letter lowercased (not "OS ...": a capital after it), the redesign's text.
const char* lower_first(char* out, uint32_t bytes, const char* s);
// a message as the screen shows it (one case rule): s into out (bytes, cut) with its first word lowercased when
// it is a plain capitalised word ("Failed:", "Settings"; not "OS", "Open-XY", "USB:"), and without its trailing
// periods ("." and "..."). The frame's bottom line and foot, the message lines, the bands' lines and the starting
// screen's line go through it.
const char* plain(char* out, uint32_t bytes, const char* s);
}}
#endif
