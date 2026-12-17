#pragma once

// What the Sightline window gets from the game, through TSPE (plugin.cpp).
// Kept behind this header so the window's code builds without the game:
// tests/app_preview.cpp stands in for it.
//
// Everything here runs on the game's main thread (TSPE's callbacks).

#include "hotkey.h"

#include <string>

struct ImFont;

namespace sl::host {

// The window. While it is shown, TSPE takes the mouse and keyboard from the
// game (the game's own cursor moves the window, like with its console).
bool visible();
// True when Sightline holds the newest input capture: no other plugin opened
// a window over it. Its keyboard shortcuts react only then.
bool owns_input();
void set_visible(bool v);

// The key combination that shows and hides the window. False when TSPE
// refuses it: the current one stays, and why / owner (the other plugin's ID,
// for `taken`) say why.
enum class Refusal { unknown, taken, types_text };
bool set_hotkey(const hotkey::Hotkey& h, Refusal* why = nullptr, std::string* owner = nullptr);
const hotkey::Hotkey& current_hotkey();

// Choosing the hotkey: TSPE's engine (hotkey_picker), Sightline draws the
// field. While it waits, no plugin's hotkey fires and no key reaches the game or
// its ImGui; TSPE reads the keys, checks and registers them. Texts: {key} is
// the key, {plugin} the other plugin's ID.
struct HotkeyTexts {
    const char* waiting;    // "Press the new keys... (Esc cancels)"
    const char* taken;      // "{key} is used by {plugin}"
    const char* types_text; // "{key} types text, so it needs Ctrl or Alt"
};
enum class HotkeyField { unchanged, changed, refused };
enum class PickAction { keep, start, cancel };
struct HotkeyPick {
    bool waiting = false;
    HotkeyField result = HotkeyField::unchanged;
    std::string key_text, waiting_text;
    std::string message; // why the last chosen key was refused; "" none
};
// Call every frame the field shows (keep), then again with start when it is
// clicked, or cancel. A frame without a call stops the waiting.
HotkeyPick hotkey_picker(const char* id, PickAction action, const HotkeyTexts& texts);

// The game window (HWND), or null while unknown.
void* window();

// Call every frame while a drag field is held down: the cursor stays where
// the drag started, hidden, and the drag follows the mouse past the screen
// edge. It shows again when the calls stop.
void hold_cursor();

// Sightline's fonts, asked for when the plugin loads. Null when TSPE could not
// build them (then the game's font is used).
enum class Font { body, bold, title, note }; // note: the small text under a field
ImFont* font(Font f);

// One of the game's settings (console variables) as text, "" if unknown:
// "g_lang" is the game's language ("en_us", "pt_br"...).
std::string game_variable(const char* name);

} // namespace sl::host
