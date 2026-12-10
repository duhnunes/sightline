// Tests for the on-screen layout geometry (src/layout.cpp).
// Build/run: tests\run_layout_test.cmd

#include "layout.h"

#include <cmath>
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) { std::printf("FAIL %s\n", msg); ++g_fail; }          \
        else std::printf("ok   %s\n", msg);                                \
    } while (0)

static bool eq(float a, float b) { return std::fabs(a - b) < 1e-3f; }

int main()
{
    using namespace sl::layout;
    const float W = 1920, H = 1080;

    // --- conversions (file y grows downwards: verified in ATS 1.62) ---
    Normalized left{0.0f, 0.0f, 0.5f, 1.0f};
    Rect r = to_screen(left, W, H);
    CHECK(eq(r.x0, 0) && eq(r.x1, 960) && eq(r.y0, 0) && eq(r.y1, 1080), "full-height left half");
    Normalized mirror{0.75f, 0.75f, 0.25f, 0.25f}; // bottom-right corner
    r = to_screen(mirror, W, H);
    CHECK(eq(r.x0, 1440) && eq(r.y0, 810) && eq(r.y1, 1080), "y grows downwards");
    Normalized back = to_normalized(r, W, H);
    CHECK(eq(back.x, 0.75f) && eq(back.y, 0.75f) && eq(back.width, 0.25f) && eq(back.height, 0.25f), "round trip");
    r = to_screen(Normalized{0, 0, 1, 0.5f}, W, H);
    CHECK(eq(r.y0, 0) && eq(r.y1, 540), "y = 0 is the top of the screen");
    Normalized third = to_normalized(Rect{640, 0, 1280, 1080}, W, H);
    CHECK(third.x == 0.33333f && third.width == 0.33333f, "rounded to 5 decimals");

    // --- hit test ---
    Rect v{100, 100, 500, 400};
    CHECK(hit_test(v, 50, 50, 8) == kNone, "outside");
    CHECK(hit_test(v, 300, 250, 8) == kMove, "middle moves");
    CHECK(hit_test(v, 102, 250, 8) == kLeft, "left edge");
    CHECK(hit_test(v, 498, 398, 8) == (kRight | kBottom), "bottom-right corner");
    CHECK(hit_test(Rect{0, 0, 16, 16}, 8, 8, 8) == kMove, "tiny view still movable in the middle");

    Guides g;
    g.xs = {0, 960, 1920};
    g.ys = {0, 540, 1080};
    DragParams p;
    p.screen_w = W;
    p.screen_h = H;

    // --- move ---
    DragResult d = drag(v, kMove, 50, 0, g, p);
    CHECK(eq(d.rect.x0, 150) && eq(d.rect.x1, 550) && !d.snapped_x, "plain move");
    d = drag(Rect{0, 0, 400, 300}, kMove, 555, 0, g, p); // right edge lands at 955, 5 px from 960
    CHECK(eq(d.rect.x1, 960) && eq(d.rect.width(), 400) && d.snapped_x && eq(d.guide_x, 960), "move snaps right edge");
    d = drag(Rect{0, 0, 400, 300}, kMove, 963, 0, g, p); // left edge at 963
    CHECK(eq(d.rect.x0, 960) && d.snapped_x, "move snaps left edge");
    d = drag(Rect{0, 0, 400, 300}, kMove, 963, 0, g, DragParams{W, H, 10, 20, false});
    CHECK(eq(d.rect.x0, 963) && !d.snapped_x, "Alt: no snap");
    d = drag(Rect{0, 0, 400, 300}, kMove, -500, 5000, g, p);
    CHECK(eq(d.rect.x0, 0) && eq(d.rect.y1, 1080) && eq(d.rect.height(), 300), "move stays inside the window");

    // --- resize ---
    d = drag(Rect{0, 0, 900, 1080}, kRight, 55, 0, g, p);
    CHECK(eq(d.rect.x1, 960) && eq(d.rect.x0, 0) && d.snapped_x, "resize snaps the moved edge");
    d = drag(Rect{0, 0, 900, 1080}, kRight, 5000, 0, g, p);
    CHECK(eq(d.rect.x1, 1920), "resize stops at the window edge");
    d = drag(Rect{100, 100, 300, 300}, kLeft, 1000, 0, g, p);
    CHECK(eq(d.rect.x0, 280) && eq(d.rect.x1, 300), "resize keeps the minimum size");
    d = drag(Rect{100, 100, 300, 300}, kLeft | kTop, -95, -95, g, p);
    CHECK(eq(d.rect.x0, 0) && eq(d.rect.y0, 0) && d.snapped_x && d.snapped_y, "corner snaps both axes");
    d = drag(Rect{100, 100, 300, 300}, kBottom, 0, 237, g, p); // 537 -> 540
    CHECK(eq(d.rect.y1, 540) && eq(d.rect.y0, 100), "bottom edge snaps to the middle");

    // --- resize from the center (Ctrl) ---
    DragParams s = p;
    s.symmetric = true;
    d = drag(Rect{760, 0, 1160, 1080}, kRight, 100, 0, g, s);
    CHECK(eq(d.rect.x0, 660) && eq(d.rect.x1, 1260), "Ctrl: right edge out, left edge follows");
    d = drag(Rect{760, 0, 1160, 1080}, kLeft, -50, 0, g, s);
    CHECK(eq(d.rect.x0, 710) && eq(d.rect.x1, 1210), "Ctrl: left edge out, right edge follows");
    d = drag(Rect{500, 0, 700, 1080}, kRight, 255, 0, g, s); // 955 -> 960
    CHECK(eq(d.rect.x1, 960) && eq(d.rect.x0, 240) && d.snapped_x, "Ctrl: grabbed edge snaps, the other mirrors it");
    d = drag(Rect{100, 100, 300, 300}, kRight, 5000, 0, g, s);
    CHECK(eq(d.rect.x0, 0) && eq(d.rect.x1, 400), "Ctrl: stops when the mirrored edge reaches the window");
    d = drag(Rect{100, 100, 300, 300}, kLeft, 1000, 0, g, s);
    CHECK(eq(d.rect.x0, 190) && eq(d.rect.x1, 210), "Ctrl: keeps the minimum size around the center");
    d = drag(Rect{100, 100, 300, 300}, kRight | kBottom, 50, 20, g, s);
    CHECK(eq(d.rect.x0, 50) && eq(d.rect.x1, 350) && eq(d.rect.y0, 80) && eq(d.rect.y1, 320), "Ctrl: corner grows both axes from the center");

    std::printf(g_fail ? "\n%d FAILED\n" : "\nPASS\n", g_fail);
    return g_fail ? 1 : 0;
}
