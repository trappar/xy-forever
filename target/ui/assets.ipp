// Part of frame.cpp: the font and the small shapes, which the image holds deflated. They are unpacked once, before the
// first picture that needs them: drawing asks for it, and crash_on (key_ui_crash.ipp), as a crash screen must not.
namespace {
#include "font_data.ipp"
#include "shapes.ipp"

struct FontAssets { // font_tables.py's order
    uint8_t body_glyphs[96 * 8], small_glyphs[96 * 8], tiny_glyphs[96 * 8], pixels[font_pixels_bytes];
};
struct ShapeAssets { // menu_shapes.py's order
    uint16_t table[shape_count][3], rows[shape_row_count];
    uint8_t pixels[shape_pixel_bytes], picture_dots[picture_dot_bytes], picture_rest[30];
};
struct UiAssets {
    ShapeAssets shapes;
    FontAssets font;
};
static_assert(sizeof(FontAssets) == font_data_bytes, "font_tables.py's layout");
static_assert(sizeof(ShapeAssets) - shapes_bytes < alignof(ShapeAssets), "menu_shapes.py's layout");

namespace zip = xyf_core::zip;
#if defined(__ADSPBLACKFIN__)
static_assert(sizeof(UiAssets) <= XYF_UI_ASSETS_END - XYF_UI_ASSETS_BEGIN, "the assets' room");
inline UiAssets& ui_assets() { return *XYF_PTR(UiAssets*, XYF_UI_ASSETS_BEGIN); }
// Work memory: the practice tables', which the tutorial fills only when it opens, long after the first picture.
static_assert(sizeof(zip::InflateWorkspace) <= XYF_TUTORIAL_END - XYF_TUTORIAL_BEGIN, "the work memory's room");
inline zip::InflateWorkspace& inflate_work() { return *XYF_PTR(zip::InflateWorkspace*, XYF_TUTORIAL_BEGIN); }
#else
UiAssets assets_here;
zip::InflateWorkspace work_here;
inline UiAssets& ui_assets() { return assets_here; }
inline zip::InflateWorkspace& inflate_work() { return work_here; }
#endif

// inflate_raw reads and writes only inside the sizes it is given.
bool read_packed(void* from, xyf_core::U32 offset, uint8_t* out, xyf_core::U32 count) {
    const uint8_t* const in = static_cast<const uint8_t*>(from) + offset;
    for (uint32_t i = 0; i != count; ++i) out[i] = in[i];
    return true;
}
bool write_unpacked(void* to, const uint8_t* in, xyf_core::U32 count) {
    uint8_t*& at = *static_cast<uint8_t**>(to);
    for (uint32_t i = 0; i != count; ++i) *at++ = in[i];
    return true;
}
__attribute__((noinline)) bool unpack(const uint8_t* packed, uint32_t packed_bytes, void* to, uint32_t bytes) {
    zip::Extraction done;
    const zip::Reader reader = {const_cast<uint8_t*>(packed), packed_bytes, read_packed};
    const zip::Sink sink = {&to, write_unpacked};
    return zip::inflate_raw(reader, 0, packed_bytes, bytes, inflate_work(), sink, done) == zip::Status::ok;
}
uint32_t unpacked XYF_BOOT_ZERO = 0; // (empty after a start without a restart too)
#if !defined(__bfin__)
uint32_t packed_lost = 0; // (host only: this many bytes of each array are missing)
#else
const uint32_t packed_lost = 0;
#endif
__attribute__((noinline)) void unpack_assets() {
    unpacked = 1;
    UiAssets& a = ui_assets();
    if (unpack(shapes_deflated, sizeof(shapes_deflated) - packed_lost, &a.shapes, shapes_bytes) &&
        unpack(font_data_deflated, sizeof(font_data_deflated) - packed_lost, &a.font, font_data_bytes))
        return;
    // All glyphs and shapes empty: pages without text, while the menu, its keys and USB go on.
    for (uint32_t i = 0; i != sizeof(a); ++i) reinterpret_cast<uint8_t*>(&a)[i] = 0;
}
inline void need_assets() {
    if (!unpacked) unpack_assets();
}
}
void prepare_assets() { need_assets(); }
#if !defined(__bfin__)
void assets_again(uint32_t lost) {
    packed_lost = lost;
    unpacked = 0;
}
#endif
