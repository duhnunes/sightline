#pragma once

// Geometry for editing the monitor views directly on the screen: converting
// between the file's normalized coordinates and screen pixels, finding which
// part of a view the mouse is over, and dragging with "magnet" snapping.
//
// Pure math (no ImGui, no game): tested offline in tests/layout_test.cpp.
//
// Coordinates:
//   normalized (the file): 0..1 across the game window, y = 0 at the TOP
//                          (verified in ATS 1.62: raising normalized_y moves the view down).
//   screen (pixels):       0..W, 0..H, y = 0 at the top: same direction, only scaled.

#include <vector>

namespace sl::layout {

struct Normalized {
    float x = 0, y = 0, width = 1, height = 1;
};

struct Rect { // pixels, y down
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float width() const { return x1 - x0; }
    float height() const { return y1 - y0; }
};

Rect to_screen(const Normalized& n, float screen_w, float screen_h);
// Rounds to 5 decimals so a view snapped to the middle is stored as 0.5, not 0.49999997.
Normalized to_normalized(const Rect& r, float screen_w, float screen_h);

// What a drag changes. Edges can combine (a corner = two edges).
enum Grip : unsigned {
    kNone = 0,
    kLeft = 1,
    kRight = 2,
    kTop = 4,
    kBottom = 8,
    kMove = 16,
};

// Which part of `r` is under the mouse. `border` is the thickness (pixels) of
// the resize zone along each edge; the rest of the inside moves the view.
unsigned hit_test(const Rect& r, float mx, float my, float border);

// Lines the dragged edges stick to (pixels): window edges and middle,
// physical monitor edges, the other views' edges, the HUD edges.
struct Guides {
    std::vector<float> xs, ys;
};

struct DragResult {
    Rect rect;
    bool snapped_x = false, snapped_y = false;
    float guide_x = 0, guide_y = 0; // the line it stuck to (for drawing)
};

struct DragParams {
    float screen_w = 0, screen_h = 0;
    float threshold = 10;  // pixels: how close an edge must be to stick
    float min_size = 20;   // pixels: smallest view while resizing
    bool snap = true;      // false while Alt is held
    bool symmetric = false; // Ctrl held: resize from the center, the opposite edge mirrors the grabbed one
};

// `start` is the view when the drag began, (dx, dy) the mouse movement since
// then. The result always stays inside the window.
DragResult drag(const Rect& start, unsigned grip, float dx, float dy, const Guides& guides, const DragParams& p);

} // namespace sl::layout
