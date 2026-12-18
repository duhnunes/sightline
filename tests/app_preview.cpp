// Renders the REAL Sightline window (src/app.cpp) outside the game, one image
// per page, with a fake console and a fake Documents folder (%TEMP%), so the
// player's files are never touched. For looking at the UI between game tests.
// Build/run: tests\run_app_preview.cmd <output folder>

#include "app.h"
#include "console.h"
#include "hotkey.h"
#include "log.h"
#include "multimon.h"
#include "host.h"
#include "theme.h"

#include <windows.h>
#include <d3d11.h>

#include <imgui.h>
#include <imgui_internal.h> // ClosePopupToLevel: no menu left open from the shot before
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace fs = std::filesystem;

static fs::path g_tmp;  // fake Documents
static fs::path g_data; // fake Documents\American Truck Simulator\.tspe\sightline

// --- Stand-ins for the parts that need the game ---------------------------------

namespace sl::log {
void line(const char*, ...) {}
}
namespace sl::console {
bool available() { return true; }
// The layout the fake game runs: the file with one change, so a field
// differs from the saved file and shows its reset button.
std::string running_layout()
{
    std::ifstream in("tests\\data\\two_monitors.sii", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto changed = sl::multimon::patch_attribute(text, "left", "heading_offset", "15");
    std::string running = changed ? *changed : text;
    // The HUD across the whole window, so the last field of the HUD page
    // (Width) ends with a reset button too.
    for (const char* attr : {" normalized_ui_x: 0.333333", " normalized_ui_width: 0.333333"}) {
        const auto p = running.find(attr);
        if (p != std::string::npos)
            running.replace(p, std::strlen(attr), std::string(attr).find("_x") != std::string::npos ? " normalized_ui_x: 0.000000"
                                                                                                    : " normalized_ui_width: 1.000000");
    }
    return running;
}
// "multimon save" writes the running layout to the file.
int execute(const char* line, bool)
{
    if (std::string(line) == "multimon save")
        std::ofstream(g_tmp / "docs" / "American Truck Simulator" / "multimon_config.sii", std::ios::binary) << running_layout();
    return kAccepted;
}
}
// TSPE's side (plugin.cpp): the fonts are loaded here the way TSPE gives them to
// the plugin, one font per size, Segoe UI from Windows.
static ImFont* g_fonts[4] = {};
namespace sl::host {
static hotkey::Hotkey g_key = *hotkey::parse(hotkey::kDefault);
bool visible() { return true; }
bool owns_input() { return true; }
void set_visible(bool) {}
bool set_hotkey(const hotkey::Hotkey& h, Refusal*, std::string*) { g_key = h; return true; }
const hotkey::Hotkey& current_hotkey() { return g_key; }
// TSPE's picker at rest: the key's text, not waiting, nothing refused.
HotkeyPick hotkey_picker(const char*, PickAction, const HotkeyTexts& t)
{
    HotkeyPick p;
    p.key_text = hotkey::format(g_key);
    p.waiting_text = t.waiting;
    return p;
}
void* window() { return nullptr; }
void hold_cursor() {}
ImFont* font(Font f) { return g_fonts[static_cast<int>(f)]; }
std::string game_variable(const char*) { return "en_us"; }
}

static void load_fonts()
{
    wchar_t dir[MAX_PATH];
    GetWindowsDirectoryW(dir, MAX_PATH);
    const fs::path fonts = fs::path(dir) / L"Fonts";
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault(); // the game's font stays the default (TSPE never changes it)
    static const ImWchar ranges[] = {0x0020, 0x024F, 0x0370, 0x03FF, 0x0400, 0x052F, 0x2000, 0x206F, 0x20A0, 0x20CF, 0};
    auto add = [&](const wchar_t* file, float size) {
        return io.Fonts->AddFontFromFileTTF((fonts / file).string().c_str(), size, nullptr, ranges);
    };
    g_fonts[0] = add(L"seguisb.ttf", 16.0f);
    g_fonts[1] = add(L"segoeuib.ttf", 16.0f);
    g_fonts[2] = add(L"segoeuib.ttf", 21.0f);
    g_fonts[3] = add(L"seguisb.ttf", 13.0f);
}

// --- Rendering ---------------------------------------------------------------------------

static const int W = 1100, H = 860;

static bool save_bmp(const fs::path& path, const std::vector<unsigned char>& bgra)
{
    std::ofstream f(path, std::ios::binary);
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih);
    ih.biWidth = W;
    ih.biHeight = -H; // top-down
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(bgra.size());
    f.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    f.write(reinterpret_cast<const char*>(&ih), sizeof(ih));
    f.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return static_cast<bool>(f);
}

static void write_text(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

// A multimon_config.sii with these views ({x, y, w, h} as fractions of the
// game window), for the example layouts.
struct View { float x, y, w, h; };
static std::string sii(const std::vector<View>& views, float ui_x, float ui_w, bool interior)
{
    char buf[256];
    std::string s = "SiiNunit\r\n{\r\nmultimon_config : _nameless.1 {\r\n";
    snprintf(buf, sizeof(buf), " normalized_ui_x: %f\r\n normalized_ui_width: %f\r\n monitors: %zu\r\n", ui_x, ui_w, views.size());
    s += buf;
    for (size_t i = 0; i < views.size(); ++i) s += " monitors[" + std::to_string(i) + "]: _nameless.v" + std::to_string(i) + "\r\n";
    s += "}\r\n";
    for (size_t i = 0; i < views.size(); ++i) {
        const View& v = views[i];
        snprintf(buf, sizeof(buf),
                 "\r\nmonitor_config : _nameless.v%zu {\r\n name: view_%zu\r\n normalized_x: %f\r\n normalized_y: %f\r\n"
                 " normalized_width: %f\r\n normalized_height: %f\r\n render_interior: %s\r\n}\r\n",
                 i, i + 1, v.x, v.y, v.w, v.h, interior ? "true" : "false");
        s += buf;
    }
    return s + "\r\n}\r\n";
}

// One picture: a page, the multimon mode, the window size, and clicks
// (frame, x, y) to open menus or rows before the picture is taken.
struct Click { int frame; float x, y; };
struct Key { int frame; ImGuiKey key; bool ctrl = true; }; // pressed (with Ctrl unless ctrl is false) on that frame, released on the next
struct Shot {
    const char* name;
    int page;
    int mode = 4;
    int window_w = 900;
    std::vector<Click> clicks = {};
    bool no_profiles = false;
    bool no_running_profile = false; // no profile runs: a loaded one shows ACTIVE · CHANGED
    int scroll = 0;                  // mouse wheel steps down the page
    std::vector<Key> keys = {};
};

int main(int argc, char** argv)
{
    const fs::path out = argc > 1 ? argv[1] : "build\\test\\pages";
    // The window's language: en (default), pt_br or es. Never "auto" here: it
    // would read the language of this PC's game profiles.
    const std::string lang = argc > 2 ? argv[2] : "en";
    fs::create_directories(out);
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_tmp = fs::path(tmp) / L"sightline_app_preview";
    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    const fs::path game = g_tmp / "docs" / "American Truck Simulator";
    fs::create_directories(game);
    g_data = game / ".tspe" / "sightline";
    fs::copy_file("tests\\data\\two_monitors.sii", game / "multimon_config.sii", ec);
    SetEnvironmentVariableW(L"SIGHTLINE_TEST_DOCUMENTS", (g_tmp / "docs").c_str());
    // screens_across: not the default, shows its reset button. Every key, under
    // notes from an older version: the copy saved at the end must have this
    // version's notes and still screens_across=3.
    write_text(g_data / "settings.ini",
               "# Sightline settings. (notes of an older version)\n"
               "hotkey=Ctrl+Shift+M\nlanguage=" + lang + "\nmax_backups=7\nscreens_across=3\nshow_hud=1\nshow_views=1\n");
    fs::create_directories(g_data / "backups");
    // A full Backups list (the default keeps 7): today twice in one minute
    // (shows the seconds), yesterday, then older days, with different layouts.
    {
        const fs::path bk = g_data / "backups";
        fs::copy_file("tests\\data\\two_monitors.sii", bk / "original-multimon_config.sii", ec);
        const std::time_t t = std::time(nullptr);
        auto day = [&](int back) {
            const std::time_t d = t - back * 86400;
            std::tm tm{};
            localtime_s(&tm, &d);
            char buf[16];
            std::strftime(buf, sizeof(buf), "%Y%m%d", &tm);
            return std::string(buf);
        };
        const std::vector<View> one = {{0, 0, 1, 1}}, three = {{0, 0, 1.f / 3, 1}, {1.f / 3, 0, 1.f / 3, 1}, {2.f / 3, 0, 1.f / 3, 1}};
        const std::pair<std::string, std::string> copies[] = {
            {day(0) + "-003548", sii(three, 1.f / 3, 1.f / 3, true)}, {day(0) + "-003520", sii(three, 0, 1, true)},
            {day(1) + "-211002", sii(one, 0, 1, true)},               {day(3) + "-115700", sii(three, 1.f / 3, 1.f / 3, true)},
            {day(8) + "-182213", sii(one, 0, 1, true)},               {day(14) + "-090511", sii(three, 0, 1, false)},
            {day(30) + "-204000", sii(one, 0, 1, true)}};
        for (const auto& [stamp, text] : copies) write_text(bk / ("multimon_config-" + stamp + ".sii"), text);
    }
    // Example layouts: the one running (shows ACTIVE) and three others.
    const fs::path prof = g_data / "layouts";
    auto write_profiles = [&] {
        fs::remove_all(prof, ec);
        write_text(prof / "two screens.sii", sl::console::running_layout());
        write_text(prof / "three screens.sii", sii({{0, 0, 1.f / 3, 1}, {1.f / 3, 0, 1.f / 3, 1}, {2.f / 3, 0, 1.f / 3, 1}}, 1.f / 3, 1.f / 3, true));
        write_text(prof / "panorama 360.sii", sii({{0, 0, .25f, 1}, {.25f, 0, .25f, 1}, {.5f, 0, .25f, 1}, {.75f, 0, .25f, 1}}, 0, 1, false));
        std::vector<View> six;
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 2; ++r) six.push_back({c / 3.f, r / 2.f, 1.f / 3, .5f});
        write_text(prof / "six screens.sii", sii(six, 1.f / 3, 1.f / 3, true));
    };

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SightlineAppPreview";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"app preview", WS_POPUP, 0, 0, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    D3D_FEATURE_LEVEL fl;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx))) {
        std::printf("no D3D11 device\n");
        return 1;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W;
    td.Height = H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* target = nullptr;
    dev->CreateTexture2D(&td, nullptr, &target);
    ID3D11RenderTargetView* rtv = nullptr;
    dev->CreateRenderTargetView(target, nullptr, &rtv);
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    dev->CreateTexture2D(&td, nullptr, &staging);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigInputTrickleEventQueue = false; // a click happens on the frame it is sent
    load_fonts();
    sl::theme::build();
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(dev, ctx);

    // Places on the 1100x860 picture, measured on the shots themselves.
    const Click kTurnOff{2, 880, 367};          // Settings: "Turn off..." (in every language)
    const Click kLoadThree{2, 871, 329};        // Profiles: Load on "three screens"
    const Click kDotsSix{2, 923, 271};          // Profiles: "..." on "six screens"
    const Click kNew{2, 876, 163};              // Profiles: "Save current layout"
    const std::vector<Shot> shots = {
        {"1-layout", 0},
        // Ctrl+Left from the first view goes round to the last; Ctrl+2 opens the second.
        // (Before the shots that type: a field left active would hold the keys.)
        {"1g-layout-ctrl-left", 0, 4, 900, {}, false, false, 0, {{3, ImGuiKey_LeftArrow}}},
        {"1h-layout-ctrl-2", 0, 4, 900, {}, false, false, 0, {{3, ImGuiKey_2}}},
        // A click on a view on the game screen (outside the window) unfocuses
        // every window; Delete must still remove that view.
        {"1k-layout-click-view-delete", 0, 4, 900, {{2, 1020, 400}, {3, 1020, 400}}, false, false, 0, {{6, ImGuiKey_Delete, false}}},
        // The field of view rows: the calculator button at the end of Horizontal's name,
        // then the calculator it opens.
        {"1i-layout-fov-rows", 0, 4, 900, {}, false, false, 10},
        {"1j-layout-fov-calculator", 0, 4, 900, {{5, 503, 446}, {6, 503, 446}}, false, false, 10},
        {"1b-layout-rename", 0, 4, 900, {{2, 812, 163}, {3, 812, 163}}},
        {"1c-layout-rename-click-outside", 0, 4, 900, {{2, 812, 163}, {3, 812, 163}, {5, 150, 650}, {6, 150, 650}}},
        // Double-click on Height: typing a value, the text stays centered.
        {"1d-layout-typing", 0, 4, 900, {{2, 718, 333}, {3, 718, 333}, {4, 718, 333}, {5, 718, 333}}},
        // The same, pictured in the very frame of the second click: the text
        // box must already be centered (it showed on the left for one frame).
        {"1f-layout-typing-first-frame", 0, 4, 900, {{5, 718, 333}, {6, 718, 333}, {8, 718, 333}, {9, 718, 333}}},
        // "+": the new view's name is ready to type (focused, selected).
        {"1e-layout-add-view", 0, 4, 900, {{2, 365, 130}, {3, 365, 130}}},
        {"2-start", 1},
        {"2b-start-panorama", 1, 4, 900, {}, false, false, 10},
        {"3-hud", 2},
        {"4-layouts", 3},
        {"4b-layouts-loaded", 3, 4, 900, {kLoadThree, {kLoadThree.frame + 1, kLoadThree.x, kLoadThree.y}}, false, true},
        {"4c-layouts-menu", 3, 4, 900, {kDotsSix, {kDotsSix.frame + 1, kDotsSix.x, kDotsSix.y}}},
        {"4d-layouts-delete", 3, 4, 900, {kDotsSix, {3, kDotsSix.x, kDotsSix.y}, {5, 926, 365}, {6, 926, 365}}},
        {"4e-layouts-rename", 3, 4, 900, {{2, 923, 329}, {3, 923, 329}, {5, 926, 371}, {6, 926, 371}}},
        {"4g-layouts-empty", 3, 4, 900, {}, true},
        {"4f-layouts-new", 3, 4, 900, {kNew, {kNew.frame + 1, kNew.x, kNew.y}}},
        {"5-backups", 4},
        {"5b-backups-restore", 4, 4, 900, {{2, 869, 327}, {3, 869, 327}}},
        {"5c-backups-menu", 4, 4, 900, {{2, 923, 269}, {3, 923, 269}}},
        {"5d-backups-to-layout", 4, 4, 900, {{2, 923, 269}, {3, 923, 269}, {5, 960, 289}, {6, 960, 289}}},
        {"6-settings", 5},
        {"7-mode-off", 0, 0},
        {"8-turn-off-dialog", 5, 4, 900, {kTurnOff, {kTurnOff.frame + 1, kTurnOff.x, kTurnOff.y}}},
        {"9-narrow-window", 0, 4, 400},
        // The language menu in the title bar, left of the close button.
        {"10-language-menu", 5, 4, 900, {{2, 900, 44}, {3, 900, 44}}},
    };
    int failures = 0;
    for (const Shot& shot : shots) {
        if (shot.no_profiles) fs::remove_all(prof, ec);
        else if (shot.no_running_profile) { write_profiles(); fs::remove(prof / "two screens.sii", ec); }
        else write_profiles();
        write_text(game / "config.cfg", "uset r_multimon_mode \"" + std::to_string(shot.mode) + "\"\n");
        write_text(g_data / "window.ini",
                   "window=60 30 " + std::to_string(shot.window_w) + " 800\npage=" + std::to_string(shot.page) + "\n");
        sl::app::start("ats", g_data); // reads the page and the window place written above
        const int frames = shot.clicks.empty() && !shot.scroll && shot.keys.empty() ? 4 : 9; // tabs, sizes and the font atlas settle
        for (int frame = 0; frame < frames; ++frame) {
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(W, H);
            // Clicks come in pairs (press, release). The mouse arrives one frame
            // before the press, as with a real mouse: a press with no item under
            // the mouse the frame before starts moving the window instead.
            bool clicked = false;
            for (size_t i = 0; i < shot.clicks.size(); ++i) {
                const bool press = i % 2 == 0;
                if (shot.clicks[i].frame == frame) {
                    io.AddMousePosEvent(shot.clicks[i].x, shot.clicks[i].y);
                    io.AddMouseButtonEvent(0, press);
                    clicked = true;
                } else if (press && shot.clicks[i].frame == frame + 1) {
                    io.AddMousePosEvent(shot.clicks[i].x, shot.clicks[i].y);
                    clicked = true;
                }
            }
            if (shot.scroll && frame >= 1 && frame <= 3) { // the wheel over the page
                io.AddMousePosEvent(600, 500);
                io.AddMouseWheelEvent(0, -static_cast<float>(shot.scroll));
            } else if (!clicked) io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            for (const Key& k : shot.keys) {
                if (k.frame == frame) {
                    if (k.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
                    io.AddKeyEvent(k.key, true);
                } else if (k.frame + 1 == frame) {
                    io.AddKeyEvent(k.key, false);
                    if (k.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
                }
            }
            ImGui::NewFrame();
            if (frame == 0 && !GImGui->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, false);
            // The window already exists, so the saved place is not read again:
            // ask for the size (the minimum must win for the narrow one).
            if (frame == 0) ImGui::SetWindowSize("SIGHTLINE###Sightline", ImVec2(static_cast<float>(shot.window_w), 800));
            ImGui::GetBackgroundDrawList()->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H), IM_COL32(70, 80, 90, 255),
                                                                    IM_COL32(110, 105, 95, 255), IM_COL32(60, 55, 50, 255),
                                                                    IM_COL32(40, 45, 55, 255));
            sl::theme::push();
            sl::app::draw();
            sl::theme::pop();
            ImGui::Render();
            const float clear[4] = {0, 0, 0, 1};
            ctx->ClearRenderTargetView(rtv, clear);
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        ctx->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE m{};
        ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m);
        std::vector<unsigned char> px(static_cast<size_t>(W) * H * 4);
        for (int y = 0; y < H; ++y)
            memcpy(&px[static_cast<size_t>(y) * W * 4], static_cast<unsigned char*>(m.pData) + static_cast<size_t>(y) * m.RowPitch, W * 4);
        ctx->Unmap(staging, 0);
        const fs::path file = out / (std::string(shot.name) + ".bmp");
        if (save_bmp(file, px)) std::printf("wrote %s\n", file.string().c_str());
        else ++failures;
    }
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    // The settings.ini the window wrote, next to the pictures: to read its notes.
    fs::copy_file(g_data / "settings.ini", out / "settings.ini", fs::copy_options::overwrite_existing, ec);
    fs::remove_all(g_tmp, ec);
    return failures ? 1 : 0;
}
