#pragma once

// The key combination that shows/hides the Sightline window, as written in
// .tspe/sightline/settings.ini ("hotkey=Ctrl+Shift+M").
// Pure text <-> key codes: tested offline in tests/hotkey_test.cpp.

#include <cstdint>
#include <optional>
#include <string>

namespace sl::hotkey {

struct Hotkey {
    bool ctrl = false, shift = false, alt = false;
    int vk = 0; // Windows virtual-key code
};

inline constexpr char kDefault[] = "Ctrl+Shift+M";

// "Ctrl+Shift+M", "alt + f10", "Insert"... Case and spaces are ignored.
// Keys: A-Z, 0-9, F1-F24, Insert, Delete, Home, End, PageUp, PageDown, Pause,
// ScrollLock, Numpad0-Numpad9, Space, Enter, Tab, Backspace, Left, Right, Up,
// Down, and any other by its Windows code, "Key186". Modifiers: Ctrl, Shift, Alt.
std::optional<Hotkey> parse(const std::string& text);

// Canonical text: "Ctrl+Shift+M".
std::string format(const Hotkey& h);

} // namespace sl::hotkey
