// The WA2000's scope skin in VR (user 2026-12-02: "the walther's original skin on that, the green and the little
// arrow"): the game's own sniper overlay, export\frontend\WpnScope.bin (an Apt movie, its art on two DXT5 pages:
// TexturePage0 256x256, a quarter of the lens's ring (its middle clear, a teal rim, a green band, black past it),
// the movie mirrors it four ways; TexturePage1 64x64, the reticle's pieces, the arrow 16x16 at (24, 32): the rect
// table before the first page, NOTES 2026-12-02). Read from the user's disc at run time and laid out here as one
// square picture for the lens (vulkan.cpp's filter pass, t3): the ring whole, the reticle (below) over it.
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "core/log.h"

namespace weapons {
bool DiscFile(const std::string& path, std::vector<uint8_t>& out);  // weapons.cpp: a file from the disc
}

namespace game {
namespace {

// a DXT5 page into RGBA rows
std::vector<uint8_t> Dxt5(const uint8_t* p, uint32_t w, uint32_t h) {
    std::vector<uint8_t> out(size_t(w) * h * 4);
    auto c565 = [](uint32_t c, uint8_t* o) {
        o[0] = uint8_t(((c >> 11) & 31) * 255 / 31), o[1] = uint8_t(((c >> 5) & 63) * 255 / 63), o[2] = uint8_t((c & 31) * 255 / 31);
    };
    for (uint32_t by = 0; by < h / 4; by++)
        for (uint32_t bx = 0; bx < w / 4; bx++, p += 16) {
            uint32_t a[8] = {p[0], p[1]};
            if (a[0] > a[1])
                for (int i = 1; i < 7; i++) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
            else {
                for (int i = 1; i < 5; i++) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5;
                a[6] = 0, a[7] = 255;
            }
            uint64_t abits = 0;
            for (int i = 0; i < 6; i++) abits |= uint64_t(p[2 + i]) << (8 * i);
            uint32_t c0 = p[8] | p[9] << 8, c1 = p[10] | p[11] << 8;
            uint32_t cb = p[12] | p[13] << 8 | p[14] << 16 | uint32_t(p[15]) << 24;
            uint8_t col[4][3];
            c565(c0, col[0]);
            c565(c1, col[1]);
            for (int k = 0; k < 3; k++) {
                col[2][k] = uint8_t((2 * col[0][k] + col[1][k]) / 3);
                col[3][k] = uint8_t((col[0][k] + 2 * col[1][k]) / 3);
            }
            for (int i = 0; i < 16; i++) {
                uint8_t* o = &out[((size_t(by) * 4 + i / 4) * w + bx * 4 + i % 4) * 4];
                std::memcpy(o, col[(cb >> (2 * i)) & 3], 3);
                o[3] = uint8_t(a[(abits >> (3 * i)) & 7]);
            }
        }
    return out;
}

// a page by its name: its header 0x44 before the name (its width and height 0x0C and 0x08 before it), its pixels
// 0x80 after the header
bool Page(const std::vector<uint8_t>& d, const char* name, uint32_t want, std::vector<uint8_t>& rgba) {
    const size_t n = std::strlen(name);
    for (size_t at = 0x44; at + n < d.size(); at++) {
        if (std::memcmp(&d[at], name, n) != 0 || d[at + n] != 0) continue;
        uint32_t w, h;
        std::memcpy(&w, &d[at - 0x0C], 4);
        std::memcpy(&h, &d[at - 0x08], 4);
        const size_t data = at - 0x44 + 0x80;
        if (w != want || h != want || data + size_t(w) * h > d.size()) return false;
        rgba = Dxt5(&d[data], w, h);
        return true;
    }
    return false;
}

}  // namespace

// the reticle, as the game's scope shows it (user 2026-12-02: a screenshot of the original, "place them exactly as
// they are here, right down to the pixel"): measured off it (its pixels, the scope's circle there centre 358.8 359.8,
// radius 319.3: the lens's edge), each mark's box at the dark's half-way (NOTES 2026-12-02). In that screenshot's
// pixels; drawn black at 0.9
namespace {
struct Rect { float x0, y0, x1, y1; };  // edges
struct Tri { float ax, ay, bx, by, cx, cy; };
constexpr float kRefX = 358.8f, kRefY = 359.8f, kRefR = 319.3f;
// the horizontal line's halves, the tall ticks on it, the small ticks between (four a gap), the vertical line below
const Rect kRects[] = {
    {101.5f, 362.5f, 264.5f, 366.5f}, {453.5f, 362.5f, 611.5f, 366.5f},                    // the line's halves
    {272.5f, 362.5f, 276.5f, 386.5f}, {310.5f, 362.5f, 315.5f, 386.5f},                    // tall ticks, left
    {399.5f, 362.5f, 405.5f, 386.5f}, {438.5f, 362.5f, 444.5f, 386.5f},                    // and right
    {281.5f, 369.5f, 284.5f, 379.5f}, {288.5f, 369.5f, 291.5f, 379.5f}, {295.5f, 369.5f, 298.5f, 379.5f},
    {302.5f, 369.5f, 305.5f, 379.5f}, {320.5f, 369.5f, 323.5f, 379.5f}, {327.0f, 369.5f, 330.0f, 379.5f},
    {334.5f, 369.5f, 337.5f, 379.5f}, {341.0f, 369.5f, 344.0f, 379.5f}, {371.5f, 369.5f, 374.5f, 379.5f},
    {378.5f, 369.5f, 381.5f, 379.5f}, {385.5f, 369.5f, 388.5f, 379.5f}, {392.5f, 369.5f, 395.5f, 379.5f},
    {410.5f, 369.5f, 413.5f, 379.5f}, {417.0f, 369.5f, 420.0f, 379.5f}, {423.5f, 369.5f, 426.5f, 379.5f},
    {430.5f, 369.5f, 433.5f, 379.5f},                                                      // small ticks
    {355.0f, 510.0f, 358.5f, 657.0f},                                                      // the vertical line
    // the rangefinder: its ticks (tall and short in turn), the straight line under its curve
    {141.5f, 477.5f, 145.5f, 498.5f}, {163.5f, 491.5f, 166.5f, 500.5f}, {183.5f, 473.5f, 188.5f, 493.5f},
    {206.5f, 485.5f, 209.5f, 495.5f}, {225.5f, 465.5f, 231.5f, 485.5f}, {247.5f, 474.5f, 250.5f, 485.5f},
    {267.5f, 452.5f, 271.5f, 473.5f}, {290.5f, 460.5f, 293.5f, 471.5f}, {310.5f, 435.5f, 315.5f, 456.5f},
    {142.5f, 518.5f, 308.5f, 522.5f},
};
// the three triangles down the middle, pointing up
const Tri kTris[] = {
    {358.0f, 404.0f, 351.8f, 417.8f, 364.6f, 417.8f},
    {358.0f, 446.0f, 351.8f, 459.8f, 364.6f, 459.8f},
    {358.0f, 487.0f, 351.8f, 500.8f, 364.6f, 500.8f},
};
// the "^" at the middle (two strokes from its tip) and the rangefinder's curve (its middle, every 8 px across)
const float kCaret[][2] = {{350.6f, 377.0f}, {358.2f, 361.6f}, {365.8f, 377.0f}};
constexpr float kCaretW = 2.6f;
const float kCurve[][2] = {{143.5f, 510.5f}, {153, 509.5f}, {161, 509.0f}, {169, 508.5f}, {177, 507.5f}, {185, 506.6f},
                           {193, 506.0f}, {201, 504.5f}, {209, 503.0f}, {217, 501.5f}, {225, 500.0f}, {233, 498.0f},
                           {241, 496.0f}, {249, 494.0f}, {257, 491.5f}, {265, 489.0f}, {273, 487.0f}, {281, 484.0f},
                           {289, 481.0f}, {297, 478.0f}, {305, 475.0f}, {313, 471.6f}, {317.5f, 469.8f}};
constexpr float kCurveW = 2.6f;

float SegDist(float px, float py, const float* a, const float* b) {
    float dx = b[0] - a[0], dy = b[1] - a[1];
    float t = ((px - a[0]) * dx + (py - a[1]) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float ex = a[0] + dx * t - px, ey = a[1] + dy * t - py;
    return std::sqrt(ex * ex + ey * ey);
}
}  // namespace

// the lens's picture, BGRA, size square (false: no such file or not as expected; the lens keeps its plain look)
bool VrScopeSkin(std::vector<uint8_t>& bgra, uint32_t& size) {
    std::vector<uint8_t> d, ring, bits;
    // (a raw string: an edit once left "export\frontend..." with single backslashes, \f a form feed, and no file found)
    if (!weapons::DiscFile(R"(export\frontend\WpnScope.bin)", d)) {
        LOGR("vr scope: no WpnScope.bin on the disc");
        return false;
    }
    if (!Page(d, "TexturePage0", 256, ring) || !Page(d, "TexturePage1", 64, bits)) {
        LOGR("vr scope: WpnScope.bin's pages not as expected (%zu bytes)", d.size());
        return false;
    }
    constexpr uint32_t kSize = 1024, kHalf = kSize / 2;
    size = kSize;
    bgra.assign(size_t(kSize) * kSize * 4, 0);
    // the ring: the page is its upper right quarter, the middle at the page's lower left corner (2 texels a page's)
    for (uint32_t y = 0; y < kSize; y++)
        for (uint32_t x = 0; x < kSize; x++) {
            uint32_t dx = (x >= kHalf ? x - kHalf : kHalf - 1 - x) / 2, dy = (y >= kHalf ? y - kHalf : kHalf - 1 - y) / 2;
            const uint8_t* s = &ring[(size_t(255 - dy) * 256 + dx) * 4];
            uint8_t* o = &bgra[(size_t(y) * kSize + x) * 4];
            o[0] = s[2], o[1] = s[1], o[2] = s[0], o[3] = s[3];
        }
    // the reticle over it: the screenshot's circle on the lens's edge (vulkan.cpp samples 0.5 ± 0.45 across it), each
    // mark over its own texels only, each texel's cover from 4 x 4 samples (the most of any mark's)
    const float k = 0.45f * kSize / kRefR;
    std::vector<uint8_t> cover(size_t(kSize) * kSize, 0);
    auto mark = [&](float x0, float y0, float x1, float y1, auto inside) {
        const int tx0 = std::max(0, int(std::floor((x0 - kRefX) * k + kHalf)) - 1);
        const int tx1 = std::min(int(kSize) - 1, int(std::ceil((x1 - kRefX) * k + kHalf)) + 1);
        const int ty0 = std::max(0, int(std::floor((y0 - kRefY) * k + kHalf)) - 1);
        const int ty1 = std::min(int(kSize) - 1, int(std::ceil((y1 - kRefY) * k + kHalf)) + 1);
        for (int y = ty0; y <= ty1; y++)
            for (int x = tx0; x <= tx1; x++) {
                int in = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++)
                        in += inside(kRefX + (x + (sx + 0.5f) / 4 - kHalf) / k, kRefY + (y + (sy + 0.5f) / 4 - kHalf) / k);
                uint8_t& c = cover[size_t(y) * kSize + x];
                c = std::max<uint8_t>(c, uint8_t(in));
            }
    };
    for (const Rect& r : kRects)
        mark(r.x0, r.y0, r.x1, r.y1, [&](float x, float y) { return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1; });
    for (const Tri& t : kTris)
        mark(std::min({t.ax, t.bx, t.cx}), std::min({t.ay, t.by, t.cy}), std::max({t.ax, t.bx, t.cx}),
             std::max({t.ay, t.by, t.cy}), [&](float x, float y) {
                 auto side = [&](float ax, float ay, float bx, float by) { return (bx - ax) * (y - ay) - (by - ay) * (x - ax); };
                 float s0 = side(t.ax, t.ay, t.bx, t.by), s1 = side(t.bx, t.by, t.cx, t.cy), s2 = side(t.cx, t.cy, t.ax, t.ay);
                 return (s0 >= 0 && s1 >= 0 && s2 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0);
             });
    auto stroke = [&](const float* p0, const float* p1, float width) {
        const float hw = width / 2;
        mark(std::min(p0[0], p1[0]) - hw, std::min(p0[1], p1[1]) - hw, std::max(p0[0], p1[0]) + hw,
             std::max(p0[1], p1[1]) + hw, [&](float x, float y) { return SegDist(x, y, p0, p1) <= hw; });
    };
    for (int i = 0; i < 2; i++) stroke(kCaret[i], kCaret[i + 1], kCaretW);
    for (size_t i = 0; i + 1 < sizeof(kCurve) / sizeof(kCurve[0]); i++) stroke(kCurve[i], kCurve[i + 1], kCurveW);
    for (size_t i = 0; i < cover.size(); i++) {
        if (!cover[i]) continue;
        const uint32_t a = uint32_t(cover[i] * 0.9f * 255 / 16 + 0.5f);
        uint8_t* o = &bgra[i * 4];
        // black over, straight alpha: the colour is the ring's share of what's left, weighted by its own alpha (its
        // clear middle's colour, teal at alpha 0, came through at the lines' soft edges as a cyan fringe)
        const uint32_t ob = o[3] * (255 - a) / 255, out = a + ob;
        for (int c = 0; c < 3; c++) o[c] = uint8_t(out ? o[c] * ob / out : 0);
        o[3] = uint8_t(out);
    }
    LOGR("vr scope: the game's sniper skin read (WpnScope.bin, %zu bytes), its reticle drawn", d.size());
    return true;
}

}  // namespace game
