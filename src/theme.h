#pragma once

// The look of the Sightline window: grays and shapes taken from the game's
// own option screens (ATS 1.62 Graphics/Gameplay/Audio/Keys menus), so the
// window sits well over the game, with Sightline's own cyan as the highlight
// instead of the game's amber. Fonts come from Windows itself; nothing is
// shipped with the plugin.

#include <imgui.h>

namespace sl::theme {

// The window lives in the game's own ImGui, next to its console and other
// plugins' windows, so the look is never set on ImGui's style: build() makes it
// once, push() / pop() wrap everything Sightline draws in a frame. The game
// scales its ImGui to the screen (sizes here are for 1920x1080).
void build();
void push();
void pop();

// A section title in the game's style: cyan capitals on a gray bar.
bool section(const char* label, bool default_open = true);

// A setting row like the game's: the name on a gray bar on the left (its
// help shows when the mouse is over it), then the next widget fills the right
// side. Give that widget a "##id" label. `right_reserve` leaves room for
// widgets placed after it on the same line (e.g. a button). `warning`, if
// any, is shown in red under the help.
void row(const char* name, const char* help = nullptr, float right_reserve = 0.0f, const char* warning = nullptr);
// row() with a small calculator button at the end of the name bar (the value
// keeps its width and the reset slot stays free). True when it was clicked.
bool row_with_calculator(const char* name, const char* help, const char* button_tooltip, const char* warning = nullptr);

// Side menu entry: returns true when clicked. The selected one has a cyan bar.
bool nav_item(const char* label, bool selected);

// Big bold page title.
void page_title(const char* text);

// A group title inside a page: small cyan capitals, no bar.
// with_buttons: buttons follow on the same line (SameLine): the title is
// centered on their height.
void group(const char* title, bool with_buttons = false);

// The one main action of a page (Save): solid cyan when `highlight`, a normal button otherwise.
bool primary_button(const char* label, bool highlight, ImVec2 size = ImVec2(0, 0));

// A small "reset" button (circular arrow) in the slot row() keeps free to the
// right of the widget just submitted. The layout cursor is left where the
// widget left it.
bool reset_button(const char* tooltip);

// Width row() gave the value widget: for a button that should end where the
// fields end (ImVec2(value_width(), 0)).
float value_width();

// Room kept at the right end of every row for the reset button.
float reset_slot();

// Width a button with this label takes.
float button_width(const char* label);

// ImGui's DragFloat / SliderFloat / SliderInt, with the typed text centered
// like the number when the field is double-clicked (or Ctrl+clicked) to type.
bool drag_float(const char* label, float* v, float speed, float min, float max, const char* format);
bool slider_float(const char* label, float* v, float min, float max, const char* format);
bool slider_int(const char* label, int* v, int min, int max);

ImFont* bold(); // nullptr when no bold font was found

// Sightline's highlight color (cyan), for text drawn outside these helpers.
ImVec4 accent();

} // namespace sl::theme
