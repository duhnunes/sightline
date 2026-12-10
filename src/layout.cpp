#include "layout.h"

#include <algorithm>
#include <cmath>

namespace sl::layout {
namespace {

float round5(float v) { return std::round(v * 100000.0f) / 100000.0f; }

// The guide nearest to `value` within `threshold`, as the distance to move.
bool nearest(const std::vector<float>& guides, float value, float threshold, float* delta, float* guide)
{
    bool found = false;
    float best = threshold;
    for (float g : guides) {
        const float d = g - value;
        if (std::fabs(d) <= best) {
            best = std::fabs(d);
            *delta = d;
            *guide = g;
            found = true;
        }
    }
    return found;
}

// Move: both edges of an axis travel together; the one closer to a guide wins.
void snap_move(float& a0, float& a1, const std::vector<float>& guides, float threshold, bool* snapped, float* guide)
{
    float d0 = 0, g0 = 0, d1 = 0, g1 = 0;
    const bool s0 = nearest(guides, a0, threshold, &d0, &g0);
    const bool s1 = nearest(guides, a1, threshold, &d1, &g1);
    if (!s0 && !s1) return;
    const bool use0 = s0 && (!s1 || std::fabs(d0) <= std::fabs(d1));
    const float d = use0 ? d0 : d1;
    a0 += d;
    a1 += d;
    *snapped = true;
    *guide = use0 ? g0 : g1;
}

void snap_edge(float& a, const std::vector<float>& guides, float threshold, bool* snapped, float* guide)
{
    float d = 0, g = 0;
    if (!nearest(guides, a, threshold, &d, &g)) return;
    a += d;
    *snapped = true;
    *guide = g;
}

// Keep a moved span inside [0, limit] without changing its size.
void contain(float& a0, float& a1, float limit)
{
    const float size = std::min(a1 - a0, limit);
    if (a0 < 0) { a0 = 0; a1 = size; }
    if (a1 > limit) { a1 = limit; a0 = limit - size; }
}

} // namespace

Rect to_screen(const Normalized& n, float w, float h)
{
    Rect r;
    r.x0 = n.x * w;
    r.x1 = (n.x + n.width) * w;
    r.y0 = n.y * h; // file: y grows downwards, like the screen (verified in game)
    r.y1 = (n.y + n.height) * h;
    return r;
}

Normalized to_normalized(const Rect& r, float w, float h)
{
    Normalized n;
    n.x = round5(r.x0 / w);
    n.width = round5(r.width() / w);
    n.height = round5(r.height() / h);
    n.y = round5(r.y0 / h);
    return n;
}

unsigned hit_test(const Rect& r, float mx, float my, float border)
{
    if (mx < r.x0 || mx > r.x1 || my < r.y0 || my > r.y1) return kNone;
    // A small view keeps a moving area in the middle.
    const float bx = std::min(border, r.width() / 4);
    const float by = std::min(border, r.height() / 4);
    unsigned g = kNone;
    if (mx <= r.x0 + bx) g |= kLeft;
    else if (mx >= r.x1 - bx) g |= kRight;
    if (my <= r.y0 + by) g |= kTop;
    else if (my >= r.y1 - by) g |= kBottom;
    return g ? g : kMove;
}

DragResult drag(const Rect& start, unsigned grip, float dx, float dy, const Guides& guides, const DragParams& p)
{
    DragResult out;
    Rect r = start;
    const float w = p.screen_w, h = p.screen_h;

    if (grip & kMove) {
        r.x0 += dx; r.x1 += dx;
        r.y0 += dy; r.y1 += dy;
        if (p.snap) {
            snap_move(r.x0, r.x1, guides.xs, p.threshold, &out.snapped_x, &out.guide_x);
            snap_move(r.y0, r.y1, guides.ys, p.threshold, &out.snapped_y, &out.guide_y);
        }
        contain(r.x0, r.x1, w);
        contain(r.y0, r.y1, h);
        out.rect = r;
        return out;
    }

    // Resize from the center (Ctrl): the grabbed edge snaps, the opposite one
    // mirrors it around the view's center, and both stay inside the window.
    auto mirror = [&](float s0, float s1, bool low, float d, const std::vector<float>& lines, float limit,
                      bool* snapped, float* guide, float& o0, float& o1) {
        const float c = (s0 + s1) * 0.5f;
        float e = (low ? s0 : s1) + d;
        if (p.snap) snap_edge(e, lines, p.threshold, snapped, guide);
        const float lo = p.min_size * 0.5f;
        const float hi = std::max(lo, std::min(c, limit - c));
        const float half = std::clamp(low ? c - e : e - c, lo, hi);
        o0 = c - half;
        o1 = c + half;
    };
    if (p.symmetric) {
        if (grip & (kLeft | kRight))
            mirror(start.x0, start.x1, (grip & kLeft) != 0, dx, guides.xs, w, &out.snapped_x, &out.guide_x, r.x0, r.x1);
        if (grip & (kTop | kBottom))
            mirror(start.y0, start.y1, (grip & kTop) != 0, dy, guides.ys, h, &out.snapped_y, &out.guide_y, r.y0, r.y1);
    }

    // Resize: only the grabbed edges move; each one snaps on its own, then the
    // window limits and the minimum size win over the snap.
    if (!p.symmetric) {
        if (grip & kLeft) {
            r.x0 += dx;
            if (p.snap) snap_edge(r.x0, guides.xs, p.threshold, &out.snapped_x, &out.guide_x);
            r.x0 = std::clamp(r.x0, 0.0f, r.x1 - p.min_size);
        }
        if (grip & kRight) {
            r.x1 += dx;
            if (p.snap) snap_edge(r.x1, guides.xs, p.threshold, &out.snapped_x, &out.guide_x);
            r.x1 = std::clamp(r.x1, r.x0 + p.min_size, w);
        }
        if (grip & kTop) {
            r.y0 += dy;
            if (p.snap) snap_edge(r.y0, guides.ys, p.threshold, &out.snapped_y, &out.guide_y);
            r.y0 = std::clamp(r.y0, 0.0f, r.y1 - p.min_size);
        }
        if (grip & kBottom) {
            r.y1 += dy;
            if (p.snap) snap_edge(r.y1, guides.ys, p.threshold, &out.snapped_y, &out.guide_y);
            r.y1 = std::clamp(r.y1, r.y0 + p.min_size, h);
        }
    }
    // A clamp may have pulled the edge off the guide: only show lines that hold.
    if (out.snapped_x && !(std::fabs(r.x0 - out.guide_x) < 0.01f || std::fabs(r.x1 - out.guide_x) < 0.01f))
        out.snapped_x = false;
    if (out.snapped_y && !(std::fabs(r.y0 - out.guide_y) < 0.01f || std::fabs(r.y1 - out.guide_y) < 0.01f))
        out.snapped_y = false;
    out.rect = r;
    return out;
}

} // namespace sl::layout
