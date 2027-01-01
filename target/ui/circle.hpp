#ifndef XYF_CIRCLE_HPP
#define XYF_CIRCLE_HPP
#include <stdint.h>
#include "ui/frame.hpp"
// A filled circle with soft edges at any place between pixels, for drawings (frame.hpp round: corners of whole pixels up
// to 4). Lengths in 1/16 px, a pixel's middle at 16 * x + 8. Never for a picture made of dots: those keep their grid
// (frame.hpp light). Header-only: it takes no memory where nothing draws one.
namespace xyf { namespace ui {
static inline void circle(uint16_t* fb, int x, int y, int r, gfx::Color c) {
    // A pixel is covered by how far inside the edge its middle is: d from the centre, whole within r - 1/2 px, not from
    // r + 1/2 px on, and (out^2 - d^2) / (out^2 - in^2) between, which needs no root.
    const int half = 8, out = r + half, in = r > half ? r - half : 0;
    const uint32_t edge = uint32_t(out * out), per = scale(1u << 16, 1, uint32_t(out * out - in * in));
    // Clip once. The first column and row are pixels, the far edges still in sixteenths.
    int left = (x - out) >> 4, top = (y - out) >> 4;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    const int right = x + out < 16 * gfx::width ? x + out : 16 * gfx::width,
              bottom = y + out < 16 * gfx::height ? y + out : 16 * gfx::height;
    for (int px = left; px * 16 < right; ++px)
        for (int py = top; py * 16 < bottom; ++py) {
            const int dx = px * 16 + half - x, dy = py * 16 + half - y;
            const uint32_t d = uint32_t(dx * dx + dy * dy);
            if (d >= edge) continue;
            const uint32_t covered = (edge - d) * per >> 8;
            uint16_t& p = fb[(gfx::width - 1 - px) * gfx::column_stride + py];
            p = covered >= 256u ? c : mixed(p, c, covered);
        }
}
}}
#endif
