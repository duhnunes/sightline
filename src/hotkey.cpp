#include "hotkey.h"

#include <windows.h>

#include <cctype>
#include <vector>

namespace sl::hotkey {
namespace {

struct Named {
    const char* name;
    int vk;
};

const Named kNamed[] = {
    {"Insert", VK_INSERT}, {"Delete", VK_DELETE},     {"Home", VK_HOME},
    {"End", VK_END},       {"PageUp", VK_PRIOR},      {"PageDown", VK_NEXT},
    {"Pause", VK_PAUSE},   {"ScrollLock", VK_SCROLL}, {"Space", VK_SPACE},
    {"Enter", VK_RETURN},  {"Tab", VK_TAB},           {"Backspace", VK_BACK},
    {"Left", VK_LEFT},     {"Right", VK_RIGHT},       {"Up", VK_UP},
    {"Down", VK_DOWN},
};

std::string lower(const std::string& s)
{
    std::string out;
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

int key_from(const std::string& k) // k is lower case, no spaces
{
    if (k.size() == 1 && std::isalpha(static_cast<unsigned char>(k[0]))) return std::toupper(static_cast<unsigned char>(k[0]));
    if (k.size() == 1 && std::isdigit(static_cast<unsigned char>(k[0]))) return k[0];
    if (k.size() >= 2 && k.size() <= 3 && k[0] == 'f') {
        const int n = std::atoi(k.c_str() + 1);
        if (n >= 1 && n <= 24 && std::to_string(n) == k.substr(1)) return VK_F1 + n - 1;
    }
    if (k.size() == 7 && k.rfind("numpad", 0) == 0 && std::isdigit(static_cast<unsigned char>(k[6])))
        return VK_NUMPAD0 + (k[6] - '0');
    for (const Named& n : kNamed)
        if (lower(n.name) == k) return n.vk;
    // Any other key TSPE's field can take, by its Windows code: "Key186" (;).
    if (k.size() >= 4 && k.size() <= 6 && k.rfind("key", 0) == 0) {
        const int n = std::atoi(k.c_str() + 3);
        if (n >= 1 && n <= 255 && std::to_string(n) == k.substr(3) && n != VK_ESCAPE && n != VK_CONTROL &&
            n != VK_SHIFT && n != VK_MENU)
            return n;
    }
    return 0;
}

} // namespace

std::optional<Hotkey> parse(const std::string& text)
{
    std::string compact;
    for (char c : text)
        if (!std::isspace(static_cast<unsigned char>(c))) compact.push_back(c);
    compact = lower(compact);
    if (compact.empty()) return std::nullopt;

    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t i = 0; i <= compact.size(); ++i) {
        if (i == compact.size() || compact[i] == '+') {
            parts.push_back(compact.substr(start, i - start));
            start = i + 1;
        }
    }
    Hotkey h;
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& p = parts[i];
        if (p.empty()) return std::nullopt;
        const bool last = i + 1 == parts.size();
        if (!last) {
            bool* mod = p == "ctrl" || p == "control" ? &h.ctrl : p == "shift" ? &h.shift : p == "alt" ? &h.alt : nullptr;
            if (!mod || *mod) return std::nullopt; // unknown or repeated modifier
            *mod = true;
        } else {
            h.vk = key_from(p);
            if (!h.vk) return std::nullopt;
        }
    }
    return h;
}

std::string format(const Hotkey& h)
{
    std::string s;
    if (h.ctrl) s += "Ctrl+";
    if (h.shift) s += "Shift+";
    if (h.alt) s += "Alt+";
    if ((h.vk >= 'A' && h.vk <= 'Z') || (h.vk >= '0' && h.vk <= '9')) return s + static_cast<char>(h.vk);
    if (h.vk >= VK_F1 && h.vk <= VK_F24) return s + "F" + std::to_string(h.vk - VK_F1 + 1);
    if (h.vk >= VK_NUMPAD0 && h.vk <= VK_NUMPAD9) return s + "Numpad" + std::to_string(h.vk - VK_NUMPAD0);
    for (const Named& n : kNamed)
        if (n.vk == h.vk) return s + n.name;
    return s + "Key" + std::to_string(h.vk);
}

} // namespace sl::hotkey
