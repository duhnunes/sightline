// Tests for the hotkey text in settings.ini (src/hotkey.cpp).
// Build/run: tests\run_hotkey_test.cmd

#include "hotkey.h"

#include <windows.h>

#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) { std::printf("FAIL %s\n", msg); ++g_fail; }          \
        else std::printf("ok   %s\n", msg);                                \
    } while (0)

int main()
{
    using namespace sl::hotkey;
    auto d = parse(kDefault);
    CHECK(d && d->ctrl && d->shift && !d->alt && d->vk == 'M', "default Ctrl+Shift+M");
    CHECK(d && format(*d) == "Ctrl+Shift+M", "default formats back");

    auto a = parse(" alt + f10 ");
    CHECK(a && a->alt && !a->ctrl && a->vk == VK_F10 && format(*a) == "Alt+F10", "spaces and case ignored");
    auto b = parse("Shift+Ctrl+7");
    CHECK(b && b->ctrl && b->shift && b->vk == '7' && format(*b) == "Ctrl+Shift+7", "modifier order normalised");
    auto c = parse("Insert");
    CHECK(c && !c->ctrl && c->vk == VK_INSERT, "single named key");
    auto n = parse("ctrl+numpad5");
    CHECK(n && n->vk == VK_NUMPAD5 && format(*n) == "Ctrl+Numpad5", "numpad keys");
    auto f = parse("F24");
    CHECK(f && f->vk == VK_F24, "F24");

    CHECK(!parse(""), "empty refused");
    CHECK(!parse("Ctrl+"), "missing key refused");
    CHECK(!parse("Ctrl+Ctrl+M"), "repeated modifier refused");
    CHECK(!parse("Win+M"), "unknown modifier refused");
    CHECK(!parse("Ctrl+F25") && !parse("F0") && !parse("F01"), "bad function keys refused");
    CHECK(!parse("Ctrl+MM") && !parse("Ctrl+Esc"), "unknown keys refused");
    CHECK(!parse("M+Ctrl"), "modifier must come before the key");

    // Every key TSPE's field can take must survive settings.ini.
    auto round = [](const char* s) { auto h = parse(s); return h && format(*h) == s; };
    CHECK(round("Ctrl+Space") && round("Alt+Enter") && round("Ctrl+Tab") && round("Ctrl+Backspace"), "named keys");
    CHECK(round("Ctrl+Left") && round("Ctrl+Right") && round("Ctrl+Up") && round("Ctrl+Down"), "arrows");
    Hotkey semi; semi.ctrl = true; semi.vk = 0xBA; // ; on a US keyboard
    CHECK(format(semi) == "Ctrl+Key186" && parse("Ctrl+Key186") && parse("Ctrl+Key186")->vk == 0xBA, "other keys by code");
    CHECK(!parse("Key0") && !parse("Key256") && !parse("Key27") && !parse("Key017") && !parse("Ctrl+Key17"),
          "bad codes, Esc and modifier keys refused");

    std::printf(g_fail ? "\n%d FAILED\n" : "\nPASS\n", g_fail);
    return g_fail ? 1 : 0;
}
