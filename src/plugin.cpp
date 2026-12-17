// Sightline - a TSPE plugin: bin\win_x64\tspe\sightline.dll.
//
// TSPE loads it and calls tspe_plugin_load on the game's main thread. Sightline
// draws its window inside the game's own Dear ImGui (tspe.ui), takes the
// mouse and keyboard while the window is open (tspe.input), and runs console
// commands (tspe.console). Everything it registers, TSPE removes when the plugin
// unloads, so `tspe reload sightline` is safe while the game runs.

#include "app.h"
#include "console.h"
#include "host.h"
#include "log.h"
#include "migrate.h"
#include "multimon.h"
#include "theme.h"
#include "tspe_api.h"
#include "version.h"

#include <windows.h>
#include <dxgi.h>

#include <cstddef> // offsetof
#include <cstring>
#include <filesystem>
#include <string>

namespace sl::tspe {
tspe_plugin* self = nullptr;
const tspe_core_v1* core = nullptr;
const tspe_input_v1* input = nullptr;
const tspe_console_v1* console = nullptr;
const tspe_ui_v1* ui = nullptr;
} // namespace sl::tspe

namespace {

namespace fs = std::filesystem;
using namespace sl;

bool g_visible = false;
tspe_handle g_capture = 0;
tspe_ui_hotkey g_ui_key{}; // TSPE keeps the registration here (hotkey_set, hotkey_picker)
hotkey::Hotkey g_key;      // the same key, as Sightline writes it
HWND g_hwnd = nullptr;
int g_fonts[4] = {-1, -1, -1, -1}; // host::Font -> tspe font id

uint32_t tspe_modifiers(const hotkey::Hotkey& h)
{
    return (h.ctrl ? TSPE_KEY_CTRL : 0) | (h.shift ? TSPE_KEY_SHIFT : 0) | (h.alt ? TSPE_KEY_ALT : 0);
}

hotkey::Hotkey from_tspe(uint32_t vk, uint32_t mods)
{
    hotkey::Hotkey h;
    h.vk = static_cast<int>(vk);
    h.ctrl = (mods & TSPE_KEY_CTRL) != 0, h.shift = (mods & TSPE_KEY_SHIFT) != 0, h.alt = (mods & TSPE_KEY_ALT) != 0;
    return h;
}

host::Refusal refusal(int problem)
{
    return problem == TSPE_HOTKEY_TAKEN        ? host::Refusal::taken
           : problem == TSPE_HOTKEY_TYPES_TEXT ? host::Refusal::types_text
                                               : host::Refusal::unknown;
}

// TSPE's strings are UTF-8; Windows paths are UTF-16.
fs::path utf8_path(const char* s)
{
    if (!s || !*s) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return fs::path(w);
}

void log_sink(const char* line) { tspe::core->log(tspe::self, TSPE_LOG_INFO, line); }

// One line in the game console (and game.log), [sightline] in front.
void say(int level, const std::string& text)
{
    if (tspe::console) tspe::console->print(tspe::self, level, text.c_str());
    log::line("%s", text.c_str());
}

void on_hotkey(const tspe_hotkey_event*, void*) { host::set_visible(!g_visible); }

void draw(const tspe_frame* frame, void*)
{
    // The game window, for the edges of the physical monitors (app.cpp).
    if (!g_hwnd && frame && frame->backend == TSPE_BACKEND_DX11 && frame->dx11 && frame->dx11->swapchain) {
        DXGI_SWAP_CHAIN_DESC d{};
        if (SUCCEEDED(static_cast<IDXGISwapChain*>(frame->dx11->swapchain)->GetDesc(&d))) g_hwnd = d.OutputWindow;
    }
    if (!g_visible) return;
    // The look is pushed around Sightline's drawing only: the game's console
    // and the other plugins keep theirs.
    theme::push();
    app::draw();
    theme::pop();
}

int add_font(const char* file, float size)
{
    tspe_ui_font_desc d{sizeof(tspe_ui_font_desc), file, size, TSPE_UI_GLYPHS_LATIN | TSPE_UI_GLYPHS_CYRILLIC};
    return tspe::ui->add_font(tspe::self, &d);
}

// Sightline 0.x was an SCS SDK plugin in bin\win_x64\plugins\. Both would edit
// multimon_config.sii and draw a window: 1.0 does not start beside it.
bool old_plugin_installed(fs::path* where)
{
    // install_dir is the plugin's own folder, <game>/bin/win_x64/tspe/sightline/,
    // with or without the last separator. The game's bin folder is the parent
    // of the "tspe" folder above it.
    fs::path dir = utf8_path(tspe::core->install_dir(tspe::self));
    if (!dir.has_filename()) dir = dir.parent_path();
    fs::path bin = dir.parent_path().parent_path(); // the expected layout
    for (fs::path p = dir; p.has_filename(); p = p.parent_path())
        if (_wcsicmp(p.filename().c_str(), L"tspe") == 0) {
            bin = p.parent_path();
            break;
        }
    const fs::path old = bin / L"plugins" / L"sightline.dll";
    std::error_code ec;
    *where = old;
    return fs::exists(old, ec);
}

} // namespace

// --- What the window gets from the game (host.h) -------------------------------------

namespace sl::host {

bool visible() { return g_visible; }

bool owns_input() { return g_capture && tspe::input->owns_capture(tspe::self) != 0; }

void set_visible(bool v)
{
    if (v == g_visible) return;
    g_visible = v;
    if (v && !g_capture) g_capture = tspe::input->capture(tspe::self, TSPE_CAPTURE_MOUSE | TSPE_CAPTURE_KEYBOARD);
    if (!v && g_capture) {
        tspe::core->unregister(tspe::self, g_capture);
        g_capture = 0;
    }
    log::line("window %s", v ? "opened (input captured)" : "closed (input released)");
}

bool set_hotkey(const hotkey::Hotkey& h, Refusal* why, std::string* owner)
{
    if (g_ui_key.handle && h.vk == g_key.vk && h.ctrl == g_key.ctrl && h.shift == g_key.shift && h.alt == g_key.alt)
        return true;
    g_ui_key.vk = static_cast<uint32_t>(h.vk);
    g_ui_key.modifiers = tspe_modifiers(h);
    if (!tspe::ui->hotkey_set(tspe::self, &g_ui_key)) {
        // The old key stays registered; put its values back in the struct.
        g_ui_key.vk = static_cast<uint32_t>(g_key.vk);
        g_ui_key.modifiers = tspe_modifiers(g_key);
        const Refusal r = refusal(g_ui_key.problem);
        if (why) *why = r;
        if (owner) *owner = g_ui_key.owner;
        log::line("hotkey %s refused by TSPE: %s", hotkey::format(h).c_str(),
                  r == Refusal::taken        ? (std::string("used by ") + g_ui_key.owner).c_str()
                  : r == Refusal::types_text ? "a typing key needs Ctrl or Alt"
                                             : "reason unknown");
        return false;
    }
    g_key = h;
    return true;
}

const hotkey::Hotkey& current_hotkey() { return g_key; }

HotkeyPick hotkey_picker(const char* id, PickAction action, const HotkeyTexts& texts)
{
    tspe_ui_hotkey_options o{};
    o.struct_size = sizeof(o);
    o.waiting = texts.waiting;
    o.taken = texts.taken;
    o.types_text = texts.types_text;
    tspe_ui_hotkey_state st{};
    st.struct_size = sizeof(st);
    const int act = action == PickAction::start    ? TSPE_UI_HOTKEY_START
                    : action == PickAction::cancel ? TSPE_UI_HOTKEY_CANCEL
                                                   : TSPE_UI_HOTKEY_KEEP;
    const int r = tspe::ui->hotkey_picker(tspe::self, id, &g_ui_key, act, &o, &st);
    HotkeyPick p;
    p.waiting = st.waiting != 0;
    p.key_text = st.key_text;
    p.waiting_text = st.waiting_text;
    p.message = st.message;
    if (r == TSPE_UI_HOTKEY_CHANGED) {
        g_key = from_tspe(g_ui_key.vk, g_ui_key.modifiers);
        log::line("hotkey is now %s", hotkey::format(g_key).c_str());
        p.result = HotkeyField::changed;
    } else if (r == TSPE_UI_HOTKEY_REFUSED) {
        log::line("hotkey %s refused by TSPE: %s",
                  hotkey::format(from_tspe(g_ui_key.refused_vk, g_ui_key.refused_modifiers)).c_str(), st.message);
        p.result = HotkeyField::refused;
    }
    return p;
}

void* window() { return g_hwnd; }

void hold_cursor() { tspe::ui->hold_cursor(tspe::self); }

ImFont* font(Font f)
{
    const int id = g_fonts[static_cast<int>(f)];
    return id >= 0 ? tspe::ui->font(id) : nullptr;
}

std::string game_variable(const char* name)
{
    if (!tspe::console || !tspe::console->available()) return {};
    char buf[260];
    const int n = tspe::console->get_variable(tspe::self, name, buf, sizeof(buf));
    return n > 0 ? std::string(buf) : std::string();
}

} // namespace sl::host

// --- TSPE entry points ------------------------------------------------------------

namespace {
const tspe_plugin_info kInfo = {
    sizeof(tspe_plugin_info),
    "sightline",
    "Sightline",
    TSPE_MAKE_VERSION(SIGHTLINE_VERSION_MAJOR, SIGHTLINE_VERSION_MINOR, SIGHTLINE_VERSION_PATCH),
    TSPE_VERSION,
    0,
};
} // namespace

TSPE_PLUGIN_EXPORT const tspe_plugin_info* tspe_plugin_query(void) { return &kInfo; }

TSPE_PLUGIN_EXPORT int tspe_plugin_load(const tspe_host* host)
{
    tspe::self = host->self;
    tspe::core = static_cast<const tspe_core_v1*>(host->get_interface(TSPE_CORE_INTERFACE, TSPE_CORE_INTERFACE_V1));
    tspe::input = static_cast<const tspe_input_v1*>(host->get_interface(TSPE_INPUT_INTERFACE, TSPE_INPUT_INTERFACE_V1));
    tspe::console = static_cast<const tspe_console_v1*>(host->get_interface(TSPE_CONSOLE_INTERFACE, TSPE_CONSOLE_INTERFACE_V1));
    tspe::ui = static_cast<const tspe_ui_v1*>(host->get_interface(TSPE_UI_INTERFACE, TSPE_UI_INTERFACE_V1));
    if (!tspe::core) return 1;
    log::set_sink(log_sink);
    log::line("Sightline " SIGHTLINE_VERSION " - game '%s' %s, TSPE %u.%u.%u", tspe::core->game(), tspe::core->game_version(),
              TSPE_VERSION_MAJOR(tspe::core->tspe_version()), TSPE_VERSION_MINOR(tspe::core->tspe_version()),
              TSPE_VERSION_PATCH(tspe::core->tspe_version()));
    if (!tspe::input || !tspe::console || !tspe::ui) {
        log::line("TSPE interfaces missing (input %d, console %d, ui %d)", !!tspe::input, !!tspe::console, !!tspe::ui);
        return 2;
    }
    if (tspe::ui->imgui_version_num != TSPE_UI_IMGUI_VERSION_NUM) {
        log::line("built for Dear ImGui %d, the game's is %u", TSPE_UI_IMGUI_VERSION_NUM, tspe::ui->imgui_version_num);
        return 3;
    }
    // The hotkey picker came last in tspe_ui_v1: a TSPE without it is too old.
    if (tspe::ui->struct_size < offsetof(tspe_ui_v1, hotkey_picker) + sizeof(void*) || !tspe::ui->hotkey_set ||
        !tspe::ui->hotkey_picker) {
        say(TSPE_LOG_ERROR, "Sightline needs a newer TSPE - update TSPE");
        return 6;
    }
    g_ui_key.struct_size = sizeof(g_ui_key);
    g_ui_key.fn = on_hotkey;

    // The SCS SDK's game ids: "ats" and "eut2" (multimon::config_dir, app.cpp).
    const char* game = tspe::core->game();
    const char* game_id = std::strcmp(game, "ats") == 0 ? "ats" : std::strcmp(game, "ets2") == 0 ? "eut2" : nullptr;
    if (!game_id) {
        say(TSPE_LOG_WARNING, "Unknown game - Sightline is off");
        return 4;
    }
    fs::path old_dll;
    if (old_plugin_installed(&old_dll)) {
        say(TSPE_LOG_ERROR, "Sightline 1.0 is a TSPE plugin, but the old Sightline is still installed: delete "
                            "bin\\win_x64\\plugins\\sightline.dll and restart the game. Sightline stays off until then.");
        return 5;
    }

    // Before the window reads anything: the files of Sightline 0.x, copied once.
    const fs::path docs = multimon::config_dir(game_id);
    const fs::path data = utf8_path(tspe::core->data_dir(tspe::self));
    if (!docs.empty() && !data.empty()) {
        const migrate::Result m = migrate::copy_old_data(docs / L".sightline", data);
        if (m.ran) {
            log::line("migration: %d files copied from .sightline (kept as it was)%s", m.files,
                      m.failed ? ", some could not be copied" : "");
            say(m.failed ? TSPE_LOG_WARNING : TSPE_LOG_INFO,
                m.failed ? "Settings and layouts of Sightline 0.x copied, but some files failed - see sightline.log"
                         : "Settings and layouts of Sightline 0.x copied to Documents\\<game>\\.tspe\\sightline");
        }
    }

    // Fonts: Segoe UI from Windows, as in 0.x. The game builds its fonts after
    // the plugins load; asked for later (a reload with new sizes), they come at the
    // next game start, and the game's font is used meanwhile.
    g_fonts[0] = add_font("seguisb.ttf", 16.0f);
    if (g_fonts[0] < 0) g_fonts[0] = add_font("segoeui.ttf", 16.0f);
    g_fonts[1] = add_font("segoeuib.ttf", 16.0f);
    g_fonts[2] = add_font("segoeuib.ttf", 21.0f);
    g_fonts[3] = add_font("seguisb.ttf", 13.0f); // the hotkey field's message line
    if (g_fonts[3] < 0) g_fonts[3] = add_font("segoeui.ttf", 13.0f);

    theme::build();
    app::start(game_id, data);
    tspe::ui->on_draw(tspe::self, draw, nullptr);
    if (!console::available())
        say(TSPE_LOG_WARNING, "The game console cannot be used on this game version - editing is off until TSPE is updated");
    say(TSPE_LOG_INFO, "Ready - " + hotkey::format(host::current_hotkey()) + " opens the multimon editor");
    return 0;
}

TSPE_PLUGIN_EXPORT void tspe_plugin_unload(void)
{
    app::stop();
    log::line(tspe::core->game_exiting() ? "unloaded: game exit" : "unloaded");
    log::set_sink(nullptr);
    // TSPE removes the hotkey, the capture and the draw callback.
}
