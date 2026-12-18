#include "app.h"

#include "console.h"
#include "hotkey.h"
#include "i18n.h"
#include "layout.h"
#include "log.h"
#include "multimon.h"
#include "host.h"
#include "store.h"
#include "theme.h"
#include "version.h"

#include <windows.h>
#include <shellapi.h>

#include <imgui.h>
#include <imgui_internal.h> // BringWindowToDisplayFront (mode overlay)

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace sl::app {
namespace {

namespace fs = std::filesystem;
using multimon::Attribute;
using multimon::Config;
using multimon::Kind;
using multimon::Monitor;

std::string g_game_id;
fs::path g_dir, g_config_file, g_backup_file;
fs::path g_sl_dir;          // <Documents>/<game>/.tspe/sightline: layouts, backups, settings
int g_mode = -1;            // r_multimon_mode from config.cfg (-1 = unknown)
bool g_mode_turned_on = false; // "Turn on multimon mode" ran: takes effect after a restart
// Confirmation windows: no title bar, which would show the popup's internal
// id ("remove_view"); the text inside says what is being asked.
constexpr ImGuiWindowFlags kModalFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar;
Config g_cfg;
bool g_loaded = false;
bool g_dirty = false;       // changed in the game, not saved to the file yet
std::string g_status;       // last message shown at the bottom of the window
bool g_status_error = false;
bool g_first_open_done = false;


// On-screen layout editor
bool g_show_views = true;     // outline the views on the game screen
bool g_show_hud = true;       // mark the HUD span along the bottom of the game screen
// The window's language: Lang::count follows the game (the player profile's),
// until the player picks one in the title bar.
i18n::Lang g_lang_choice = i18n::Lang::count;
// Eyefinity / NVIDIA Surround join the screens into ONE display, so Windows
// cannot tell where they meet: the user says how many identical screens there
// are and the width is split evenly (right for any aspect ratio, 16:9 or 21:9).
int g_screens_across = 1;
// The field of view calculator's measures (settings.ini: fov_screen, fov_distance,
// fov_gap, fov_units), kept so the next view needs one click.
float g_fov_screen_in = 27.0f;   // one screen's diagonal, inches
float g_fov_distance_cm = 70.0f; // eyes to the screen in front
float g_fov_gap_cm = 0.0f;       // between two screens' pictures (bezels)
bool g_fov_inches = false;       // show the distances in inches
bool g_open_fov_calc = false;
std::string g_fov_view;          // the view the calculator was opened from
// The Sightline window's place on the screen (x y width height), remembered
// in sightline.ini next to the DLL. Width 0 = never placed yet: use the default.
float g_window[4] = {40, 40, 0, 0};
int g_page = 0;               // page open in the side menu (Page), remembered with the window
int g_selected = -1;          // monitor tab open in the window
int g_select_request = -1;    // a click on a view selects its tab next frame

struct ViewDrag {
    bool active = false;
    std::string monitor;
    unsigned grip = layout::kNone;
    layout::Rect start;        // pixels, when the drag began
    ImVec2 mouse0;
    layout::Guides guides;
    layout::DragResult now;    // where it is this frame
    layout::Normalized sent;   // last position sent to the game (moves are live)
    bool moved = false;        // a plain click (no real movement) changes nothing
} g_view_drag;

void status(bool error, const char* fmt, ...)
{
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    g_status = buf;
    g_status_error = error;
    log::line("app: %s", buf);
}

std::string read_bytes(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool write_bytes(const fs::path& p, const std::string& data)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << data;
    return static_cast<bool>(f);
}

int read_multimon_mode(const fs::path& cfg)
{
    std::ifstream f(cfg);
    std::string line;
    while (std::getline(f, line)) {
        // uset r_multimon_mode "4"
        auto p = line.find("r_multimon_mode ");
        if (p == std::string::npos || line.find("uset") == std::string::npos) continue;
        auto q = line.find('"', p);
        if (q == std::string::npos) continue;
        return std::atoi(line.c_str() + q + 1);
    }
    return -1;
}

bool run(const std::string& cmd, bool quiet = false)
{
    const int r = console::execute(cmd.c_str(), quiet);
    if (r == console::kAccepted) return true;
    status(true, T("Command failed (%d): %s"), r, cmd.c_str());
    return false;
}

// Read the configuration the game is using right now. `multimon save` writes
// it to the file; we parse it and put the user's file back as it was, so the
// file only changes when the user presses Save.
void remember_new_views(); // below: reset values for views not in the file yet

bool sync_from_game()
{
    const bool had_file = fs::exists(g_config_file);
    const std::string original = had_file ? read_bytes(g_config_file) : std::string();
    if (console::execute("multimon save", true) != console::kAccepted) {
        status(true, T("Could not read the views from the game (is multimon mode on?) - showing the saved file instead"));
        auto r = multimon::load_file(g_config_file.wstring());
        g_loaded = r.config.has_value();
        if (g_loaded) g_cfg = *r.config;
        return false;
    }
    auto r = multimon::load_file(g_config_file.wstring());
    // restore the user's file exactly
    if (had_file) write_bytes(g_config_file, original);
    else fs::remove(g_config_file);

    if (!r.config) {
        status(true, T("Could not read the game's configuration: %s"), r.error.c_str());
        return false;
    }
    g_cfg = *r.config;
    g_loaded = true;
    remember_new_views();
    return true;
}

// multimon_config.sii as it is on disk: the reset buttons go back to it.
// Re-read whenever the file changes (first open, Save, Revert, Restore).
std::optional<Config> g_file_cfg;

// Views that are not in the file yet (added, or from a template or layout):
// their values when Sightline first saw them, so they can be reset too.
std::vector<Monitor> g_first_seen;

void read_file_cfg()
{
    auto r = multimon::load_file(g_config_file.wstring());
    g_file_cfg = r.config;
    g_first_seen.clear(); // what is in the file now is the reference
}

// Whether what the game runs differs from the file (names count too: a
// rename is a change). Used where the change history is unknown: after Undo,
// Redo or reading the game again, so going back to the saved state clears
// "Unsaved" and Save.
bool differs_from_file()
{
    if (!g_file_cfg) return true;
    if (!multimon::same_layout(g_cfg, *g_file_cfg)) return true;
    for (size_t i = 0; i < g_cfg.monitors.size(); ++i)
        if (g_cfg.monitors[i].name != g_file_cfg->monitors[i].name) return true;
    return false;
}

const Monitor* find_in(const std::vector<Monitor>& list, const std::string& name)
{
    for (const Monitor& m : list)
        if (m.name == name) return &m;
    return nullptr;
}

void remember_new_views()
{
    for (const Monitor& m : g_cfg.monitors) {
        const bool in_file = g_file_cfg && find_in(g_file_cfg->monitors, m.name);
        if (!in_file && !find_in(g_first_seen, m.name)) g_first_seen.push_back(m);
    }
}

// What a number of a view resets to: the file's value, or for a view not in
// the file, its value when it appeared. nullptr if neither is known.
// from_file tells which, for the tooltip.
const float* saved_value(const std::string& monitor, const Attribute& a, int comp, bool* from_file = nullptr)
{
    const Monitor* m = g_file_cfg ? find_in(g_file_cfg->monitors, monitor) : nullptr;
    if (from_file) *from_file = m != nullptr;
    if (!m) m = find_in(g_first_seen, monitor);
    if (!m) return nullptr;
    if (a.kind == Kind::number) return &(m->*(a.number));
    if (a.kind == Kind::vec3 && comp >= 0 && comp < 3) return &(m->*(a.vec3))[comp];
    return nullptr;
}

// `multimon reload` reloads the monitors but NOT the UI position
// (normalized_ui_x/width): after a template, Revert left the HUD where the
// template put it (ATS 1.62.1.1). Reload, then re-apply the file's UI values
// with `multimon set ui`, which does work live, and read everything back.
bool reload_from_file()
{
    auto file = multimon::load_file(g_config_file.wstring());
    if (!file.config) {
        status(true, T("Cannot read multimon_config.sii: %s"), file.error.c_str());
        return false;
    }
    if (!run("multimon reload")) return false;
    run(multimon::set_ui_command("normalized_ui_x", file.config->normalized_ui_x));
    run(multimon::set_ui_command("normalized_ui_width", file.config->normalized_ui_width));
    read_file_cfg();
    if (!sync_from_game()) return false;
    if (std::fabs(g_cfg.normalized_ui_x - file.config->normalized_ui_x) > 1e-4f ||
        std::fabs(g_cfg.normalized_ui_width - file.config->normalized_ui_width) > 1e-4f) {
        status(true, T("The game kept a different HUD position than the file"));
        return false;
    }
    return true;
}

void ensure_backup()
{
    std::error_code ec;
    // Versions before 0.2 kept it next to the game's file: move it into Sightline's folder.
    const fs::path old_place = g_dir / "multimon_config.sightline-backup.sii";
    if (!fs::exists(g_backup_file) && fs::exists(old_place)) {
        fs::create_directories(g_backup_file.parent_path(), ec);
        fs::rename(old_place, g_backup_file, ec);
        log::line("app: original backup moved to %s%s", g_backup_file.string().c_str(), ec ? " - FAILED" : "");
        if (ec) g_backup_file = old_place; // keep using it where it is
        return;
    }
    if (fs::exists(g_backup_file) || !fs::exists(g_config_file)) return;
    fs::create_directories(g_backup_file.parent_path(), ec);
    fs::copy_file(g_config_file, g_backup_file, ec);
    if (!ec) log::line("app: backup created: %s", g_backup_file.string().c_str());
}

void on_first_open()
{
    g_first_open_done = true;
    ensure_backup();
    read_file_cfg();
    // The game may already run something else (console commands before the
    // first open): then it is unsaved from the start, and Save is available.
    if (g_mode == 4 && sync_from_game()) {
        g_dirty = differs_from_file();
        status(false, g_cfg.monitors.size() == 1 ? T("Loaded 1 view from the game") : T("Loaded %zu views from the game"), g_cfg.monitors.size());
    } else if (g_mode != 4) {
        auto r = multimon::load_file(g_config_file.wstring());
        g_loaded = r.config.has_value();
        if (g_loaded) g_cfg = *r.config;
    }
}

bool valid_name(const char* s) { return multimon::command_safe_name(s); }

// --- Sightline's folder: backups, settings, layouts (store.h) ------------

constexpr int kDefaultBackups = 7;   // 7 copies + the original fit the Backups list
int g_max_backups = kDefaultBackups; // settings.ini: max_backups

// Before anything overwrites multimon_config.sii, keep its current bytes.
void backup_current_file()
{
    if (!fs::exists(g_config_file)) return;
    if (!store::add_backup(g_sl_dir, read_bytes(g_config_file), g_max_backups))
        log::line("app: could not write a backup in %s", g_sl_dir.string().c_str());
}

// The hotkey exactly as the user wrote it: kept even when invalid (the default
// is used meanwhile), so rewriting the file never erases their attempt.
std::string g_hotkey_text = hotkey::kDefault;

// The notes at the top of settings.ini, one block per setting, in the order
// the settings are written (alphabetical). Always in English, like the keys.
// The language list comes from i18n, so a new language shows up by itself.
std::string settings_help()
{
    std::string languages;
    for (int i = 0; i < static_cast<int>(i18n::Lang::count); ++i) {
        const auto lang = static_cast<i18n::Lang>(i);
        char line[96];
        snprintf(line, sizeof(line), "#                   %-6s %s\n", i18n::code(lang), i18n::native_name(lang));
        languages += line;
    }
    return "# =============================================================================\n"
           "#  SIGHTLINE SETTINGS\n"
           "# =============================================================================\n"
           "#  Edit with the game closed, or save and type `tspe reload sightline` in the\n"
           "#  game console.\n"
           "#  Sightline rewrites this file when you change a setting in its window: these\n"
           "#  notes come back, but notes of your own are not kept.\n"
           "#\n"
           "#  hotkey ......... Opens and closes the Sightline window.\n"
           "#                   Ctrl, Shift and/or Alt, then one key:\n"
           "#                   A-Z, 0-9, F1-F24, Insert, Delete, Home, End, PageUp,\n"
           "#                   PageDown, Pause, ScrollLock, Numpad0-Numpad9\n"
           "#                   Examples: Ctrl+Shift+M (default), Alt+F10, Ctrl+Numpad5\n"
           "#                   Avoid keys the game already uses: both would react.\n"
           "#\n"
           "#  language ....... The language of the Sightline window.\n"
           "#                   auto   the game's language (default)\n" +
           languages +
           "#\n"
           "#  max_backups .... Copies of multimon_config.sii to keep, one per Save.\n"
           "#                   1 to 100 (default 7). Lowering it deletes the oldest extra\n"
           "#                   copies at the next Save. The copy from before Sightline was\n"
           "#                   first used is kept apart and never deleted.\n"
           "#\n"
           "#  screens_across . Screens side by side in one Eyefinity / Surround display,\n"
           "#                   so the views snap where each screen ends. 1 to 6 (default 1).\n"
           "#\n"
           "#  fov_screen, fov_distance, fov_gap, fov_units\n"
           "#                   The field of view calculator's last measures: one monitor's\n"
           "#                   diagonal in inches (default 27), eyes to screen and the gap\n"
           "#                   between two screens' pictures in cm (defaults 70 and 0), and\n"
           "#                   the unit it shows them in: cm (default) or in.\n"
           "#\n"
           "#  show_hud ....... The yellow bar that marks the HUD on the game screen.\n"
           "#                   1 = shown (default), 0 = hidden\n"
           "#\n"
           "#  show_views ..... The outlines of the views on the game screen.\n"
           "#                   1 = shown (default), 0 = hidden\n"
           "# =============================================================================\n"
           "\n";
}

void save_settings()
{
    store::Settings s;
    s["hotkey"] = g_hotkey_text;
    s["show_views"] = g_show_views ? "1" : "0";
    s["show_hud"] = g_show_hud ? "1" : "0";
    s["language"] = g_lang_choice == i18n::Lang::count ? "auto" : i18n::code(g_lang_choice);
    s["screens_across"] = std::to_string(g_screens_across);
    s["max_backups"] = std::to_string(g_max_backups);
    char num[32];
    snprintf(num, sizeof(num), "%g", g_fov_screen_in);
    s["fov_screen"] = num;
    snprintf(num, sizeof(num), "%g", g_fov_distance_cm);
    s["fov_distance"] = num;
    snprintf(num, sizeof(num), "%g", g_fov_gap_cm);
    s["fov_gap"] = num;
    s["fov_units"] = g_fov_inches ? "in" : "cm";
    if (!store::write_settings(g_sl_dir / "settings.ini", s, settings_help()))
        log::line("app: could not write settings.ini");
}

// Where the window was left is state, not a setting: it has a file of its
// own, out of the way of the settings the user edits. In the game's ImGui
// units (a 1920x1080 screen; the game scales them to the real one).
fs::path window_file() { return g_sl_dir / "window.ini"; }

void save_window_place()
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%.0f %.0f %.0f %.0f", g_window[0], g_window[1], g_window[2], g_window[3]);
    store::Settings s;
    s["window"] = buf;
    s["page"] = std::to_string(g_page);
    if (!store::write_settings(window_file(), s,
                                  "# Written by Sightline: where its window was left. Nothing to edit here;\n"
                                  "# the settings are in settings.ini, in this folder.\n"))
        log::line("app: could not write %s", window_file().string().c_str());
}

bool parse_window_place(const std::string& text)
{
    float w[4];
    if (sscanf_s(text.c_str(), "%f %f %f %f", &w[0], &w[1], &w[2], &w[3]) != 4 || w[2] < 200 || w[3] < 150) return false;
    std::copy(w, w + 4, g_window);
    return true;
}

// At start, TSPE refused the saved key: "<why> - <what Sightline did>". The
// toast TSPE shows then is gone by the time the window opens; this line stays.
void hotkey_refused(const hotkey::Hotkey& key, host::Refusal why_code, const std::string& owner, const char* outcome)
{
    const std::string k = hotkey::format(key);
    char why[160];
    switch (why_code) {
    case host::Refusal::taken: snprintf(why, sizeof(why), T("%s is used by %s"), k.c_str(), owner.c_str()); break;
    case host::Refusal::types_text: snprintf(why, sizeof(why), T("%s types text, so it needs Ctrl or Alt"), k.c_str()); break;
    default: snprintf(why, sizeof(why), T("%s refused"), k.c_str()); break;
    }
    status(true, "%s - %s", why, outcome);
}

void load_settings()
{
    const store::Settings s = store::read_settings(g_sl_dir / "settings.ini");
    const store::Settings place = store::read_settings(window_file());
    if (auto it = place.find("window"); it != place.end()) parse_window_place(it->second);
    if (auto it = place.find("page"); it != place.end()) g_page = std::clamp(std::atoi(it->second.c_str()), 0, 5);
    if (auto it = s.find("max_backups"); it != s.end()) g_max_backups = std::clamp(std::atoi(it->second.c_str()), 1, 100);
    if (auto it = s.find("show_views"); it != s.end()) g_show_views = it->second != "0";
    if (auto it = s.find("show_hud"); it != s.end()) g_show_hud = it->second != "0";
    g_lang_choice = i18n::Lang::count;
    if (auto it = s.find("language"); it != s.end()) g_lang_choice = i18n::from_code(it->second); // "auto" or unknown: the game's
    if (auto it = s.find("screens_across"); it != s.end())
        g_screens_across = std::clamp(std::atoi(it->second.c_str()), 1, 6);
    auto number = [&](const char* key, float& out, float lo, float hi) {
        if (auto it = s.find(key); it != s.end()) {
            const float v = static_cast<float>(std::atof(it->second.c_str()));
            if (v >= lo && v <= hi) out = v;
        }
    };
    number("fov_screen", g_fov_screen_in, 10, 100);
    number("fov_distance", g_fov_distance_cm, 20, 300);
    number("fov_gap", g_fov_gap_cm, 0, 20);
    if (auto it = s.find("fov_units"); it != s.end()) g_fov_inches = it->second == "in";

    hotkey::Hotkey key = *hotkey::parse(hotkey::kDefault);
    g_hotkey_text = hotkey::kDefault;
    if (auto it = s.find("hotkey"); it != s.end()) {
        g_hotkey_text = it->second;
        if (auto parsed = hotkey::parse(it->second)) key = *parsed;
        else status(true, T("settings.ini: hotkey '%s' not understood - using %s"), it->second.c_str(), hotkey::kDefault);
    }
    host::Refusal why = host::Refusal::unknown;
    std::string owner;
    if (!host::set_hotkey(key, &why, &owner)) {
        const hotkey::Hotkey fallback = *hotkey::parse(hotkey::kDefault);
        char using_default[96];
        snprintf(using_default, sizeof(using_default), T("using %s"), hotkey::kDefault);
        if (host::set_hotkey(fallback)) hotkey_refused(key, why, owner, using_default);
        else hotkey_refused(key, why, owner, T("choose another hotkey in Settings"));
    }
    log::line("app: hotkey %s", hotkey::format(host::current_hotkey()).c_str());
    // First run, or a file from before a setting existed: write every key, so
    // the user can see what can be changed. Also when its notes are not this
    // version's (an update changed them, or they were edited): the values read
    // above are written back, only the notes change.
    const std::string text = read_bytes(g_sl_dir / "settings.ini");
    const bool old_notes = text.compare(0, settings_help().size(), settings_help()) != 0;
    if (!s.count("hotkey") || !s.count("show_views") || !s.count("show_hud") || !s.count("language") || !s.count("screens_across") || !s.count("max_backups") || old_notes)
        save_settings();
}

// What the game is running right now, as file bytes (the user's file is put back).
std::optional<std::string> current_game_bytes()
{
    const bool had_file = fs::exists(g_config_file);
    const std::string original = had_file ? read_bytes(g_config_file) : std::string();
    if (console::execute("multimon save", true) != console::kAccepted) return std::nullopt;
    std::string bytes = read_bytes(g_config_file);
    if (had_file) write_bytes(g_config_file, original);
    else fs::remove(g_config_file);
    return bytes;
}

// Run a configuration in the game WITHOUT making it the user's file: write it,
// reload, re-apply the HUD (reload ignores it), put the user's file back.
// Views renamed by the last run_config_bytes ("a b -> a_b, ..."), for the
// message of whoever called it; empty when none was.
std::string g_renamed_views;

bool run_config_bytes(const std::string& raw)
{
    // A layout made by hand or by another tool can name a view "my view": the
    // game loads it, but every command for it would reach only "my".
    std::vector<multimon::Rename> renames;
    const std::string bytes = multimon::fix_view_names(raw, &renames);
    g_renamed_views.clear();
    for (const multimon::Rename& r : renames)
        g_renamed_views += (g_renamed_views.empty() ? "" : ", ") + ("'" + r.from + "' -> " + r.to);
    for (const multimon::Rename& r : renames) log::line("app: view '%s' renamed to %s", r.from.c_str(), r.to.c_str());
    auto parsed = multimon::parse(bytes);
    if (!parsed.config) { status(true, T("Not a valid multimon_config: %s"), parsed.error.c_str()); return false; }
    // A file with no views crashes the game when it draws (see templates()).
    if (parsed.config->monitors.empty()) { status(true, T("This layout has no views: the game needs at least one")); return false; }
    const bool had_file = fs::exists(g_config_file);
    const std::string original = had_file ? read_bytes(g_config_file) : std::string();
    bool ok = write_bytes(g_config_file, bytes) && run("multimon reload");
    if (ok) {
        run(multimon::set_ui_command("normalized_ui_x", parsed.config->normalized_ui_x), true);
        run(multimon::set_ui_command("normalized_ui_width", parsed.config->normalized_ui_width), true);
    }
    if (had_file) write_bytes(g_config_file, original);
    else fs::remove(g_config_file);
    return ok && sync_from_game();
}

// --- Undo / redo ------------------------------------------------------------
//
// Before every change, checkpoint() keeps the layout the game is running (the
// same `multimon save` bytes a layout holds). Undo runs the previous one with
// run_config_bytes, so it covers everything: sliders, drags, flags, added or
// removed views, templates, panoramas and layouts. A reload rebuilds the
// views, so undo and redo can stutter once, like Revert.

constexpr size_t kUndoDepth = 30;
std::vector<std::string> g_undo, g_redo;

void checkpoint()
{
    if (g_mode != 4 || !console::available()) return;
    auto now = current_game_bytes();
    if (!now) return;
    if (!g_undo.empty() && multimon::without_unit_ids(g_undo.back()) == multimon::without_unit_ids(*now)) return; // nothing changed since
    g_undo.push_back(std::move(*now));
    if (g_undo.size() > kUndoDepth) g_undo.erase(g_undo.begin());
    g_redo.clear();
}

// Moves one step from `from` to the game, keeping the current state in `to`.
void step(std::vector<std::string>& from, std::vector<std::string>& to, const char* what)
{
    if (from.empty()) return;
    auto now = current_game_bytes();
    if (!now) { status(true, T("%s failed: could not read the running configuration"), what); return; }
    const std::string target = std::move(from.back());
    from.pop_back();
    if (!run_config_bytes(target)) {
        from.push_back(target);
        return;
    }
    to.push_back(std::move(*now));
    g_dirty = differs_from_file();
    status(false, T("%s (%zu more)"), what, from.size());
}

void undo() { step(g_undo, g_redo, T("Undone")); }
void redo() { step(g_redo, g_undo, T("Redone")); }

// One undo step per interaction: a slider drag sends dozens of values, but
// only the state before the first one is kept. Reset when nothing is held.
bool g_in_edit = false;

void before_change()
{
    if (g_in_edit) return;
    checkpoint();
    g_in_edit = true;
}

// Drag fields keep going when the cursor would reach the screen edge: while
// one is dragged the cursor is held still and hidden (host::hold_cursor).
// Sliders are left alone: their value is where the cursor is on the bar.
void keep_dragging()
{
    // From the press, not after ImGui's drag threshold: no jump at the start.
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) host::hold_cursor();
}

// --- Window sections ------------------------------------------------------


// --- Layouts ---------------------------------------------------------------

// One saved layout file, read once and kept until the file changes: its views
// draw the thumbnail and the summary, and find the layout the game runs.
struct LayoutEntry {
    std::string name;
    std::optional<Config> cfg; // empty: not a readable multimon_config
    std::string summary;
    fs::file_time_type time{};
    std::uintmax_t size = 0;
};
std::vector<LayoutEntry> g_layouts;
// The folder is read again every few seconds while the page is open, so a
// file copied in (e.g. from a friend) shows up without a button.
constexpr double kLayoutsRescanSeconds = 3.0;
double g_layouts_read_at = -1e9; // ImGui time of the last read; -1e9 = read now
// The layout the game is running: the last one loaded or saved, or one whose
// layout is the running one. "Changed" once the game no longer runs it.
std::string g_active_layout;
bool g_active_changed = false;

void refresh_layouts()
{
    std::vector<LayoutEntry> next;
    for (const std::string& name : store::list(g_sl_dir)) {
        const fs::path file = store::file_for(g_sl_dir, name);
        std::error_code ec;
        LayoutEntry e{name, std::nullopt, {}, fs::last_write_time(file, ec), fs::file_size(file, ec)};
        auto same = std::find_if(g_layouts.begin(), g_layouts.end(), [&](const LayoutEntry& o) {
            return o.name == e.name && o.time == e.time && o.size == e.size;
        });
        if (same != g_layouts.end()) e = *same; // unchanged: no need to read it again
        else if (auto bytes = store::load(g_sl_dir, name)) {
            e.cfg = multimon::parse(*bytes).config;
            e.summary = e.cfg ? multimon::summary(*e.cfg) : T("Not a multimon_config file");
        }
        next.push_back(std::move(e));
    }
    g_layouts = std::move(next);
    g_layouts_read_at = ImGui::GetTime();
}

// Which layout the game runs now. Compares the layout the window holds
// (g_cfg) with each layout's: no file is written, so it can run every frame.
void update_active_layout()
{
    if (!g_loaded) return;
    auto runs = [](const LayoutEntry& p) { return p.cfg && multimon::same_layout(*p.cfg, g_cfg); };
    for (const LayoutEntry& p : g_layouts)
        if (p.name == g_active_layout) {
            g_active_changed = !runs(p);
            if (!g_active_changed) return;
        }
    for (const LayoutEntry& p : g_layouts)
        if (runs(p)) { g_active_layout = p.name; g_active_changed = false; return; }
    if (std::none_of(g_layouts.begin(), g_layouts.end(), [](const LayoutEntry& p) { return p.name == g_active_layout; }))
        g_active_layout.clear(); // deleted or renamed outside Sightline
}

bool save_layout(const std::string& name, bool overwrite)
{
    auto bytes = current_game_bytes();
    if (!bytes) { status(true, T("Could not read the running configuration (multimon save refused)")); return false; }
    std::string err;
    if (!store::save(g_sl_dir, name, *bytes, overwrite, &err)) { status(true, T("Layout not saved: %s"), err.c_str()); return false; }
    g_active_layout = name;
    refresh_layouts();
    status(false, overwrite ? T("Layout '%s' updated with the current views") : T("Layout '%s' saved"), name.c_str());
    return true;
}

void load_layout(const std::string& name)
{
    checkpoint();
    auto bytes = store::load(g_sl_dir, name);
    if (!bytes) { status(true, T("Could not read layout '%s'"), name.c_str()); return; }
    if (run_config_bytes(*bytes)) {
        g_dirty = true;
        g_active_layout = name;
        if (g_renamed_views.empty()) status(false, T("Layout '%s' loaded - Save to keep it"), name.c_str());
        else
            status(false, T("Layout '%s' loaded - Save to keep it. Renamed views the game's commands cannot reach: %s"),
                   name.c_str(), g_renamed_views.c_str());
    }
}


// Sightline's default HUD: the whole game window. (The game's own templates
// put it on the center third, which suits triple screens; existing setups are
// never changed without the user asking.)
bool hud_full_screen()
{
    const bool ok = run(multimon::set_ui_command("normalized_ui_x", 0.0f)) &&
                    run(multimon::set_ui_command("normalized_ui_width", 1.0f));
    if (ok) {
        g_cfg.normalized_ui_x = 0.0f;
        g_cfg.normalized_ui_width = 1.0f;
        g_dirty = true;
    }
    return ok;
}


// Flags go through the file: `multimon set <m> render_interior true` is
// accepted but IGNORED by ATS 1.62.1.1 (the game kept false), while the file
// format accepts true. So: save the running state to the file, change that
// one line, reload it into the game, read back what the game holds, and put
// the user's file back exactly.
void apply_with_reload(const std::vector<std::string>& monitors, const Attribute& a, bool expected)
{
    const bool had_file = fs::exists(g_config_file);
    const std::string original = had_file ? read_bytes(g_config_file) : std::string();
    bool ok = console::execute("multimon save") == console::kAccepted;
    if (ok) {
        std::optional<std::string> text = read_bytes(g_config_file);
        for (const std::string& monitor : monitors) {
            text = multimon::patch_attribute(*text, monitor, a.name, expected ? "true" : "false");
            if (!text) {
                log::line("app: could not find %s.%s in the saved configuration", monitor.c_str(), a.name);
                break;
            }
        }
        ok = text && write_bytes(g_config_file, *text) && console::execute("multimon reload") == console::kAccepted;
    }
    auto r = multimon::load_file(g_config_file.wstring());
    if (had_file) write_bytes(g_config_file, original);
    else fs::remove(g_config_file);
    if (!ok || !r.config) {
        status(true, T("Could not apply %s through the file"), a.name);
        return;
    }
    g_cfg = *r.config;
    for (const Monitor& m : g_cfg.monitors) {
        if (std::find(monitors.begin(), monitors.end(), m.name) == monitors.end()) continue;
        const bool held = m.*(a.flag);
        log::line("app: %s.%s - sent %s, game holds %s", m.name.c_str(), a.name, expected ? "true" : "false",
                  held ? "true" : "false");
        if (held != expected) status(true, T("The game kept %s = %s on '%s' (sent %s)"), a.name, held ? "true" : "false",
                                     m.name.c_str(), expected ? "true" : "false");
    }
}

// A flag whose OFF state is dangerous waits here for confirmation.
struct PendingDanger {
    bool open = false;
    std::string monitor;
    const Attribute* attr = nullptr;
} g_danger;


// The reload rebuilds g_cfg.monitors, so it must not run while the UI is
// iterating over them: it is queued and done at the end of draw().
struct PendingReload {
    bool due = false;
    std::string monitor;
    const Attribute* attr = nullptr;
    bool expected = false;
} g_reload;

void send_flag(Monitor& m, const Attribute& a)
{
    // Queued: applied through the file at the end of the frame (see apply_with_reload).
    g_reload = {true, m.name, &a, m.*(a.flag)};
    g_dirty = true;
}


// Inside a BeginPopupModal: a click outside the window, or Esc, means Cancel
// (every question here has a Cancel that changes nothing). The caller closes
// the window with its own Cancel code when this returns true.
bool dismissed()
{
    const bool outside = ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                         !ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    return outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
}

void draw_danger_popup()
{
    if (g_danger.open) {
        ImGui::OpenPopup("danger_flag");
        g_danger.open = false;
    }
    if (!ImGui::BeginPopupModal("danger_flag", nullptr, kModalFlags)) return;
    if (g_danger.attr) {
        ImGui::Text(T("Turn %s OFF on '%s'?"), g_danger.attr->name, g_danger.monitor.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.6f, 0.4f, 1));
        ImGui::TextUnformatted(T(g_danger.attr->danger_off));
        ImGui::PopStyleColor();
    }
    if (ImGui::Button(T("Turn off anyway"))) {
        checkpoint();
        for (Monitor& m : g_cfg.monitors) {
            if (m.name == g_danger.monitor && g_danger.attr) {
                m.*(g_danger.attr->flag) = false;
                send_flag(m, *g_danger.attr);
                break;
            }
        }
        g_danger.attr = nullptr;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(T("Cancel")) || dismissed()) {
        g_danger.attr = nullptr;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}


const Attribute& attribute(const char* name); // on-screen editor section

// Panorama: N views turned to cover an angle of the horizon (multimon.h).
multimon::Panorama g_pano;
bool g_pano_hide_cab = false;

void build_panorama()
{
    const std::vector<std::string> cmds = multimon::panorama_commands(g_pano);
    if (cmds.empty()) { status(true, T("Panorama: %.0f\xC2\xB0 over %d views is not possible"), g_pano.total_deg, g_pano.views); return; }
    // The commands start with `init empty`: if one fails half-way, the game
    // could be left with no views, which crashes it when it draws. Go back
    // to the views from before (the checkpoint taken by the caller).
    for (const std::string& c : cmds) {
        if (!run(c)) { // run() already reported which command failed
            if (!g_undo.empty()) step(g_undo, g_redo, T("Panorama failed, views put back"));
            else sync_from_game();
            return;
        }
    }
    hud_full_screen();
    if (!sync_from_game()) return;
    if (g_pano_hide_cab) {
        // Like every flag: the file accepts it, `multimon set` ignores it.
        std::vector<std::string> names;
        for (const Monitor& m : multimon::panorama_views(g_pano)) names.push_back(m.name);
        apply_with_reload(names, attribute("render_interior"), false);
    }
    g_dirty = true;
    status(false, T("Panorama: %d views x %.1f\xC2\xB0 = %.0f\xC2\xB0%s"), g_pano.views, g_pano.total_deg / g_pano.views,
           g_pano.total_deg, g_pano_hide_cab ? T(", cabin hidden") : "");
}



// --- On-screen layout editor ---------------------------------------------
//
// The views are drawn on ImGui's background layer (under the Sightline window,
// over the game). The mouse acts on them only where it is not over an ImGui
// window. Geometry and snapping: layout.h (tested offline).

layout::Normalized normalized_of(const Monitor& m)
{
    return {m.normalized_x, m.normalized_y, m.normalized_width, m.normalized_height};
}

const Attribute& attribute(const char* name)
{
    for (const Attribute& a : multimon::monitor_attributes())
        if (std::strcmp(a.name, name) == 0) return a;
    return multimon::monitor_attributes().front(); // unreachable: names below exist in the table
}

void send_number(Monitor& m, const char* name, float value)
{
    const Attribute& a = attribute(name);
    m.*(a.number) = value;
    run(multimon::set_command(m.name, a, m), true);
    g_dirty = true;
}

// Edges of the physical monitors, in the game window's ImGui coordinates.
// Only those that cross the window are useful.
void add_physical_monitor_guides(layout::Guides& g, float w, float h)
{
    HWND hwnd = static_cast<HWND>(host::window());
    RECT client{};
    if (!hwnd || !GetClientRect(hwnd, &client) || client.right <= 0 || client.bottom <= 0) return;
    POINT origin{0, 0};
    ClientToScreen(hwnd, &origin);
    struct Ctx {
        std::vector<RECT> rects;
    } ctx;
    EnumDisplayMonitors(nullptr, nullptr,
                        [](HMONITOR, HDC, LPRECT r, LPARAM p) -> BOOL {
                            reinterpret_cast<Ctx*>(p)->rects.push_back(*r);
                            return TRUE;
                        },
                        reinterpret_cast<LPARAM>(&ctx));
    const float sx = w / static_cast<float>(client.right), sy = h / static_cast<float>(client.bottom);
    for (const RECT& r : ctx.rects) {
        for (LONG x : {r.left, r.right}) {
            const float px = (x - origin.x) * sx;
            if (px > 0.5f && px < w - 0.5f) g.xs.push_back(px);
        }
        for (LONG y : {r.top, r.bottom}) {
            const float py = (y - origin.y) * sy;
            if (py > 0.5f && py < h - 0.5f) g.ys.push_back(py);
        }
    }
}

layout::Guides build_guides(const std::string& dragged, float w, float h)
{
    layout::Guides g;
    g.xs = {0, w * 0.5f, w};
    g.ys = {0, h * 0.5f, h};
    add_physical_monitor_guides(g, w, h);
    for (int k = 1; k < g_screens_across; ++k) g.xs.push_back(w * k / g_screens_across);
    for (const Monitor& m : g_cfg.monitors) {
        if (m.name == dragged) continue;
        const layout::Rect r = layout::to_screen(normalized_of(m), w, h);
        g.xs.insert(g.xs.end(), {r.x0, r.x1});
        g.ys.insert(g.ys.end(), {r.y0, r.y1});
    }
    g.xs.push_back(g_cfg.normalized_ui_x * w);
    g.xs.push_back((g_cfg.normalized_ui_x + g_cfg.normalized_ui_width) * w);
    return g;
}

Monitor* find_monitor(const std::string& name)
{
    for (Monitor& m : g_cfg.monitors)
        if (m.name == name) return &m;
    return nullptr;
}

ImGuiMouseCursor cursor_for(unsigned grip)
{
    using namespace layout;
    if (grip == kMove) return ImGuiMouseCursor_ResizeAll;
    if (grip == (kLeft | kTop) || grip == (kRight | kBottom)) return ImGuiMouseCursor_ResizeNWSE;
    if (grip == (kRight | kTop) || grip == (kLeft | kBottom)) return ImGuiMouseCursor_ResizeNESW;
    if (grip & (kLeft | kRight)) return ImGuiMouseCursor_ResizeEW;
    if (grip & (kTop | kBottom)) return ImGuiMouseCursor_ResizeNS;
    return ImGuiMouseCursor_Arrow;
}

// Resize ends here, with all four values at once. A view that shrinks sends
// its size first and one that grows its position first, so it never pokes
// out of the window in between.
void finish_resize(Monitor& m, const layout::Normalized& n)
{
    const bool shrink_w = n.width < m.normalized_width, shrink_h = n.height < m.normalized_height;
    auto size_w = [&] { if (n.width != m.normalized_width) send_number(m, "normalized_width", n.width); };
    auto size_h = [&] { if (n.height != m.normalized_height) send_number(m, "normalized_height", n.height); };
    auto pos_x = [&] { if (n.x != m.normalized_x) send_number(m, "normalized_x", n.x); };
    auto pos_y = [&] { if (n.y != m.normalized_y) send_number(m, "normalized_y", n.y); };
    if (shrink_w) { size_w(); pos_x(); } else { pos_x(); size_w(); }
    if (shrink_h) { size_h(); pos_y(); } else { pos_y(); size_h(); }
    status(false, T("'%s' resized to %.2f%% x %.2f%% at %.2f%%, %.2f%%"), m.name.c_str(), n.width * 100, n.height * 100, n.x * 100, n.y * 100);
}

void update_view_drag(float w, float h)
{
    ViewDrag& d = g_view_drag;
    Monitor* m = find_monitor(d.monitor);
    if (!m) { d.active = false; return; }

    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetMouseCursor(cursor_for(d.grip));
    // A click only selects. Without this, clicking a view that sticks out of
    // the window would pull it back inside (the drag keeps views inside).
    if (!d.moved) {
        const float mx = io.MousePos.x - d.mouse0.x, my = io.MousePos.y - d.mouse0.y;
        d.moved = mx * mx + my * my > 3.0f * 3.0f;
        if (d.moved) checkpoint(); // the view has not been sent anywhere yet
        if (!d.moved) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) d.active = false;
            return;
        }
    }
    layout::DragParams p;
    p.screen_w = w;
    p.screen_h = h;
    p.snap = !io.KeyAlt;
    p.symmetric = io.KeyCtrl;
    d.now = layout::drag(d.start, d.grip, io.MousePos.x - d.mouse0.x, io.MousePos.y - d.mouse0.y, d.guides, p);
    const layout::Normalized n = layout::to_normalized(d.now.rect, w, h);

    if (d.grip == layout::kMove) {
        // Moving does not stutter the game: live, but only what changed.
        if (n.x != d.sent.x) send_number(*m, "normalized_x", n.x);
        if (n.y != d.sent.y) send_number(*m, "normalized_y", n.y);
        d.sent = n;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            d.active = false;
            status(false, T("'%s' moved to %.2f%%, %.2f%%"), m->name.c_str(), n.x * 100, n.y * 100);
        }
        return;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        d.active = false;
        const layout::Normalized before = normalized_of(*m);
        if (n.x != before.x || n.y != before.y || n.width != before.width || n.height != before.height)
            finish_resize(*m, n);
    }
}

void draw_label(ImDrawList* dl, ImVec2 pos, ImU32 color, const char* text)
{
    const ImVec2 size = ImGui::CalcTextSize(text);
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x + 8, pos.y + size.y + 4), IM_COL32(0, 0, 0, 170), 3.0f);
    dl->AddText(ImVec2(pos.x + 4, pos.y + 2), color, text);
}

void draw_views()
{
    const ImGuiIO& io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (!g_show_views) g_view_drag.active = false; // hidden views cannot be dragged
    if ((!g_show_views && !g_show_hud) || !g_loaded || g_mode != 4 || w <= 0 || h <= 0) {
        g_view_drag.active = false;
        return;
    }
    if (g_selected >= static_cast<int>(g_cfg.monitors.size())) g_selected = -1;

    // --- interaction: only on the bare game screen, never through a window or popup
    constexpr float kBorder = 10.0f;
    if (!g_show_views) {
        // only the HUD mark below: nothing to grab on the screen
    } else if (g_view_drag.active) {
        update_view_drag(w, h);
    } else if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !ImGui::IsAnyItemActive() &&
               !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && console::available()) {
        // The selected view wins, then the views drawn last (on top).
        int hit = -1;
        unsigned grip = layout::kNone;
        auto try_hit = [&](int i) {
            if (hit >= 0 || i < 0) return;
            const layout::Rect r = layout::to_screen(normalized_of(g_cfg.monitors[i]), w, h);
            const unsigned g = layout::hit_test(r, io.MousePos.x, io.MousePos.y, kBorder);
            if (g != layout::kNone) { hit = i; grip = g; }
        };
        try_hit(g_selected);
        for (int i = static_cast<int>(g_cfg.monitors.size()) - 1; i >= 0; --i) try_hit(i);
        if (hit >= 0) {
            ImGui::SetMouseCursor(cursor_for(grip));
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const Monitor& m = g_cfg.monitors[hit];
                g_selected = hit;
                g_select_request = hit;
                ViewDrag& d = g_view_drag;
                d.active = true;
                d.monitor = m.name;
                d.grip = grip;
                d.start = layout::to_screen(normalized_of(m), w, h);
                d.mouse0 = io.MousePos;
                d.guides = build_guides(m.name, w, h);
                d.now = {d.start};
                d.sent = normalized_of(m);
                d.moved = false;
            }
        }
    }

    // --- drawing
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 kAccent = IM_COL32(40, 200, 255, 255);
    const ImU32 kOther = IM_COL32(220, 220, 220, 120);
    const ImU32 kGuide = IM_COL32(255, 80, 200, 220);

    // HUD span: a thin bar along the bottom of the screen.
    if (g_show_hud) {
        const float ui0 = g_cfg.normalized_ui_x * w, ui1 = (g_cfg.normalized_ui_x + g_cfg.normalized_ui_width) * w;
        dl->AddRectFilled(ImVec2(ui0, h - 4), ImVec2(ui1, h), IM_COL32(255, 200, 60, 140));
        draw_label(dl, ImVec2(ui0 + 4, h - 26), IM_COL32(255, 200, 60, 230), T("HUD"));
    }
    if (!g_show_views) return;

    // Where the joined screens meet (Eyefinity / Surround): dashed lines.
    for (int k = 1; k < g_screens_across; ++k) {
        const float x = w * k / g_screens_across;
        for (float y = 0; y < h; y += 16) dl->AddLine(ImVec2(x, y), ImVec2(x, std::min(y + 8, h)), IM_COL32(255, 160, 40, 200), 2.0f);
    }

    for (int i = 0; i < static_cast<int>(g_cfg.monitors.size()); ++i) {
        const Monitor& m = g_cfg.monitors[i];
        const bool dragging = g_view_drag.active && g_view_drag.monitor == m.name;
        const layout::Rect r = dragging ? g_view_drag.now.rect : layout::to_screen(normalized_of(m), w, h);
        const bool sel = i == g_selected || dragging;
        const ImVec2 a(r.x0, r.y0), b(r.x1, r.y1);
        if (sel) {
            dl->AddRectFilled(a, b, IM_COL32(40, 200, 255, 28));
            // Inset so the outline stays visible at the window edges.
            dl->AddRect(ImVec2(a.x + 1.5f, a.y + 1.5f), ImVec2(b.x - 1.5f, b.y - 1.5f), kAccent, 0, 0, 3.0f);
        } else {
            dl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), kOther, 0, 0, 1.5f);
        }
        const layout::Normalized n = dragging ? layout::to_normalized(r, w, h) : normalized_of(m);
        char text[128];
        if (sel) snprintf(text, sizeof(text), T("%s   left %.1f%%  top %.1f%%  width %.1f%%  height %.1f%%"), m.name.c_str(), n.x * 100, n.y * 100, n.width * 100, n.height * 100);
        else snprintf(text, sizeof(text), "%s", m.name.c_str());
        draw_label(dl, ImVec2(a.x + 8, a.y + 8), sel ? kAccent : kOther, text);
        if (dragging && g_view_drag.grip != layout::kMove)
            draw_label(dl, ImVec2(a.x + 8, a.y + 32), IM_COL32(255, 220, 120, 255), T("release to apply the new size"));
    }

    if (g_view_drag.active) {
        const layout::DragResult& s = g_view_drag.now;
        if (s.snapped_x) dl->AddLine(ImVec2(s.guide_x, 0), ImVec2(s.guide_x, h), kGuide, 1.5f);
        if (s.snapped_y) dl->AddLine(ImVec2(0, s.guide_y), ImVec2(w, s.guide_y), kGuide, 1.5f);
    }
}

// "Hotkey: Ctrl+Shift+M [Change]". Change waits for a new combination, applies
// it at once and writes settings.ini (no reload needed).


// --- Pages ------------------------------------------------------------------
//
// The window is a side menu of pages. The fields use plain names and units
// (percent, degrees); the name in multimon_config.sii is in each tooltip.

enum Page { kLayout, kStart, kHud, kLayouts, kBackups, kSettings, kPageCount };
const char* const kPageNames[kPageCount] = {TN("Views"), TN("Start from..."), TN("HUD"), TN("Layouts"), TN("Backups"), TN("Settings")};

#define DEG "%.1f\xC2\xB0" // "12.5 degrees", with the degree sign
#define DEG_SIGN "\xC2\xB0"

// One field of a view, shown in friendly terms. scale: shown = stored * scale
// (100 for the 0..1 values, shown as percent). comp: x/y/z of a vector.
struct Field {
    const char* attr;
    int comp;
    const char* label;
    float scale;
    const char* fmt;
    const char* help; // nullptr: the attribute's own help
    bool zero_auto = false; // 0 means "the game decides": shown as "Auto"
};

struct FieldGroup {
    const char* title;
    bool advanced;
    std::vector<Field> fields;
};

const std::vector<FieldGroup>& field_groups()
{
    static const std::vector<FieldGroup> groups = {
        {TN("POSITION ON SCREEN"), false,
         {{"normalized_x", -1, TN("Left"), 100, "%.2f %%", TN("Left edge of the view, from the left of the game window.")},
          {"normalized_y", -1, TN("Top"), 100, "%.2f %%", TN("Top edge of the view, from the top of the game window.")},
          {"normalized_width", -1, TN("Width"), 100, "%.2f %%", TN("Width of the view, part of the game window's width.")},
          {"normalized_height", -1, TN("Height"), 100, "%.2f %%", TN("Height of the view, part of the game window's height.")}}},
        {TN("DIRECTION"), false,
         {{"heading_offset", -1, TN("Turn"), 1, DEG, TN("Turns the view: positive to the left, negative to the right.")},
          {"pitch_offset", -1, TN("Tilt"), 1, DEG, TN("Tilts the view up or down.")},
          {"roll_offset", -1, TN("Roll"), 1, DEG, TN("Rotates the view around its center.")}}},
        {TN("FIELD OF VIEW"), false,
         {{"horizontal_fov_override", -1, TN("Horizontal"), 1, DEG,
           TN("Auto (0) = the game's own field of view.\nSet it and the vertical one follows the shape of the view."), true},
          {"vertical_fov_override", -1, TN("Vertical"), 1, DEG,
           TN("Auto (0) = it follows the horizontal one and the shape of the view.\nSet it and the horizontal one follows instead."), true}}},
        {TN("CAMERA POSITION"), false,
         {{"camera_space_offset", 0, TN("Sideways"), 1, "%.2f m", TN("Moves this view's camera: - left, + right.")},
          {"camera_space_offset", 1, TN("Up / down"), 1, "%.2f m", TN("Moves this view's camera: - down, + up.")},
          {"camera_space_offset", 2, TN("Forward / back"), 1, "%.2f m", TN("Moves this view's camera: - forward, + back.")}}},
        {TN("WHAT IS DRAWN"), false,
         {{"render_interior", -1, TN("Cabin interior"), 1, nullptr, nullptr},
          {"render_exterior", -1, TN("World outside"), 1, nullptr, nullptr}}},
        {TN("Advanced"), true,
         {{"horizontal_fov_relative_offset", -1, TN("Turn, in views"), 1, "%.2f x",
           TN("Turns the view by whole views: 1 = one view to the side.\n"
              "Measured with the primary view's field of view. Added to Turn.")},
          {"vertical_fov_relative_offset", -1, TN("Tilt, in views"), 1, "%.2f x",
           TN("Tilts the view by whole views, measured with the primary view's field of view. Added to Tilt.")},
          {"frustum_subrect_x", -1, TN("Crop left"), 100, "%.2f %%", nullptr},
          {"frustum_subrect_y", -1, TN("Crop top"), 100, "%.2f %%", nullptr},
          {"frustum_subrect_width", -1, TN("Crop width"), 100, "%.2f %%", nullptr},
          {"frustum_subrect_height", -1, TN("Crop height"), 100, "%.2f %%", nullptr}}},
    };
    return groups;
}

void draw_field(Monitor& m, const Field& f)
{
    const Attribute& a = attribute(f.attr);
    char id[96];
    snprintf(id, sizeof(id), "##%s.%s.%d", m.name.c_str(), a.name, f.comp);
    char help[700];
    snprintf(help, sizeof(help), T("%s\n\nIn multimon_config.sii: %s%s"), T(f.help ? f.help : a.help), a.name,
             a.heavy ? T("\nApplied when you let go: changing it live makes the game stutter.") : "");
    // The leading "\n" of the key stays: it is the line break before the warning.
    const char* warning = a.danger_off ? T("\nWARNING: turning it off crashed the game in testing.") : nullptr;
    if (std::strcmp(a.name, "horizontal_fov_override") == 0) {
        if (theme::row_with_calculator(T(f.label), help, T("Work it out from your screen and how far you sit"), warning)) {
            g_fov_view = m.name;
            g_open_fov_calc = true;
        }
    } else {
        theme::row(T(f.label), help, 0.0f, warning);
    }

    // A number that differs from multimon_config.sii gets a reset button.
    float* value = a.kind == Kind::number ? &(m.*(a.number)) : a.kind == Kind::vec3 ? &(m.*(a.vec3))[f.comp] : nullptr;
    bool from_file = true;
    const float* saved = value ? saved_value(m.name, a, f.comp, &from_file) : nullptr;
    const bool differs = saved && std::fabs(*saved - *value) > 1e-5f;

    bool changed = false;
    if (value) {
        float v = *value * f.scale;
        // "Auto" instead of "0.0°": zero is not a zero-degree view, it lets the game decide.
        const char* fmt = f.zero_auto && v == 0.0f ? T("Auto") : f.fmt;
        changed = theme::drag_float(id, &v, a.speed * f.scale, a.min * f.scale, a.max * f.scale, fmt);
        if (changed) *value = v / f.scale;
        keep_dragging();
    } else {
        changed = ImGui::Checkbox(id, &(m.*(a.flag)));
    }
    // The game still holds the old value here: nothing has been sent yet.
    if (changed && !(a.kind == Kind::flag && a.danger_off && !(m.*(a.flag)))) before_change();
    const bool released = ImGui::IsItemDeactivatedAfterEdit(); // before the reset button: it is an item too

    if (differs) {
        char tip[96];
        snprintf(tip, sizeof(tip), f.zero_auto && *saved == 0.0f ? T("Auto") : f.fmt, *saved * f.scale);
        const std::string tooltip = i18n::format(from_file ? T("Back to the saved value: %s") : T("Back to its first value: %s"), tip);
        ImGui::PushID(id);
        const bool reset = theme::reset_button(tooltip.c_str());
        ImGui::PopID();
        if (reset) {
            checkpoint();
            *value = *saved;
            run(multimon::set_command(m.name, a, m));
            g_dirty = true;
            return;
        }
    }

    if (a.kind == Kind::flag) {
        if (!changed) return;
        if (a.danger_off && !(m.*(a.flag))) {
            m.*(a.flag) = true; // not yet: ask first
            g_danger = {true, m.name, &a};
            return;
        }
        send_flag(m, a);
        return;
    }
    if (a.heavy) {
        // Resizing a view stutters the game even at 4 updates/s (the engine
        // rebuilds that view's render targets), so apply once, on release.
        if (released) {
            run(multimon::set_command(m.name, a, m));
            g_dirty = true;
        }
        return;
    }
    if (changed) {
        run(multimon::set_command(m.name, a, m), true);
        g_dirty = true;
    }
}

bool differs(float a, float b) { return std::fabs(a - b) > 1e-5f; }

// The reset button for number fields outside the view attributes (those are
// in draw_field), in the slot theme::row() keeps beside the field. Call it
// right after the field (after any IsItem... check): if (reset_clicked(...)) ...
bool reset_clicked(const char* id, bool show, const char* fmt, float ref_shown, const char* what = T("Back to"))
{
    if (!show) return false;
    char value[64];
    snprintf(value, sizeof(value), fmt, ref_shown);
    const std::string tip = std::string(what) + ": " + value;
    ImGui::PushID(id);
    const bool clicked = theme::reset_button(tip.c_str());
    ImGui::PopID();
    return clicked;
}

// Right-aligns the next `width` pixels of widgets on the current line.
void align_right(float width)
{
    ImGui::SameLine();
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > width) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - width);
}

void open_folder(const fs::path& dir)
{
    std::error_code ec;
    fs::create_directories(dir, ec);
    ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// --- Page: Layout -------------------------------------------------------------

bool g_open_add_view = false;
char g_add_name[32] = "";
float g_add_rect[4] = {0, 0, 100, 100};      // percent
float g_add_suggested[4] = {0, 0, 100, 100}; // what prepare_add_view proposed (reset target)

// Suggests a name and a place for a new view: right of the last one.
void prepare_add_view()
{
    int n = static_cast<int>(g_cfg.monitors.size()) + 1;
    for (;; ++n) {
        snprintf(g_add_name, sizeof(g_add_name), "view%d", n);
        bool used = false;
        for (const Monitor& m : g_cfg.monitors) used |= m.name == g_add_name;
        if (!used) break;
    }
    g_add_rect[0] = 0, g_add_rect[1] = 0, g_add_rect[2] = 100, g_add_rect[3] = 100;
    if (!g_cfg.monitors.empty()) {
        const Monitor& last = g_cfg.monitors.back();
        const float right = (last.normalized_x + last.normalized_width) * 100;
        g_add_rect[2] = last.normalized_width * 100;
        g_add_rect[0] = right + g_add_rect[2] <= 100.01f ? right : 0;
        g_add_rect[1] = last.normalized_y * 100;
        g_add_rect[3] = last.normalized_height * 100;
    }
    std::copy(g_add_rect, g_add_rect + 4, g_add_suggested);
}

void draw_add_view_popup()
{
    if (g_open_add_view) {
        prepare_add_view();
        ImGui::OpenPopup("add_view");
        g_open_add_view = false;
    }
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 26, 0));
    if (!ImGui::BeginPopupModal("add_view", nullptr, kModalFlags)) return;
    theme::page_title(T("New view"));
    theme::row(T("Name"), T("Letters, digits and '_' only. 'ui' is reserved by the game."));
    // Ready to type: the suggested name is selected, Enter adds the view.
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##add_name", g_add_name, sizeof(g_add_name),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const char* labels[] = {TN("Left"), TN("Top"), TN("Width"), TN("Height")};
    for (int i = 0; i < 4; ++i) {
        theme::row(T(labels[i]), T("Part of the game window, in percent."));
        char id[16];
        snprintf(id, sizeof(id), "##add%d", i);
        const bool show = differs(g_add_rect[i], g_add_suggested[i]);
        theme::drag_float(id, &g_add_rect[i], 0.1f, 0, 100, "%.2f %%");
        keep_dragging();
        if (reset_clicked(id, show, "%.2f %%", g_add_suggested[i], T("Back to the suggestion"))) g_add_rect[i] = g_add_suggested[i];
    }
    const bool ok = valid_name(g_add_name);
    if (!ok) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), T("Letters, digits and '_' only ('ui' is reserved)."));
    ImGui::Spacing();
    ImGui::BeginDisabled(!ok);
    if (theme::primary_button(T("Add view"), true) || (enter && ok)) {
        char cmd[160];
        snprintf(cmd, sizeof(cmd), "multimon add %s %g %g %g %g", g_add_name, g_add_rect[0] / 100, g_add_rect[1] / 100,
                 g_add_rect[2] / 100, g_add_rect[3] / 100);
        checkpoint();
        if (run(cmd) && sync_from_game()) {
            g_dirty = true;
            status(false, T("Added view '%s'"), g_add_name);
            for (size_t i = 0; i < g_cfg.monitors.size(); ++i)
                if (g_cfg.monitors[i].name == g_add_name) g_select_request = static_cast<int>(i);
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(T("Cancel")) || dismissed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// A view's name only shows in Sightline (tabs, labels on the screen), but it
// is how the game's commands find the view. There is no rename command: the
// running layout is written with the new name and reloaded, like the flags.
char g_rename_view_buf[32] = "";

bool rename_view(const std::string& from, const std::string& to)
{
    checkpoint();
    const auto bytes = current_game_bytes();
    const auto renamed = bytes ? multimon::patch_attribute(*bytes, from, "name", to) : std::nullopt;
    if (!renamed) { status(true, T("Could not rename '%s': the running layout could not be read"), from.c_str()); return false; }
    if (!run_config_bytes(*renamed)) return false;
    g_dirty = true;
    status(false, T("View '%s' renamed to '%s'"), from.c_str(), to.c_str());
    for (size_t i = 0; i < g_cfg.monitors.size(); ++i)
        if (g_cfg.monitors[i].name == to) g_select_request = static_cast<int>(i); // keep its tab open
    return true;
}

// Returns true when the view was renamed (the list of views was rebuilt).
bool draw_rename_view_popup(const std::string& name)
{
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 26, 0));
    if (!ImGui::BeginPopupModal("rename_view", nullptr, kModalFlags)) return false;
    theme::page_title(T("Rename view"));
    theme::row(T("Name"), T("Letters, digits and '_' only. 'ui' is reserved by the game."));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##rename_view", g_rename_view_buf, sizeof(g_rename_view_buf),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const std::string to = g_rename_view_buf;
    const bool taken = to != name && std::any_of(g_cfg.monitors.begin(), g_cfg.monitors.end(), [&](const Monitor& o) { return o.name == to; });
    const bool ok = valid_name(g_rename_view_buf) && !taken;
    if (!valid_name(g_rename_view_buf)) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), T("Letters, digits and '_' only ('ui' is reserved)."));
    else if (taken) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), T("Another view has this name."));
    ImGui::Spacing();
    bool renamed = false;
    ImGui::BeginDisabled(!ok);
    if (theme::primary_button(T("Rename"), true) || (enter && ok)) {
        ImGui::CloseCurrentPopup();
        renamed = to != name && rename_view(name, to);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(T("Cancel")) || dismissed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return renamed;
}

// No confirmation: Undo brings the view back, and the file only changes on Save.
// The last view stays: the game crashes drawing a layout with no views.
void remove_view(const std::string& name)
{
    if (g_cfg.monitors.size() <= 1) { status(true, T("The last view cannot be removed: the game needs at least one")); return; }
    checkpoint();
    if (run("multimon remove " + name) && sync_from_game()) {
        g_dirty = true;
        status(false, T("Removed '%s' - Ctrl+Z brings it back"), name.c_str());
    }
}

// Returns false when the list of views was rebuilt (stop drawing it this frame).
bool draw_view(Monitor& m)
{
    const bool primary = !g_cfg.monitors.empty() && &m == &g_cfg.monitors.front();
    if (primary) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::accent(), T("Primary view"));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("Its field of view is the base for 'in views' turns.\nUsually the center one."));
    } else if (ImGui::Button(T("Make primary"))) {
        checkpoint();
        const std::string name = m.name; // `m` is invalid after the sync (the list is rebuilt)
        if (run("multimon make_primary " + name) && sync_from_game()) {
            g_dirty = true;
            status(false, T("'%s' is now the primary view"), name.c_str());
        }
        return false;
    }
    if (!primary && ImGui::IsItemHovered()) ImGui::SetTooltip(T("The primary view's field of view is the base for 'in views' turns.\nUsually the center one."));
    // Actions on the view itself, together on the right.
    align_right(theme::button_width(T("Rename")) + ImGui::GetStyle().ItemSpacing.x + theme::button_width(T("Remove view")));
    if (ImGui::Button(T("Rename"))) {
        snprintf(g_rename_view_buf, sizeof(g_rename_view_buf), "%s", m.name.c_str());
        ImGui::OpenPopup("rename_view");
    }
    ImGui::SameLine();
    const bool last = g_cfg.monitors.size() <= 1;
    ImGui::BeginDisabled(last);
    const bool remove = ImGui::Button(T("Remove view"));
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(last ? T("The game needs at least one view.") : T("Delete key. Undo (Ctrl+Z) brings it back."));
    if (remove) {
        remove_view(std::string(m.name)); // `m` is invalid after this
        return false;
    }
    if (draw_rename_view_popup(m.name)) return false; // the list was rebuilt

    for (const FieldGroup& g : field_groups()) {
        if (g.advanced) {
            ImGui::Spacing();
            if (!theme::section(T(g.title), false)) continue;
        } else {
            theme::group(T(g.title));
        }
        for (const Field& f : g.fields) draw_field(m, f);
    }
    return true;
}

// --- Field of view calculator ---------------------------------------------------

multimon::Screens fov_screens()
{
    multimon::Screens s;
    s.diagonal_cm = g_fov_screen_in * 2.54f;
    s.distance_cm = g_fov_distance_cm;
    s.gap_cm = g_fov_gap_cm;
    s.across = std::max<int>(1, static_cast<int>(g_cfg.monitors.size())); // one screen per view
    // The shape of one screen, from the game window's real pixels.
    float w = ImGui::GetIO().DisplaySize.x, h = ImGui::GetIO().DisplaySize.y;
    RECT client{};
    if (HWND hwnd = static_cast<HWND>(host::window()); hwnd && GetClientRect(hwnd, &client) && client.right > 0 && client.bottom > 0) {
        w = static_cast<float>(client.right);
        h = static_cast<float>(client.bottom);
    }
    if (w > 0 && h > 0) s.aspect = w / s.across / h;
    return s;
}

// A length field shown in cm or inches, kept in cm.
bool length_field(const char* id, float* cm, float lo_cm, float hi_cm)
{
    float v = g_fov_inches ? *cm / 2.54f : *cm;
    const bool changed = theme::drag_float(id, &v, g_fov_inches ? 0.1f : 0.5f, g_fov_inches ? lo_cm / 2.54f : lo_cm,
                                           g_fov_inches ? hi_cm / 2.54f : hi_cm, g_fov_inches ? "%.1f in" : "%.1f cm");
    if (changed) *cm = std::clamp(g_fov_inches ? v * 2.54f : v, lo_cm, hi_cm);
    keep_dragging();
    return changed;
}

void set_view_values(Monitor& m, const char* attr, float value)
{
    const Attribute& a = attribute(attr);
    m.*(a.number) = value;
    run(multimon::set_command(m.name, a, m));
}

void draw_fov_popup()
{
    if (g_open_fov_calc) {
        ImGui::OpenPopup("fov_calc");
        g_open_fov_calc = false;
    }
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 30, 0));
    if (!ImGui::BeginPopupModal("fov_calc", nullptr, kModalFlags)) return;
    theme::page_title(T("Field of view from your screen"));
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled(T("Works out the field of view that shows things at their real size, from your screen's size and how far you sit from it."));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    // The measures are saved when the window closes (and the unit at once).
    theme::row(T("Screen size"), T("One monitor's diagonal in inches, as sold (27, 32...). Its shape comes from the game window."));
    theme::drag_float("##fov_screen", &g_fov_screen_in, 0.1f, 10, 100, "%.1f\"");
    keep_dragging();
    theme::row(T("Distance from your eyes"), T("From your eyes to the screen in front of you, sitting as you drive."));
    length_field("##fov_distance", &g_fov_distance_cm, 20, 300);
    if (g_cfg.monitors.size() > 1) {
        theme::row(T("Gap between screens"),
                   T("From the edge of one screen's picture to the next: the two bezels. Used to turn the views."));
        length_field("##fov_gap", &g_fov_gap_cm, 0, 20);
    }
    theme::row(T("Units"), nullptr);
    const float half = (theme::value_width() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (theme::primary_button("cm##fov_cm", !g_fov_inches, ImVec2(half, 0))) { g_fov_inches = false; save_settings(); }
    ImGui::SameLine();
    if (theme::primary_button("in##fov_in", g_fov_inches, ImVec2(half, 0))) { g_fov_inches = true; save_settings(); }

    const multimon::Screens screens = fov_screens();
    const float sw = multimon::screen_width_cm(screens);
    char size[96];
    if (g_fov_inches) snprintf(size, sizeof(size), "%.1f in", sw / 2.54f);
    else snprintf(size, sizeof(size), "%.1f cm", sw);
    ImGui::Spacing();
    if (screens.across > 1)
        ImGui::TextDisabled(T("Each monitor's picture: %s wide."), size);
    else
        ImGui::TextDisabled(T("The screen's picture: %s wide."), size);

    Monitor* view = nullptr;
    for (Monitor& m : g_cfg.monitors)
        if (m.name == g_fov_view) view = &m;
    const auto aim = view ? multimon::aim(screens, view->normalized_x, view->normalized_x + view->normalized_width) : std::nullopt;
    ImGui::Spacing();
    if (!view) {
        ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), T("That view is gone."));
    } else if (!aim) {
        ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), T("Too close: this view would cover 179 degrees or more."));
    } else {
        ImGui::Text(T("'%s' covers %.1f%s"), view->name.c_str(), aim->fov, DEG_SIGN);
    }
    ImGui::Spacing();

    ImGui::BeginDisabled(!aim);
    char use[96];
    snprintf(use, sizeof(use), T("Use %.1f%s"), aim ? aim->fov : 0.0f, DEG_SIGN);
    if (theme::primary_button(use, true) && view && aim) {
        checkpoint();
        set_view_values(*view, "horizontal_fov_override", aim->fov);
        if (view->vertical_fov_override != 0) set_view_values(*view, "vertical_fov_override", 0); // else it would win
        g_dirty = true;
        status(false, T("'%s' now covers %.1f%s"), view->name.c_str(), aim->fov, DEG_SIGN);
        save_settings();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    // Every view, from where it sits on the screens.
    std::vector<std::optional<multimon::Aim>> all;
    // One view: "Use" already does it.
    const bool one_view = g_cfg.monitors.size() < 2;
    bool all_ok = !one_view;
    for (const Monitor& m : g_cfg.monitors) {
        all.push_back(multimon::aim(screens, m.normalized_x, m.normalized_x + m.normalized_width));
        all_ok = all_ok && all.back().has_value();
    }
    ImGui::BeginDisabled(!all_ok);
    if (ImGui::Button(T("Apply to all views")) && all_ok) {
        checkpoint();
        for (size_t i = 0; i < g_cfg.monitors.size(); ++i) {
            Monitor& m = g_cfg.monitors[i];
            set_view_values(m, "horizontal_fov_override", all[i]->fov);
            set_view_values(m, "heading_offset", all[i]->heading);
            if (m.horizontal_fov_relative_offset != 0) set_view_values(m, "horizontal_fov_relative_offset", 0);
            if (m.vertical_fov_override != 0) set_view_values(m, "vertical_fov_override", 0);
        }
        g_dirty = true;
        status(false, T("Field of view and turn set on every view - Save to keep them"));
        save_settings();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", one_view ? T("Needs two views or more.")
                                          : T("Each view gets the angle of its part of the screens and is turned toward it.\n"
                                                "For screens turned to face you. Turn, in views goes back to 0 and Vertical to Auto."));
    ImGui::SameLine();
    if (ImGui::Button(T("Cancel")) || dismissed()) {
        save_settings(); // the measures typed are kept even without using them
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void draw_layout_page()
{
    const int request = g_select_request;
    g_select_request = -1;
    if (g_cfg.monitors.empty())
        ImGui::TextDisabled(T("No views yet. Add one with + or pick a starting point in 'Start from...'."));
    if (ImGui::BeginTabBar("views", ImGuiTabBarFlags_FittingPolicyScroll)) {
        for (size_t i = 0; i < g_cfg.monitors.size(); ++i) {
            Monitor& m = g_cfg.monitors[i];
            const ImGuiTabItemFlags flags = request == static_cast<int>(i) ? ImGuiTabItemFlags_SetSelected : 0;
            // The primary view is the first in the file (make_primary moves it
            // there): its tab gets a cyan dot, drawn in the room the spaces keep.
            const bool primary = i == 0;
            const std::string label = m.name + (primary ? "    ###" : "###") + m.name;
            const bool open = ImGui::BeginTabItem(label.c_str(), nullptr, flags);
            if (primary) {
                const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                const float r = ImGui::GetFontSize() * 0.17f;
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(b.x - ImGui::GetStyle().FramePadding.x - r * 1.5f, (a.y + b.y) / 2), r,
                                                            ImGui::GetColorU32(theme::accent()));
                if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("Primary view"));
            }
            if (!open) continue;
            g_selected = static_cast<int>(i);
            const bool still_valid = draw_view(m);
            ImGui::EndTabItem();
            if (!still_valid) break;
        }
        if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) g_open_add_view = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("Add a view"));
        ImGui::EndTabBar();
    }
    draw_add_view_popup();
    draw_fov_popup();
}

// --- Page: HUD -------------------------------------------------------------------

void set_hud(float x, float width, const char* what)
{
    checkpoint();
    if (run(multimon::set_ui_command("normalized_ui_x", x)) && run(multimon::set_ui_command("normalized_ui_width", width))) {
        g_cfg.normalized_ui_x = x;
        g_cfg.normalized_ui_width = width;
        g_dirty = true;
        status(false, T("HUD: %s"), what);
    }
}

void draw_hud_page()
{
    ImGui::TextDisabled(T("Where the game draws its HUD and menus, across the game window."));
    theme::group(T("QUICK PLACES"));
    // The place the HUD is in now looks pressed, with the cyan bar of the
    // side menu; neither: "Custom" after them.
    bool any_current = false;
    auto quick = [&](const char* label, float x, float w, const char* what, const char* tip) {
        const bool current = std::fabs(g_cfg.normalized_ui_x - x) < 0.005f && std::fabs(g_cfg.normalized_ui_width - w) < 0.005f;
        any_current |= current;
        if (current) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive]);
        if (ImGui::Button(label)) set_hud(x, w, what);
        if (current) {
            ImGui::PopStyleColor();
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddRectFilled(a, ImVec2(a.x + 3, b.y), ImGui::GetColorU32(theme::accent()));
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s%s", current ? T("The HUD is here now.\n") : "", tip);
    };
    // The places follow the layout: the whole window, each view (left to
    // right), each joined screen (Eyefinity / Surround), then the center
    // third. A place already offered under another name is left out.
    struct Place {
        std::string label, what, tip;
        float x, w;
    };
    std::vector<Place> places;
    auto offer = [&](std::string label, float x, float w, std::string what, std::string tip) {
        x = std::clamp(x, 0.0f, 1.0f);
        w = std::clamp(w, 0.0f, 1.0f - x);
        if (w < 0.01f) return;
        for (const Place& p : places)
            if (std::fabs(p.x - x) < 0.005f && std::fabs(p.w - w) < 0.005f) return;
        places.push_back({std::move(label), std::move(what), std::move(tip), x, w});
    };
    offer(T("Whole window"), 0.0f, 1.0f, T("whole window"), T("Across the whole game window."));
    std::vector<const Monitor*> views;
    for (const Monitor& m : g_cfg.monitors) views.push_back(&m);
    std::stable_sort(views.begin(), views.end(), [](const Monitor* a, const Monitor* b) { return a->normalized_x < b->normalized_x; });
    for (const Monitor* m : views) {
        char tip[160];
        snprintf(tip, sizeof(tip), T("Over the view '%s': from %.1f %% to %.1f %% of the window."), m->name.c_str(),
                 m->normalized_x * 100, (m->normalized_x + m->normalized_width) * 100);
        offer(m->name, m->normalized_x, m->normalized_width, i18n::format(T("over '%s'"), m->name.c_str()), tip);
    }
    for (int k = 0; g_screens_across > 1 && k < g_screens_across; ++k)
        offer(i18n::format(T("Screen %d"), k + 1), static_cast<float>(k) / g_screens_across, 1.0f / g_screens_across,
              i18n::format(T("screen %d"), k + 1), T("Over this screen of the joined display (Settings: Screens side by side)."));
    offer(T("Center third"), 1.0f / 3, 1.0f / 3, T("center third"), T("On three screens: gauges and mirrors stay on the screen in front of you."));

    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    float line_left = ImGui::GetContentRegionAvail().x;
    for (size_t i = 0; i < places.size(); ++i) {
        const Place& p = places[i];
        const float bw = theme::button_width(p.label.c_str());
        if (i > 0) {
            if (bw + spacing <= line_left) { ImGui::SameLine(); line_left -= bw + spacing; }
            else line_left = ImGui::GetContentRegionAvail().x - bw;
        } else {
            line_left -= bw;
        }
        ImGui::PushID(static_cast<int>(i));
        quick(p.label.c_str(), p.x, p.w, p.what.c_str(), p.tip.c_str());
        ImGui::PopID();
    }
    if (!any_current) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled(T("Now: a place of your own (below)"));
    }
    theme::group(T("POSITION"));
    float x = g_cfg.normalized_ui_x * 100, w = g_cfg.normalized_ui_width * 100;
    theme::row(T("Left"), T("Left edge of the HUD, from the left of the game window.\n\nIn multimon_config.sii: normalized_ui_x"));
    const bool show_x = g_file_cfg && differs(g_cfg.normalized_ui_x, g_file_cfg->normalized_ui_x);
    if (theme::drag_float("##hud_x", &x, 0.1f, 0.0f, 100.0f, "%.2f %%")) {
        before_change();
        g_cfg.normalized_ui_x = x / 100;
        run(multimon::set_ui_command("normalized_ui_x", g_cfg.normalized_ui_x), true);
        g_dirty = true;
    }
    keep_dragging();
    if (reset_clicked("hud_x", show_x, "%.2f %%", g_file_cfg ? g_file_cfg->normalized_ui_x * 100 : 0, T("Back to the saved value")))
        set_hud(g_file_cfg->normalized_ui_x, g_cfg.normalized_ui_width, T("left edge back to the saved value"));
    theme::row(T("Width"), T("Width of the HUD. Left + width must stay inside the window.\n\nIn multimon_config.sii: normalized_ui_width"));
    const bool show_w = g_file_cfg && differs(g_cfg.normalized_ui_width, g_file_cfg->normalized_ui_width);
    if (theme::drag_float("##hud_w", &w, 0.1f, 0.0f, 100.0f, "%.2f %%")) {
        before_change();
        g_cfg.normalized_ui_width = w / 100;
        run(multimon::set_ui_command("normalized_ui_width", g_cfg.normalized_ui_width), true);
        g_dirty = true;
    }
    keep_dragging();
    if (reset_clicked("hud_w", show_w, "%.2f %%", g_file_cfg ? g_file_cfg->normalized_ui_width * 100 : 0, T("Back to the saved value")))
        set_hud(g_cfg.normalized_ui_x, g_file_cfg->normalized_ui_width, T("width back to the saved value"));
}

// Layouts and Backups are lists of rows like a modern file list, in the
// game's colors: each row has a thumbnail of the views, a name, a one-line
// summary, its main button always in the same place (no buttons appearing
// under the mouse) and a "..." menu. Questions (delete, replace, restore) are
// asked inside the row, not in a separate window.

enum class RowAsk { none, remove, update, restore };
std::string g_row_ask_name;       // the layout or backup file a row question is about
RowAsk g_row_ask = RowAsk::none;
std::string g_renaming;           // layout whose name is being edited
char g_rename_buf[41] = "";
bool g_adding = false;            // the "new layout" row at the top is open
char g_new_buf[41] = "";
bool g_focus_name = false;        // put the keyboard in the name field next frame
std::string g_name_error;         // under the name field

constexpr ImU32 kThumbBack = IM_COL32(0x0e, 0x0f, 0x11, 0xff);
constexpr ImU32 kThumbEdge = IM_COL32(0x5d, 0x5d, 0x5d, 0xff);
constexpr ImU32 kRowBack = IM_COL32(0xff, 0xff, 0xff, 0x0b);
constexpr ImU32 kWarnText = IM_COL32(0xf0, 0xab, 0x14, 0xff); // like "● Unsaved"
constexpr ImU32 kDangerBack = IM_COL32(0xc9, 0x47, 0x3f, 0x26);
constexpr ImU32 kDangerText = IM_COL32(0xf0, 0x8a, 0x7a, 0xff);

// The views of a layout as small rectangles in a box the shape of the game
// window, from each view's place in the file (left, top, width, height).
void draw_thumbnail(ImDrawList* dl, ImVec2 a, ImVec2 size, const Config* cfg)
{
    const ImVec2 b(a.x + size.x, a.y + size.y);
    dl->AddRectFilled(a, b, kThumbBack);
    dl->AddRect(a, b, kThumbEdge);
    const ImU32 cyan = ImGui::GetColorU32(theme::accent());
    if (!cfg) {
        const ImVec2 t = ImGui::CalcTextSize("?");
        dl->AddText(ImVec2(a.x + (size.x - t.x) / 2, a.y + (size.y - t.y) / 2), kDangerText, "?");
        return;
    }
    const float in = std::max(2.0f, size.y * 0.08f);
    const ImVec2 o(a.x + in, a.y + in), s(size.x - 2 * in, size.y - 2 * in);
    for (const Monitor& m : cfg->monitors) {
        const float x0 = std::clamp(m.normalized_x, 0.0f, 1.0f), y0 = std::clamp(m.normalized_y, 0.0f, 1.0f);
        const float x1 = std::clamp(m.normalized_x + m.normalized_width, 0.0f, 1.0f);
        const float y1 = std::clamp(m.normalized_y + m.normalized_height, 0.0f, 1.0f);
        // One pixel apart, so views side by side read as separate screens.
        const ImVec2 p0(std::floor(o.x + x0 * s.x) + 1, std::floor(o.y + y0 * s.y) + 1);
        const ImVec2 p1(std::floor(o.x + x1 * s.x) - 1, std::floor(o.y + y1 * s.y) - 1);
        if (p1.x <= p0.x || p1.y <= p0.y) continue;
        dl->AddRectFilled(p0, p1, (cyan & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 0x40));
        dl->AddRect(p0, p1, cyan);
    }
}

// Sizes of a row, from the font and the style, and the steps to draw one.
struct Rows {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float lh = ImGui::GetTextLineHeight();
    float pad = ImGui::GetStyle().ItemSpacing.y + 2;
    float thumb_h = std::floor(lh * 2.1f), thumb_w = std::floor(thumb_h * 16.0f / 9.0f);
    float row_h = thumb_h + 2 * pad;
    float text_x = pad + thumb_w + pad * 1.5f;       // from the row's left edge
    float line1 = (row_h - 2 * lh - 2) / 2, line2 = line1 + lh + 2; // from the row's top

    struct Row {
        ImVec2 p;
        float w;
        ImGuiID id; // the row's own item (0 when it takes no clicks)
    };
    // Background and hover. Draw inside, then call end().
    Row begin(const char* id, ImU32 back, bool hover) const
    {
        Row r{ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, 0};
        dl->AddRectFilled(r.p, ImVec2(r.p.x + r.w, r.p.y + row_h), back);
        if (hover) {
            ImGui::Selectable(id, false, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(r.w, row_h));
            r.id = ImGui::GetItemID();
        } else {
            ImGui::Dummy(ImVec2(r.w, row_h));
        }
        return r;
    }
    // Ends the row. True when the row itself was double-clicked: asked after
    // its buttons, so a double-click on Load or "..." is not the row's.
    bool end(const Row& r) const
    {
        const bool dbl = r.id && ImGui::GetHoveredID() == r.id && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        ImGui::SetCursorScreenPos(ImVec2(r.p.x, r.p.y + row_h));
        ImGui::Dummy(ImVec2(0, 3)); // gap between rows (an item, so the cursor move is legal)
        return dbl;
    }
    // A right-click on the row itself (not on its buttons): opens its menu.
    bool right_clicked(const Row& r) const
    {
        return r.id && ImGui::GetHoveredID() == r.id && ImGui::IsMouseReleased(ImGuiMouseButton_Right);
    }
    void bar(const Row& r, ImU32 col) const { dl->AddRectFilled(r.p, ImVec2(r.p.x + 3, r.p.y + row_h), col); }
    void thumb(const Row& r, const Config* cfg) const
    {
        draw_thumbnail(dl, ImVec2(r.p.x + pad, r.p.y + pad), ImVec2(thumb_w, thumb_h), cfg);
    }
    // Two lines of text beside the thumbnail, clipped before `right` (screen x).
    void text(const Row& r, const char* title, ImU32 title_col, const char* sub, ImU32 sub_col, float right) const
    {
        const float x = r.p.x + text_x;
        dl->PushClipRect(ImVec2(x, r.p.y), ImVec2(right, r.p.y + row_h), true);
        ImFont* bold = theme::bold();
        dl->AddText(bold ? bold : ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, r.p.y + line1), title_col, title);
        dl->AddText(ImVec2(x, r.p.y + line2), sub_col, sub);
        dl->PopClipRect();
    }
    // A small capital label after a bold title (ACTIVE, ORIGINAL).
    void tag(const Row& r, const char* title, const char* label, ImU32 col) const
    {
        ImFont* bold = theme::bold();
        if (bold) ImGui::PushFont(bold);
        const float w = ImGui::CalcTextSize(title).x;
        if (bold) ImGui::PopFont();
        const float fs = ImGui::GetFontSize();
        dl->AddText(bold ? bold : ImGui::GetFont(), fs * 0.85f, ImVec2(r.p.x + text_x + w + lh * 0.6f, r.p.y + line1 + fs * 0.1f), col, label);
    }
    // Puts the cursor where right-aligned buttons `width` wide start.
    void buttons_at(const Row& r, float width) const
    {
        ImGui::SetCursorScreenPos(ImVec2(r.p.x + r.w - pad - width, r.p.y + (row_h - ImGui::GetFrameHeight()) / 2));
    }
    // The left edge of buttons `width` wide: where the text must stop.
    float text_end(const Row& r, float width) const { return r.p.x + r.w - pad - width - ImGui::GetStyle().ItemSpacing.x; }
};

// A danger-colored button (Delete), like primary_button in red.
bool danger_button(const char* label)
{
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0xc9, 0x47, 0x3f, 0xff));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(0xdc, 0x5a, 0x52, 0xff));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(0xb0, 0x3a, 0x33, 0xff));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0xff, 0xff, 0xff, 0xff));
    const bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor(4);
    return clicked;
}

// A row's question: the text replaces the row's, with Cancel and `yes`.
// Returns true when `yes` was clicked.
bool ask_in_row(const Rows& rows, const Config* cfg, const std::string& question, const char* detail, const char* yes, bool danger)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    Rows::Row r = rows.begin("##row", danger ? kDangerBack : kRowBack, false);
    rows.bar(r, danger ? kDangerText : ImGui::GetColorU32(theme::accent()));
    rows.thumb(r, cfg);
    const float bw = theme::button_width(T("Cancel")) + st.ItemSpacing.x + theme::button_width(yes);
    rows.text(r, question.c_str(), ImGui::GetColorU32(ImGuiCol_Text), detail, ImGui::GetColorU32(ImGuiCol_TextDisabled), rows.text_end(r, bw));
    rows.buttons_at(r, bw);
    bool chosen = false;
    if (ImGui::Button(T("Cancel"))) g_row_ask = RowAsk::none;
    ImGui::SameLine();
    if (danger ? danger_button(yes) : theme::primary_button(yes, true)) {
        chosen = true;
        g_row_ask = RowAsk::none;
    }
    rows.end(r);
    return chosen;
}

void show_in_folder(const fs::path& file)
{
    const std::wstring args = L"/select,\"" + file.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

// The name field (new layout, rename, backup to layout) opens in one row at a time.
void open_name_field()
{
    g_name_error.clear();
    g_focus_name = true;
    g_adding = false;
    g_renaming.clear();
    g_row_ask = RowAsk::none;
}

void start_new_layout()
{
    open_name_field();
    g_adding = true;
    g_new_buf[0] = '\0';
}

// Checks a typed name; sets g_name_error and returns false when it cannot be used.
bool name_usable(const std::string& name, const std::string& except = {})
{
    if (name.empty()) { g_name_error = T("Type a name first."); return false; }
    if (!store::valid_name(name)) { g_name_error = T("Letters, digits, space, - and _ only (up to 40)."); return false; }
    auto low = [](std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
    for (const LayoutEntry& p : g_layouts)
        if (low(p.name) == low(name) && low(p.name) != low(except)) {
            g_name_error = i18n::format(T("A layout named '%s' exists. Pick another name, or use Update on it."), p.name.c_str());
            return false;
        }
    g_name_error.clear();
    return true;
}

// The name field: the height of a text line, so the row keeps its size.
// Returns true when Enter was pressed; `escaped` when Esc left the field.
bool name_field(const char* id, char* buf, size_t size, float width, bool* escaped)
{
    if (g_focus_name) { ImGui::SetKeyboardFocusHere(); g_focus_name = false; }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 0));
    ImGui::SetNextItemWidth(width);
    const bool enter = ImGui::InputTextWithHint(id, T("three screens"), buf, size,
                                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    ImGui::PopStyleVar();
    if (ImGui::IsItemEdited()) g_name_error.clear();
    *escaped = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    return enter;
}

// A row with a name field and Save / Cancel (new layout, backup to layout).
// Returns true when the typed name was accepted; `cancel` when it was closed.
bool name_row(const Rows& rows, const char* id, const Config* cfg, char* buf, size_t size, const char* hint, bool* cancel)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::PushID(id);
    Rows::Row r = rows.begin("##row", kRowBack, false);
    rows.bar(r, ImGui::GetColorU32(theme::accent()));
    rows.thumb(r, cfg);
    const float bw = theme::button_width(T("Save")) + st.ItemSpacing.x + theme::button_width(T("Cancel"));
    const float tx = r.p.x + rows.text_x;
    ImGui::SetCursorScreenPos(ImVec2(tx, r.p.y + rows.line1));
    bool esc = false;
    bool save = name_field("##name", buf, size, std::min(rows.lh * 14, rows.text_end(r, bw) - tx), &esc);
    if (g_name_error.empty()) rows.dl->AddText(ImVec2(tx, r.p.y + rows.line2), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
    else rows.dl->AddText(ImVec2(tx, r.p.y + rows.line2), kDangerText, g_name_error.c_str());
    rows.buttons_at(r, bw);
    save |= theme::primary_button(T("Save"), true);
    ImGui::SameLine();
    *cancel = ImGui::Button(T("Cancel")) || esc;
    rows.end(r);
    ImGui::PopID();
    return save && !*cancel && name_usable(buf);
}

// --- Page: Layouts ------------------------------------------------------------
//
// Load runs a layout now; Save makes it stick, like every other change.

void draw_layouts_page()
{
    if (ImGui::GetTime() - g_layouts_read_at > kLayoutsRescanSeconds) refresh_layouts();
    update_active_layout();
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::TextDisabled(T("Layouts you keep and switch between. Load runs one now; Save makes it stick."));

    const bool empty = g_layouts.empty() && !g_adding;
    // The buttons sit on the title line, above the list (which grows).
    theme::group(T("YOUR LAYOUTS"), true);
    align_right(theme::button_width(T("Open folder")) + (empty ? 0 : st.ItemSpacing.x + theme::button_width(T("Save current layout"))));
    if (ImGui::Button(T("Open folder"))) open_folder(g_sl_dir / "layouts");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(T("Layouts are plain .sii files: copy one into this folder\n(e.g. from a friend) and it shows up here."));
    if (!empty) {
        ImGui::SameLine();
        if (ImGui::Button(T("Save current layout"))) start_new_layout();
    }
    ImGui::Spacing();

    const Rows rows;
    const float load_w = std::max(theme::button_width(T("Load")), theme::button_width(T("Reload")));
    const float btn_w = load_w + st.ItemSpacing.x + theme::button_width("...");
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text), muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 cyan = ImGui::GetColorU32(theme::accent());

    // New layout row: the layout running now, waiting for a name.
    if (g_adding) {
        bool cancel = false;
        if (name_row(rows, "new", g_loaded ? &g_cfg : nullptr, g_new_buf, sizeof(g_new_buf), T("Enter saves, Esc cancels"), &cancel) &&
            save_layout(g_new_buf, false))
            g_adding = false;
        if (cancel) g_adding = false;
    }

    // Empty: an invitation instead of an empty box.
    if (empty) {
        ImGui::Dummy(ImVec2(0, rows.lh));
        auto centered = [](const char* s) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(s).x) / 2));
        };
        if (theme::bold()) ImGui::PushFont(theme::bold());
        centered(T("Keep your first layout"));
        ImGui::TextUnformatted(T("Keep your first layout"));
        if (theme::bold()) ImGui::PopFont();
        const char* sub = T("Save the layout running now and come back to it in one click.");
        centered(sub);
        ImGui::TextDisabled("%s", sub);
        ImGui::Spacing();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - theme::button_width(T("Save current layout"))) / 2));
        if (theme::primary_button(T("Save current layout"), true)) start_new_layout();
        ImGui::Dummy(ImVec2(0, rows.lh));
    }

    std::string load_name, remove_name, update_name;
    for (const LayoutEntry& p : g_layouts) {
        ImGui::PushID(p.name.c_str());
        const Config* cfg = p.cfg ? &*p.cfg : nullptr;
        if (g_row_ask != RowAsk::none && g_row_ask_name == p.name) { // the question replaces the row
            const bool del = g_row_ask == RowAsk::remove;
            if (ask_in_row(rows, cfg, i18n::format(del ? T("Delete '%s'?") : T("Replace '%s' with the layout running now?"), p.name.c_str()),
                           del ? T("It goes to the Recycle Bin.") : T("Its old views are lost."), del ? T("Delete") : T("Replace"), del))
                (del ? remove_name : update_name) = p.name;
            ImGui::PopID();
            continue;
        }
        const bool renaming = g_renaming == p.name;
        const bool active = p.name == g_active_layout;
        Rows::Row r = rows.begin("##row", kRowBack, !renaming);
        if (active) rows.bar(r, cyan);
        rows.thumb(r, cfg);

        const float tx = r.p.x + rows.text_x;
        if (renaming) {
            ImGui::SetCursorScreenPos(ImVec2(tx, r.p.y + rows.line1));
            bool esc = false;
            const bool enter = name_field("##rename", g_rename_buf, sizeof(g_rename_buf), std::min(rows.lh * 14, rows.text_end(r, btn_w) - tx), &esc);
            const bool left = ImGui::IsItemDeactivated();
            if (esc) { g_renaming.clear(); g_name_error.clear(); }
            else if (enter || left) { // Enter, or a click elsewhere, keeps the new name (like Explorer)
                const std::string to = g_rename_buf;
                std::string err;
                if (to == p.name) g_renaming.clear();
                else if (name_usable(to, p.name)) {
                    if (store::rename(g_sl_dir, p.name, to, &err)) {
                        if (g_active_layout == p.name) g_active_layout = to;
                        status(false, T("Layout '%s' renamed to '%s'"), p.name.c_str(), to.c_str());
                        g_renaming.clear();
                        g_layouts_read_at = -1e9;
                    } else status(true, T("Could not rename '%s': %s"), p.name.c_str(), err.c_str());
                } else if (left && !enter) g_focus_name = true; // keep editing until the name works
            }
            rows.dl->AddText(ImVec2(tx, r.p.y + rows.line2), g_name_error.empty() ? muted : kDangerText,
                             g_name_error.empty() ? T("Enter renames, Esc cancels") : g_name_error.c_str());
        } else {
            rows.text(r, p.name.c_str(), text, p.summary.c_str(), cfg ? muted : kDangerText, rows.text_end(r, btn_w));
            if (active) rows.tag(r, p.name.c_str(), g_active_changed ? T("ACTIVE \xC2\xB7 CHANGED") : T("ACTIVE"), g_active_changed ? kWarnText : cyan);
            if (ImGui::IsItemHovered() && !cfg) ImGui::SetTooltip(T("This file cannot be read as a multimon_config.sii."));
        }

        rows.buttons_at(r, btn_w);
        ImGui::BeginDisabled(!cfg || renaming);
        if (ImGui::Button(active ? T("Reload") : T("Load"), ImVec2(load_w, 0))) load_name = p.name;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(active ? T("Run this layout again (drops the changes made since)") : T("Run this layout now. Save makes it stick."));
        ImGui::SameLine();
        if (ImGui::Button("...")) ImGui::OpenPopup("menu");
        if (rows.right_clicked(r)) ImGui::OpenPopup("menu");
        if (ImGui::BeginPopup("menu")) {
            if (ImGui::MenuItem(T("Update with current layout"))) { g_row_ask = RowAsk::update; g_row_ask_name = p.name; }
            if (ImGui::MenuItem(T("Rename"))) {
                open_name_field();
                g_renaming = p.name;
                snprintf(g_rename_buf, sizeof(g_rename_buf), "%s", p.name.c_str());
            }
            if (ImGui::MenuItem(T("Show in folder"))) show_in_folder(store::file_for(g_sl_dir, p.name));
            ImGui::Separator();
            ImGui::PushStyleColor(ImGuiCol_Text, kDangerText);
            if (ImGui::MenuItem(T("Delete"))) { g_row_ask = RowAsk::remove; g_row_ask_name = p.name; }
            ImGui::PopStyleColor();
            ImGui::EndPopup();
        }
        if (rows.end(r) && cfg) load_name = p.name; // double-click loads
        ImGui::PopID();
    }

    // Acted on after the loop: these change g_layouts.
    if (!load_name.empty()) load_layout(load_name);
    if (!update_name.empty()) save_layout(update_name, true);
    if (!remove_name.empty()) {
        std::string err;
        if (store::remove_to_recycle_bin(g_sl_dir, remove_name, &err)) {
            status(false, T("Layout '%s' moved to the Recycle Bin"), remove_name.c_str());
            if (g_active_layout == remove_name) g_active_layout.clear();
        } else status(true, T("Could not delete '%s': %s"), remove_name.c_str(), err.c_str());
        refresh_layouts();
    }
}

// --- Page: Backups --------------------------------------------------------------
//
// The original file (from before Sightline) and the file as it was before each
// Save, newest first. Restore writes one back to multimon_config.sii, after
// copying the current file, so a restore can be undone too.

struct BackupEntry {
    fs::path file;
    bool original = false;
    std::string when;          // "Today, 00:35"
    std::optional<Config> cfg; // empty: not readable
    std::string summary;
    fs::file_time_type time{};
    std::uintmax_t size = 0;
};
std::vector<BackupEntry> g_backups;
double g_backups_read_at = -1e9; // ImGui time of the last read; -1e9 = read now
std::string g_backup_to_layout;   // backup file whose "Save as layout" name row is open
char g_backup_name_buf[41] = "";

void refresh_backups()
{
    std::vector<fs::path> files;
    if (fs::exists(g_backup_file)) files.push_back(g_backup_file);
    for (const fs::path& f : store::backups(g_sl_dir)) files.push_back(f);
    std::time_t t = std::time(nullptr);
    std::tm now{};
    localtime_s(&now, &t);
    std::vector<BackupEntry> next;
    for (const fs::path& f : files) {
        std::error_code ec;
        BackupEntry e{f, f == g_backup_file, {}, std::nullopt, {}, fs::last_write_time(f, ec), fs::file_size(f, ec)};
        auto same = std::find_if(g_backups.begin(), g_backups.end(), [&](const BackupEntry& o) {
            return o.file == e.file && o.time == e.time && o.size == e.size;
        });
        if (same != g_backups.end()) e = *same; // unchanged: no need to read it again
        else {
            e.cfg = multimon::parse(read_bytes(f)).config;
            e.summary = e.cfg ? multimon::summary(*e.cfg) : T("Not a multimon_config file");
        }
        e.when = e.original ? T("Original") : store::backup_when(f, now); // "Today" moves with the clock
        if (e.when.empty()) e.when = f.filename().string();
        next.push_back(std::move(e));
    }
    // Two Saves in the same minute would read the same: add their seconds.
    for (BackupEntry& e : next) {
        const auto same = std::count_if(next.begin(), next.end(), [&](const BackupEntry& o) { return o.when == e.when; });
        const std::string stem = e.file.stem().string();
        if (same > 1 && !e.original && stem.size() >= 2) e.when += ":" + stem.substr(stem.size() - 2);
    }
    g_backups = std::move(next);
    g_backups_read_at = ImGui::GetTime();
}

void restore_backup(const fs::path& file)
{
    checkpoint();
    const std::string bytes = read_bytes(file);
    const auto parsed = multimon::parse(bytes);
    if (!parsed.config) { status(true, T("That copy is not a valid multimon_config")); return; }
    if (parsed.config->monitors.empty()) { status(true, T("That copy has no views: the game needs at least one")); return; }
    backup_current_file();
    if (!write_bytes(g_config_file, bytes)) status(true, T("Restore failed: could not write the file"));
    else if (reload_from_file()) { g_dirty = false; status(false, T("Copy restored - it is your multimon_config.sii now")); }
    g_backups_read_at = -1e9;
}

void draw_backups_page()
{
    if (ImGui::GetTime() - g_backups_read_at > kLayoutsRescanSeconds) refresh_backups();
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::TextDisabled(T("Every Save keeps a copy of multimon_config.sii as it was before. Restore puts one back."));
    // How many: on top, where it is seen before the list it controls.
    theme::group(T("KEEP"));
    theme::row(T("Copies to keep"), T("One copy per Save; the oldest go first. The original is kept apart and never deleted."));
    const bool show_keep = g_max_backups != kDefaultBackups;
    if (theme::slider_int("##max_backups", &g_max_backups, 1, 100)) g_max_backups = std::clamp(g_max_backups, 1, 100);
    if (ImGui::IsItemDeactivatedAfterEdit()) save_settings();
    if (reset_clicked("max_backups", show_keep, "%.0f", static_cast<float>(kDefaultBackups), T("Back to the default"))) {
        g_max_backups = kDefaultBackups;
        save_settings();
    }
    theme::group(T("COPIES"), true);
    align_right(theme::button_width(T("Open folder")));
    if (ImGui::Button(T("Open folder"))) open_folder(g_sl_dir / "backups");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("The copies are plain .sii files. The original is kept apart and never deleted."));
    ImGui::Spacing();

    const Rows rows;
    const float btn_w = theme::button_width(T("Restore")) + st.ItemSpacing.x + theme::button_width("...");
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text), muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 cyan = ImGui::GetColorU32(theme::accent());

    if (g_backups.empty()) {
        ImGui::Dummy(ImVec2(0, rows.lh * 0.5f));
        ImGui::TextDisabled(T("No copies yet. Sightline keeps one here every time you press Save."));
        ImGui::Dummy(ImVec2(0, rows.lh * 0.5f));
    }

    fs::path restore_file, remove_file;
    for (const BackupEntry& b : g_backups) {
        const std::string key = b.file.filename().string();
        ImGui::PushID(key.c_str());
        const Config* cfg = b.cfg ? &*b.cfg : nullptr;
        if (g_row_ask != RowAsk::none && g_row_ask_name == key) { // the question replaces the row
            const bool del = g_row_ask == RowAsk::remove;
            const std::string question =
                b.original ? (del ? T("Delete the original?") : T("Restore the original?"))
                           : i18n::format(del ? T("Delete the copy of %s?") : T("Restore the copy of %s?"), b.when.c_str());
            if (ask_in_row(rows, cfg, question,
                           del ? T("It goes to the Recycle Bin.") : T("It replaces multimon_config.sii now. Your current file is copied first."),
                           del ? T("Delete") : T("Restore"), del))
                (del ? remove_file : restore_file) = b.file;
            ImGui::PopID();
            continue;
        }
        if (g_backup_to_layout == key) { // "Save as layout": name it in the row
            bool cancel = false;
            if (name_row(rows, "to_layout", cfg, g_backup_name_buf, sizeof(g_backup_name_buf), T("Name the new layout: Enter saves, Esc cancels"), &cancel)) {
                std::string err;
                if (store::save(g_sl_dir, g_backup_name_buf, read_bytes(b.file), false, &err)) {
                    status(false, T("Layout '%s' saved from the copy of %s"), g_backup_name_buf, b.when.c_str());
                    g_layouts_read_at = -1e9;
                    g_backup_to_layout.clear();
                } else status(true, T("Layout not saved: %s"), err.c_str());
            }
            if (cancel) g_backup_to_layout.clear();
            ImGui::PopID();
            continue;
        }

        Rows::Row r = rows.begin("##row", kRowBack, true);
        if (b.original) rows.bar(r, cyan);
        rows.thumb(r, cfg);
        const std::string sub = (b.original ? T("Your file before Sightline \xC2\xB7 ") : T("Before a Save \xC2\xB7 ")) + b.summary;
        rows.text(r, b.when.c_str(), text, sub.c_str(), cfg ? muted : kDangerText, rows.text_end(r, btn_w));
        if (b.original) rows.tag(r, b.when.c_str(), T("KEPT"), cyan);

        rows.buttons_at(r, btn_w);
        ImGui::BeginDisabled(!cfg);
        if (ImGui::Button(T("Restore"))) { g_row_ask = RowAsk::restore; g_row_ask_name = key; }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(cfg ? T("Make this copy your multimon_config.sii again") : T("This file cannot be read as a multimon_config.sii."));
        ImGui::SameLine();
        if (ImGui::Button("...")) ImGui::OpenPopup("menu");
        if (rows.right_clicked(r)) ImGui::OpenPopup("menu");
        if (ImGui::BeginPopup("menu")) {
            if (ImGui::MenuItem(T("Save as layout"), nullptr, false, cfg != nullptr)) {
                open_name_field();
                g_backup_to_layout = key;
                g_backup_name_buf[0] = '\0';
            }
            if (ImGui::MenuItem(T("Show in folder"))) show_in_folder(b.file);
            if (!b.original) { // the original is kept: it is the user's file from before Sightline
                ImGui::Separator();
                ImGui::PushStyleColor(ImGuiCol_Text, kDangerText);
                if (ImGui::MenuItem(T("Delete"))) { g_row_ask = RowAsk::remove; g_row_ask_name = key; }
                ImGui::PopStyleColor();
            }
            ImGui::EndPopup();
        }
        if (rows.end(r) && cfg) { g_row_ask = RowAsk::restore; g_row_ask_name = key; } // double-click asks to restore
        ImGui::PopID();
    }

    // Acted on after the loop: these change g_backups.
    if (!restore_file.empty()) restore_backup(restore_file);
    if (!remove_file.empty()) {
        std::string err;
        if (store::recycle(remove_file, &err)) status(false, T("Copy moved to the Recycle Bin"));
        else status(true, T("Could not delete the copy: %s"), err.c_str());
        refresh_backups();
    }
}

// --- Page: Start from... ------------------------------------------------------
//
// The game's templates as rows (like Layouts), and the panorama builder with
// a preview: the screens, and the views seen from above.

struct Template {
    const char* id; // multimon init <id>
    const char* title;
    const char* text;
    std::optional<Config> shape; // for the thumbnail; empty: not checked in the game yet
};

// One view as a fraction of the game window, for the thumbnails.
Monitor view_at(float x, float y, float w, float h)
{
    Monitor m;
    m.normalized_x = x, m.normalized_y = y, m.normalized_width = w, m.normalized_height = h;
    return m;
}

const std::vector<Template>& templates()
{
    static const std::vector<Template> list = [] {
        // Shapes read from the game (ATS 1.62, `multimon init` then saved):
        // three = thirds; three_with_dash = quarters, left, center, right, then
        // the dashboard view on the right (tilted down one view, cabin only:
        // vertical_fov_relative_offset -1, render_exterior false).
        // No "empty" template: the game crashes drawing a layout with no
        // views ("Index outside array boundaries: 0 >= 0", ATS 1.62.1.1).
        Config one, three, dash;
        one.monitors = {view_at(0, 0, 1, 1)};
        three.monitors = {view_at(0, 0, 1.0f / 3, 1), view_at(1.0f / 3, 0, 1.0f / 3, 1), view_at(2.0f / 3, 0, 1.0f / 3, 1)};
        dash.monitors = {view_at(0, 0, 0.25f, 1), view_at(0.25f, 0, 0.25f, 1), view_at(0.5f, 0, 0.25f, 1), view_at(0.75f, 0, 0.25f, 1)};
        return std::vector<Template>{
            {"one", TN("One view"), TN("A single view across the whole game window."), one},
            {"three", TN("Three screens"), TN("Left, center and right views, from the game's own triple-screen settings."), three},
            {"three_with_dash", TN("Three screens with dashboard"), TN("Three screens plus a fourth view tilted down, with the cabin only."),
             dash},
        };
    }();
    return list;
}

// The views of a panorama seen from above: the truck in the middle facing
// up, one wedge per view where it looks (each view's turn and field of view).
void draw_panorama_fan(ImDrawList* dl, ImVec2 a, float size, const std::vector<Monitor>& views)
{
    const ImVec2 b(a.x + size, a.y + size), c(a.x + size / 2, a.y + size / 2);
    dl->AddRectFilled(a, b, kThumbBack);
    dl->AddRect(a, b, kThumbEdge);
    const ImU32 cyan = ImGui::GetColorU32(theme::accent());
    const float r = size * 0.42f, kPi = 3.14159265f;
    for (size_t i = 0; i < views.size(); ++i) {
        // Screen angles: 0 = right, growing clockwise; up is -90 degrees.
        // A turn to the left (positive with kHeadingLeftSign 1) goes anticlockwise.
        const float dir = -kPi / 2 - views[i].heading_offset * multimon::kHeadingLeftSign * kPi / 180;
        const float half = views[i].horizontal_fov_override * kPi / 360;
        dl->PathLineTo(c);
        dl->PathArcTo(c, r, dir - half, dir + half, 24);
        dl->PathFillConvex((cyan & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, i % 2 ? 0x55 : 0x30));
        dl->PathLineTo(c);
        dl->PathArcTo(c, r, dir - half, dir + half, 24);
        dl->PathStroke(cyan, ImDrawFlags_Closed, 1.0f);
    }
    // The truck: a small block facing up (cab at the top).
    const float tw = size * 0.07f, th = size * 0.16f;
    dl->AddRectFilled(ImVec2(c.x - tw, c.y - th), ImVec2(c.x + tw, c.y + th), IM_COL32(0xf1, 0xf1, 0xf1, 0xff));
    dl->AddRectFilled(ImVec2(c.x - tw, c.y - th), ImVec2(c.x + tw, c.y - th * 0.45f), cyan);
}

void draw_start_page()
{
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::TextDisabled(T("Replaces the views running now. Undo brings them back; the file only changes on Save."));
    theme::group(T("TEMPLATES"));
    ImGui::Spacing();
    const Rows rows;
    const float btn_w = theme::button_width(T("Use"));
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text), muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    int apply = -1;
    for (int i = 0; i < static_cast<int>(templates().size()); ++i) {
        const Template& t = templates()[i];
        const Config* shape = t.shape ? &*t.shape : nullptr;
        ImGui::PushID(i);
        Rows::Row r = rows.begin("##row", kRowBack, true);
        rows.thumb(r, shape);
        rows.text(r, T(t.title), text, T(t.text), muted, rows.text_end(r, btn_w));
        rows.buttons_at(r, btn_w);
        // No confirmation, like Load on a layout: Undo brings the old views back.
        if (ImGui::Button(T("Use"))) apply = i;
        if (rows.end(r)) apply = i; // double-click
        ImGui::PopID();
    }
    if (apply >= 0) {
        // The template also moves the HUD (center third for "three"):
        // Sightline's default is the whole screen.
        const Template& t = templates()[apply];
        checkpoint();
        // `multimon init one` makes a view with no name (seen in ATS 1.62.2.2):
        // nothing can then be set on it ("multimon set  normalized_x ..." is
        // refused). Built here instead, named like the game's other views.
        const bool ok = std::strcmp(t.id, "one") == 0
                            ? run("multimon init empty") && run("multimon add center 0 0 1 1") && run("multimon make_primary center")
                            : run(std::string("multimon init ") + t.id);
        if (ok && hud_full_screen() && sync_from_game()) {
            g_dirty = true;
            status(false, T("'%s' applied (HUD on the whole screen)"), T(t.title));
        }
    }

    theme::group(T("PANORAMA"));
    ImGui::TextDisabled(T("Views side by side, each turned so that together they cover part of the horizon."));
    theme::row(T("Views"), T("How many views side by side. Each one costs about one more frame of GPU work."));
    const multimon::Panorama pano_default;
    bool show = g_pano.views != pano_default.views;
    theme::slider_int("##pano_views", &g_pano.views, multimon::kPanoramaMinViews, multimon::kPanoramaMaxViews);
    if (reset_clicked("pano_views", show, "%.0f", static_cast<float>(pano_default.views), T("Back to the default")))
        g_pano.views = pano_default.views;
    theme::row(T("Total angle"), T("360 with 4 views: all around the truck (street-view style).\n180 with 3 views: three screens around you."));
    show = differs(g_pano.total_deg, pano_default.total_deg);
    theme::slider_float("##pano_total", &g_pano.total_deg, 30.0f, 360.0f, "%.0f\xC2\xB0");
    if (reset_clicked("pano_total", show, "%.0f\xC2\xB0", pano_default.total_deg, T("Back to the default")))
        g_pano.total_deg = pano_default.total_deg;
    theme::row(T("Each view covers"), nullptr);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%.1f\xC2\xB0", g_pano.total_deg / g_pano.views);
    const char* axis[] = {TN("Camera sideways"), TN("Camera up / down"), TN("Camera forward / back")};
    const char* axis_help[] = {TN("- left, + right"), TN("- down, + up (e.g. above the cab)"), TN("- forward, + back")};
    for (int i = 0; i < 3; ++i) {
        theme::row(T(axis[i]), T(axis_help[i]));
        char id[24];
        snprintf(id, sizeof(id), "##pano_off%d", i);
        show = differs(g_pano.camera_offset[i], pano_default.camera_offset[i]);
        theme::drag_float(id, &g_pano.camera_offset[i], 0.01f, -5.0f, 5.0f, "%.2f m");
        keep_dragging();
        if (reset_clicked(id, show, "%.2f m", pano_default.camera_offset[i], T("Back to the default")))
            g_pano.camera_offset[i] = pano_default.camera_offset[i];
    }
    theme::row(T("Hide the cabin"), T("No cabin interior in any view, for a camera outside the truck."));
    ImGui::Checkbox("##pano_hide_cab", &g_pano_hide_cab);

    // Preview, updated as the values change: on the screens, and from above.
    const std::vector<Monitor> views = multimon::panorama_views(g_pano);
    const bool possible = !views.empty();
    // The action on the title line, like Open folder on Layouts and Backups.
    theme::group(T("PREVIEW"), true);
    align_right(theme::button_width(T("Build panorama")));
    ImGui::BeginDisabled(!possible);
    const bool build = theme::primary_button(T("Build panorama"), true); // no confirmation: Undo brings the old views back
    ImGui::EndDisabled();
    if (!possible && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(T("A view cannot cover 179\xC2\xB0 or more: add views or lower the angle."));
    // A panel across the page: each picture centered in its half, its caption below.
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float full_w = ImGui::GetContentRegionAvail().x, pad = rows.pad * 2;
        const float h = std::floor(rows.thumb_h * 3.2f), w = std::floor(h * 16.0f / 9.0f);
        const float panel_h = pad + h + st.ItemSpacing.y + rows.lh + pad;
        rows.dl->AddRectFilled(p, ImVec2(p.x + full_w, p.y + panel_h), kRowBack);
        const float half = full_w / 2, top = p.y + pad, caption_y = top + h + st.ItemSpacing.y;
        auto caption = [&](float center_x, const char* s) {
            rows.dl->AddText(ImVec2(std::floor(center_x - ImGui::CalcTextSize(s).x / 2), caption_y),
                             ImGui::GetColorU32(ImGuiCol_TextDisabled), s);
        };
        Config screens;
        screens.monitors = views;
        draw_thumbnail(rows.dl, ImVec2(std::floor(p.x + half / 2 - w / 2), top), ImVec2(w, h), possible ? &screens : nullptr);
        caption(p.x + half / 2, T("On your screens"));
        const ImVec2 fan(std::floor(p.x + half + half / 2 - h / 2), top);
        if (possible) draw_panorama_fan(rows.dl, fan, h, views);
        else draw_thumbnail(rows.dl, fan, ImVec2(h, h), nullptr);
        caption(p.x + half + half / 2, T("From above, the truck facing up"));
        ImGui::Dummy(ImVec2(full_w, panel_h));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("Updates as you change the values above. Each wedge is where one view looks."));
    }
    if (!possible) {
        ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), T("A view cannot cover 179\xC2\xB0 or more: add views or lower the angle."));
    }
    if (build) {
        checkpoint();
        build_panorama();
    }
}

// --- Page: Settings ---------------------------------------------------------------

void set_mode(int mode, bool restart); // below, with the restart helper

void draw_settings_page()
{
    theme::group(T("WINDOW"));
    theme::row(T("Open / close Sightline"), T("The key combination that shows and hides this window.\n"
                                         "Avoid keys the game already uses: both would react."));
    // The hotkey field. TSPE's picker does the work (no plugin's hotkey fires and
    // no key reaches the game while it waits; it reads, checks and registers
    // the keys); it is drawn here like Sightline's other value buttons. The
    // line under it is kept for the reason of a refusal, so nothing moves.
    const host::HotkeyTexts texts{T("Press the new keys... (Esc cancels)"), T("{key} is used by {plugin}"),
                                  T("{key} types text, so it needs Ctrl or Alt")};
    host::HotkeyPick pick = host::hotkey_picker("hotkey", host::PickAction::keep, texts);
    bool hotkey_changed = pick.result == host::HotkeyField::changed;
    const float field_w = theme::value_width();
    const ImVec2 field_at = ImGui::GetCursorScreenPos();
    if (pick.waiting) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive]);
    // "###hotkey": the same widget whatever its text says.
    const bool field_clicked = ImGui::Button(((pick.waiting ? pick.waiting_text : pick.key_text) + "###hotkey").c_str(),
                                             ImVec2(field_w, 0));
    const bool field_hovered = ImGui::IsItemHovered();
    if (pick.waiting) ImGui::PopStyleColor();
    if (!pick.message.empty())
        ImGui::GetWindowDrawList()->AddRect(field_at, ImGui::GetItemRectMax(), kDangerText, 0.0f, 0, 1.5f);
    if (field_clicked && !pick.waiting)
        pick = host::hotkey_picker("hotkey", host::PickAction::start, texts);
    else if (pick.waiting && (field_clicked || (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !field_hovered)))
        pick = host::hotkey_picker("hotkey", host::PickAction::cancel, texts); // a click: the field or elsewhere
    hotkey_changed = hotkey_changed || pick.result == host::HotkeyField::changed;
    {
        ImFont* note = host::font(host::Font::note);
        ImGui::SetCursorScreenPos(ImVec2(field_at.x, ImGui::GetCursorScreenPos().y));
        if (note) ImGui::PushFont(note);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kDangerText));
        ImGui::PushTextWrapPos(field_at.x - ImGui::GetWindowPos().x + field_w);
        ImGui::TextUnformatted(pick.message.empty() ? " " : pick.message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        if (note) ImGui::PopFont();
    }
    if (hotkey_changed) {
        const hotkey::Hotkey& h = host::current_hotkey();
        g_hotkey_text = hotkey::format(h);
        save_settings();
        status(false, T("Hotkey is now %s"), g_hotkey_text.c_str());
    }

    theme::group(T("ON THE GAME SCREEN"));
    theme::row(T("Show the views"),
               T("Outlines every view on the game screen; the selected one is highlighted.\n"
               "Drag the inside of a view to move it, an edge or corner to resize it.\n"
               "Edges stick to the window, the screens, the other views and the HUD.\n"
               "Hold Alt while dragging to place it freely, Ctrl to resize from the center.\n"
               "Delete removes the selected view.\n"
               "Ctrl+Left/Right opens the previous or next view, Ctrl+1 to 9 a view by its tab."));
    if (ImGui::Checkbox("##show_views", &g_show_views)) save_settings();
    theme::row(T("Show the HUD"),
               T("A yellow bar along the bottom of the game screen marks where the game\n"
               "draws its HUD and menus (set on the HUD page).\n"
               "Views still stick to its edges when it is hidden."));
    if (ImGui::Checkbox("##show_hud", &g_show_hud)) save_settings();
    theme::row(T("Screens side by side"),
               T("For AMD Eyefinity / NVIDIA Surround, which join your screens into one big display:\n"
               "set how many identical screens you have, so the views snap where each one ends.\n"
               "Works with any aspect ratio (16:9, 21:9). Not exact with bezel compensation on.\n"
               "Leave at 1 otherwise: separate screens are found automatically."));
    const bool show_screens = g_screens_across != 1;
    theme::slider_int("##screens_across", &g_screens_across, 1, 6);
    if (ImGui::IsItemDeactivatedAfterEdit()) save_settings();
    if (reset_clicked("screens_across", show_screens, "%.0f", 1.0f, T("Back to the default"))) {
        g_screens_across = 1;
        save_settings();
    }

    theme::group(T("MULTIMON MODE"));
    theme::row(T("Multimon mode"),
               T("Back to a single screen: turns the game's custom multi-monitor mode off\n"
               "(r_multimon_mode 0). The game uses it from its next start: restart it now,\n"
               "or just close it. Your views stay in multimon_config.sii: turning the mode\n"
               "on again brings them back."));
    // The state first ("On"), then the way out, within the value column.
    {
        const float x0 = ImGui::GetCursorPosX(), value_w = theme::value_width();
        const char* state = g_mode == 4 ? T("On") : g_mode_turned_on ? T("On from the next start") : T("Off");
        ImGui::AlignTextToFramePadding();
        if (g_mode == 4) ImGui::TextColored(theme::accent(), "%s", state);
        else ImGui::TextDisabled("%s", state);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("r_multimon_mode %d in the game's config.cfg"), g_mode);
        const float bw = theme::button_width(T("Turn off..."));
        ImGui::SameLine();
        ImGui::SetCursorPosX(x0 + std::max(0.0f, value_w - bw));
        ImGui::BeginDisabled(!console::available() || g_mode != 4);
        if (ImGui::Button(T("Turn off..."))) ImGui::OpenPopup("mode_off");
        ImGui::EndDisabled();
    }
    theme::row(T("Changes made in the console"),
               T("Typed multimon commands in the game's console with this window closed?\n"
               "Read the views again so Sightline shows what the game runs now."));
    ImGui::BeginDisabled(!console::available() || g_mode != 4);
    if (ImGui::Button(T("Read again from the game"), ImVec2(theme::value_width(), 0)) && sync_from_game()) {
        g_dirty = differs_from_file();
        status(false, T("Read again from the game"));
    }
    ImGui::EndDisabled();
    // Two ways out: restart now, or close the game for later (one screen
    // from its next start). Both save the game's progress first (`quit`).
    if (ImGui::BeginPopupModal("mode_off", nullptr, kModalFlags)) {
        ImGui::TextUnformatted(T("Turn multimon mode off?\n"
                               "The game uses one screen from its next start. Your progress\n"
                               "is saved first, and your views stay in the file."));
        if (g_dirty) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.94f, 0.67f, 0.08f, 1), T("You have unsaved changes: Save them first, or they are lost."));
        }
        ImGui::Spacing();
        if (theme::primary_button(T("Turn off and restart"), true)) { ImGui::CloseCurrentPopup(); set_mode(0, true); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("The game closes and Steam opens it again."));
        ImGui::SameLine();
        if (ImGui::Button(T("Turn off and close the game"))) { ImGui::CloseCurrentPopup(); set_mode(0, false); }
        ImGui::SameLine();
        if (ImGui::Button(T("Cancel")) || dismissed()) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    theme::group(T("ABOUT"));
    ImGui::TextUnformatted("Sightline " SIGHTLINE_VERSION);
    ImGui::TextDisabled(T("Unofficial community tool, not affiliated with or endorsed by SCS Software."));
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled(T("Settings file:"));
    ImGui::SameLine();
    const fs::path settings_file = g_sl_dir / "settings.ini";
    const std::string shown = "Documents\\" + g_dir.filename().string() + "\\.tspe\\sightline\\settings.ini";
    ImGui::PushStyleColor(ImGuiCol_TextLink, theme::accent());
    if (ImGui::TextLink(shown.c_str())) show_in_folder(settings_file);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("Shows the file in Explorer. Edit it with the game closed, or run `tspe reload sightline` after."));
}

// --- Frame: side menu, header, status bar ------------------------------------------

// --- Restarting the game ----------------------------------------------------
//
// Mode 4 takes effect when the game starts, so turning it on restarts the
// game: a hidden helper waits for this process to end and then asks Steam to
// start the game again, and the console's `quit` closes the game. `quit`
// saves the game first (game.log.txt, ATS 1.62: "quit", then 70 ms later
// "Game save completed", then the shutdown).

// Steam app ids. ATS: appmanifest_270880.acf in the Steam library; ETS2:
// 227300 (from the player's Steam).
const char* steam_app_id(const std::string& game)
{
    if (game == "ats") return "270880";
    if (game == "eut2") return "227300";
    return nullptr;
}

// Waiting for the process (not a fixed delay): Steam refuses to start a game
// that is still closing.
bool schedule_relaunch()
{
    const char* app = steam_app_id(g_game_id);
    if (!app) return false;
    wchar_t cmd[512];
    swprintf_s(cmd,
               L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -Command \"Wait-Process -Id %lu "
               L"-ErrorAction SilentlyContinue; Start-Sleep -Seconds 2; Start-Process 'steam://rungameid/%hs'\"",
               GetCurrentProcessId(), app);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
    // Out of the game's job if there is one, so closing the game does not end
    // the helper too; when breaking away is not allowed, start it normally.
    BOOL ok = CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi);
    if (!ok) ok = CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi);
    if (!ok) {
        log::line("app: could not start the restart helper (error %lu)", GetLastError());
        return false;
    }
    log::line("app: restart helper started (pid %lu): Steam starts app %s when this game closes", pi.dwProcessId, app);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// 4 turns the custom multi-monitor mode on, 0 turns it off. Either way the
// game uses it only after a restart; the console keeps the new value in
// config.cfg when the game exits. Without `restart` the game just closes.
void set_mode(int mode, bool restart)
{
    if (!run(mode == 4 ? "r_multimon_mode 4" : "r_multimon_mode 0")) return;
    if (mode == 4) g_mode_turned_on = true;
    log::line("app: r_multimon_mode set to %d, %s the game", mode, restart ? "restarting" : "closing");
    if (!restart) {
        status(false, T("Multimon mode is off. The game saves and closes..."));
        run("quit");
        return;
    }
    if (!schedule_relaunch()) {
        status(false, mode == 4 ? "r_multimon_mode is 4. Restart the game to start editing."
                                : "r_multimon_mode is 0. Restart the game to go back to one screen.");
        return;
    }
    status(false, mode == 4 ? T("Multimon mode is on. The game saves, closes and opens again...")
                            : T("Multimon mode is off. The game saves, closes and opens again..."));
    run("quit");
}

void turn_on_mode_4() { set_mode(4, true); }

// Without multimon mode 4 nothing can be edited: the whole window is dimmed
// (black, 50%) and a single button sits on top, like a modal. Drawn last, so
// it covers the window's content; everything under it is disabled.
// The game writes config.cfg when it exits, so editing the file with the game
// open is lost; the console command is kept (tested in ATS 1.62).
// It is its own borderless window, kept in front of the Sightline window: the
// side menu and the page are child windows, drawn over anything the main
// window itself draws, so a plain rectangle there would end up behind them.
// Called after the main window's End(), with that window's place.
void draw_mode_overlay(ImVec2 top_left, ImVec2 size)
{
    if (g_mode == 4) return;
    const float title_h = ImGui::GetFrameHeight();
    ImGui::SetNextWindowPos(ImVec2(top_left.x, top_left.y + title_h));
    ImGui::SetNextWindowSize(ImVec2(size.x, size.y - title_h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##mode_overlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    // Always in front of the main window (without taking the focus, which
    // would cancel a drag of the main window by its title bar).
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());

    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ImGui::GetWindowWidth(), a.y + ImGui::GetWindowHeight());
    const char* label = g_mode_turned_on ? T("Multimon mode is on: restart the game") : T("Turn on multimon mode (restarts the game)");
    const ImVec2 button(theme::button_width(label) + ImGui::GetFontSize() * 2, ImGui::GetFrameHeight() * 1.6f);
    ImGui::SetCursorScreenPos(ImVec2((a.x + b.x - button.x) * 0.5f, (a.y + b.y - button.y) * 0.5f));
    ImGui::BeginDisabled(g_mode_turned_on || !console::available());
    if (theme::primary_button(label, !g_mode_turned_on, button)) turn_on_mode_4();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(g_mode_turned_on ? T("The game uses the new mode after a restart.")
                                           : T("Sightline edits the game's custom multi-monitor mode (r_multimon_mode 4).\n"
                                             "This turns it on and restarts the game: it saves your progress,\n"
                                             "closes, and Steam opens it again."));
    ImGui::End();
}

void draw_page_header()
{
    theme::page_title(T(kPageNames[g_page]));
    const float sp = ImGui::GetStyle().ItemSpacing.x;
    align_right(theme::button_width(T("Undo")) + theme::button_width(T("Redo")) + theme::button_width(T("Revert")) +
                theme::button_width(T("Save")) + sp * 3);
    ImGui::BeginDisabled(g_mode != 4);
    ImGui::BeginDisabled(g_undo.empty());
    if (ImGui::Button(T("Undo"))) undo();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(T("Ctrl+Z"));
    ImGui::SameLine();
    ImGui::BeginDisabled(g_redo.empty());
    if (ImGui::Button(T("Redo"))) redo();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(T("Ctrl+Y or Ctrl+Shift+Z"));
    ImGui::SameLine();
    ImGui::BeginDisabled(!g_dirty);
    if (ImGui::Button(T("Revert"))) {
        checkpoint(); // a revert can be undone too
        if (reload_from_file()) { g_dirty = false; status(false, T("Back to the saved file")); }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(g_dirty ? T("Back to the saved file: drops the changes not saved yet (Undo brings them back).")
                                  : T("Nothing to revert: the game runs what the file has."));
    ImGui::SameLine();
    ImGui::BeginDisabled(!g_dirty);
    const bool save = theme::primary_button(T("Save"), g_dirty);
    ImGui::EndDisabled();
    if (save) {
        backup_current_file();
        g_backups_read_at = -1e9;
        if (run("multimon save")) { g_dirty = false; read_file_cfg(); status(false, T("Saved to multimon_config.sii")); }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(g_dirty ? T("Write the views to multimon_config.sii (a copy of the old file is kept).")
                                  : T("Nothing to save: the game runs what the file has."));
    ImGui::EndDisabled();
    ImGui::Spacing();
}

void draw_status_bar()
{
    ImGui::Separator();
    if (g_dirty) {
        // The dot is drawn, not typed: the fonts TSPE builds have no U+25CF.
        const ImVec4 warn(0.94f, 0.67f, 0.08f, 1);
        const float r = std::floor(ImGui::GetFontSize() * 0.22f);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + r, at.y + ImGui::GetTextLineHeight() * 0.5f), r,
                                                    ImGui::GetColorU32(warn));
        ImGui::SetCursorScreenPos(ImVec2(at.x + r * 2 + ImGui::GetStyle().ItemInnerSpacing.x * 0.6f, at.y));
        ImGui::TextColored(warn, "%s", T("Unsaved"));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("The game runs your changes; Save writes them to the file."));
        ImGui::SameLine(0, ImGui::GetFontSize());
    }
    if (!g_status.empty())
        ImGui::TextColored(g_status_error ? ImVec4(1, 0.45f, 0.45f, 1) : ImVec4(0.6f, 0.9f, 0.6f, 1), "%s", g_status.c_str());
    else
        ImGui::TextDisabled(T("Changes apply live."));
    align_right(ImGui::CalcTextSize("v" SIGHTLINE_VERSION).x);
    ImGui::TextDisabled("v" SIGHTLINE_VERSION);
}

// The main window's background alpha. The game blends its ImGui in linear
// light (an sRGB target), so a dark panel over a bright scene shows much more
// of the scene than its alpha suggests: 0.92 looked like ~0.75 in game.
// 0.98 keeps a hint of the scene and leaves the window solid to read.
constexpr float kWindowAlpha = 0.98f;

// The page has no scroll bar, so when there is more below, its bottom edge
// fades into the window color: a hint to scroll. Drawn over the content,
// inside the page, so it takes no room. Gone at the end of the page.
void draw_more_below_fade()
{
    const float left = ImGui::GetScrollMaxY() - ImGui::GetScrollY();
    if (left < 1.0f) return;
    const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    const float h = std::min(ImGui::GetFrameHeight() * 1.5f, left + ImGui::GetFrameHeight()); // thinner right before the end
    ImVec4 bg = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    bg.w = kWindowAlpha; // the main window's own alpha, so the fade ends in the same color
    ImVec4 clear = bg;
    clear.w = 0.0f;
    const ImU32 top = ImGui::GetColorU32(clear), bottom = ImGui::GetColorU32(bg);
    ImGui::GetWindowDrawList()->AddRectFilledMultiColor(ImVec2(p.x, p.y + sz.y - h), ImVec2(p.x + sz.x, p.y + sz.y), top, top, bottom,
                                                        bottom);
}

void draw_pages()
{
    const float status_h = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("nav", ImVec2(ImGui::GetFontSize() * 9.5f, -status_h));
    for (int i = 0; i < kPageCount; ++i) {
        if (theme::nav_item(T(kPageNames[i]), g_page == i) && g_page != i) {
            g_page = i;
            g_backups_read_at = -1e9; // fresh lists when a page opens
            g_layouts_read_at = -1e9;
            save_window_place();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    // No scroll bar: it appeared only on long pages and made every field
    // jump sideways when switching pages. The mouse wheel still scrolls.
    ImGui::BeginChild("page", ImVec2(0, -status_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    draw_page_header();
    ImGui::BeginDisabled(g_mode != 4); // under the mode overlay (draw_mode_overlay)
    switch (g_page) {
    case kLayout: draw_layout_page(); break;
    case kStart: draw_start_page(); break;
    case kHud: draw_hud_page(); break;
    case kLayouts: draw_layouts_page(); break;
    case kBackups: draw_backups_page(); break;
    default: draw_settings_page(); break;
    }
    ImGui::EndDisabled();
    draw_more_below_fade();
    ImGui::EndChild();
    draw_status_bar();
}

// Saved once the user lets go of the mouse, not on every frame of a drag.
void remember_window_place()
{
    const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
    const float now[4] = {std::round(p.x), std::round(p.y), std::round(s.x), std::round(s.y)};
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) || std::equal(now, now + 4, g_window)) return;
    std::copy(now, now + 4, g_window);
    save_window_place();
}

// The game's language (its g_lang setting, read through TSPE). English while unknown.
i18n::Lang game_lang() { return i18n::from_game(host::game_variable("g_lang")); }

// The language to show: the one picked, or the game's. Summaries and dates
// of the Layouts and Backups rows are made when a file is read: read them
// again in the new language.
void apply_language()
{
    i18n::Lang lang = g_lang_choice;
    if (lang == i18n::Lang::count)
        lang = game_lang();
    if (lang == i18n::current()) return;
    i18n::set(lang);
    g_layouts.clear();
    g_backups.clear();
    g_layouts_read_at = g_backups_read_at = -1e9;
    log::line("app: language %s%s", i18n::code(lang), g_lang_choice == i18n::Lang::count ? " (the game's)" : "");
}

// The language menu, in the title bar left of the close button: the name of
// the language shown, in that language. Drawn over the title bar after
// Begin; an item under the mouse keeps a click from moving the window.
void draw_language_menu()
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const ImRect bar = w->TitleBarRect();
    const ImGuiStyle& st = ImGui::GetStyle();
    const char* name = i18n::native_name(i18n::current());
    const float arrow = ImGui::GetFontSize() * 0.6f;
    const ImVec2 text = ImGui::CalcTextSize(name);
    const float width = st.FramePadding.x * 2 + text.x + st.ItemInnerSpacing.x + arrow;
    const float close = bar.GetHeight(); // the close button's square
    const ImVec2 a(bar.Max.x - close - st.ItemInnerSpacing.x - width, bar.Min.y + 2);
    const ImRect bb(a, ImVec2(a.x + width, bar.Max.y - 2));

    const ImVec2 cursor = w->DC.CursorPos, cursor_max = w->DC.CursorMaxPos;
    ImGui::PushClipRect(bar.Min, bar.Max, false);
    const ImGuiID id = ImGui::GetID("##language");
    bool hovered = false, held = false;
    if (ImGui::ItemAdd(bb, id) && ImGui::ButtonBehavior(bb, id, &hovered, &held)) ImGui::OpenPopup("##language_menu");
    const bool open = ImGui::IsPopupOpen("##language_menu");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered || open) dl->AddRectFilled(bb.Min, bb.Max, ImGui::GetColorU32(held ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered), st.FrameRounding);
    const float y = bb.Min.y + (bb.GetHeight() - text.y) * 0.5f;
    dl->AddText(ImVec2(bb.Min.x + st.FramePadding.x, y), ImGui::GetColorU32(ImGuiCol_Text), name);
    ImGui::RenderArrow(dl, ImVec2(bb.Max.x - st.FramePadding.x - arrow, y + (text.y - arrow) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text),
                       ImGuiDir_Down, 0.6f);
    if (hovered && !open) ImGui::SetTooltip("%s", T("Language"));
    ImGui::PopClipRect();
    w->DC.CursorPos = cursor, w->DC.CursorMaxPos = cursor_max;

    ImGui::SetNextWindowPos(ImVec2(bb.Max.x, bb.Max.y + 2), ImGuiCond_Appearing, ImVec2(1, 0));
    if (!ImGui::BeginPopup("##language_menu")) return;
    auto choose = [](i18n::Lang lang) {
        g_lang_choice = lang;
        save_settings();
        apply_language();
    };
    const bool follows = g_lang_choice == i18n::Lang::count;
    const std::string game_name =
        i18n::format(T("Same as the game (%s)"),
                     i18n::native_name(game_lang()));
    if (ImGui::MenuItem(game_name.c_str(), nullptr, follows)) choose(i18n::Lang::count);
    ImGui::Separator();
    for (int i = 0; i < static_cast<int>(i18n::Lang::count); ++i) {
        const auto lang = static_cast<i18n::Lang>(i);
        if (ImGui::MenuItem(i18n::native_name(lang), nullptr, !follows && g_lang_choice == lang)) choose(lang);
    }
    ImGui::Separator();
    ImGui::TextDisabled("%s", T("Translations made with AI: they may have mistakes."));
    ImGui::EndPopup();
}

} // namespace

void start(const char* game_id, const fs::path& data_dir)
{
    g_game_id = game_id ? game_id : "";
    g_dir = multimon::config_dir(game_id);
    g_config_file = g_dir / "multimon_config.sii";
    g_sl_dir = data_dir;
    g_backup_file = g_sl_dir / "backups" / "original-multimon_config.sii"; // not matched by the rotation (store.cpp)
    load_settings();
    apply_language();
    g_layouts_read_at = -1e9;
    g_adding = false; // no half-typed name or open question from before
    g_renaming.clear();
    g_row_ask = RowAsk::none;
    g_backup_to_layout.clear();
    g_mode = read_multimon_mode(g_dir / "config.cfg");
    g_loaded = false;
    g_dirty = false;
    g_first_open_done = false;
    log::line("app: game '%s', folder %s, r_multimon_mode %d, console %s", g_game_id.c_str(), g_dir.string().c_str(),
              g_mode, console::available() ? "ready" : "NOT AVAILABLE");
}

void stop()
{
    if (g_dirty) log::line("app: unsaved changes discarded at shutdown (the game keeps them until it exits)");
}

void draw()
{

    // Following the game's language: look again when the window opens (another
    // profile may be loaded since) and every 2 s while it is open (the player
    // can change it in the game's options). Wall-clock time: while the window
    // is closed, nothing here runs.
    static ULONGLONG last_draw = 0, last_look = 0;
    const ULONGLONG now = GetTickCount64();
    const bool opened = now - last_draw > 500;
    if (opened || (g_lang_choice == i18n::Lang::count && now - last_look > 2000)) {
        apply_language();
        last_look = now;
    }
    last_draw = now;
    if (!g_first_open_done) on_first_open();
    draw_views(); // before the window: hover state is from the previous frame either way

    // Where it was left last time, pulled back on screen if the resolution
    // shrank since (a window out of reach could never be moved back).
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    float pos_x = g_window[0], pos_y = g_window[1], width = g_window[2] > 0 ? g_window[2] : 820, height = g_window[3] > 0 ? g_window[3] : 780;
    width = std::min(width, std::max(200.0f, display.x)), height = std::min(height, std::max(150.0f, display.y));
    pos_x = std::clamp(pos_x, 0.0f, std::max(0.0f, display.x - 120)), pos_y = std::clamp(pos_y, 0.0f, std::max(0.0f, display.y - 60));
    ImGui::SetNextWindowPos(ImVec2(pos_x, pos_y), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_FirstUseEver);
    // Narrower than this, names and values get squeezed; never more than the
    // game window.
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(640.0f, display.x), std::min(420.0f, display.y)),
                                        ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowBgAlpha(kWindowAlpha);
    bool open = true;
    // Title like the game's breadcrumb, bold capitals, in Sightline's cyan. Only the title
    // is drawn inside Begin, so popping right after it leaves the content alone.
    if (theme::bold()) ImGui::PushFont(theme::bold());
    ImGui::PushStyleColor(ImGuiCol_Text, theme::accent());
    const bool expanded = ImGui::Begin("SIGHTLINE###Sightline", &open, ImGuiWindowFlags_NoCollapse);
    ImGui::PopStyleColor();
    if (theme::bold()) ImGui::PopFont();
    if (!expanded) {
        ImGui::End();
        return;
    }
    remember_window_place();
    draw_language_menu();

    // A new interaction starts once nothing is held: the next change is a new undo step.
    if (!ImGui::IsAnyItemActive() && !g_view_drag.active) g_in_edit = false;

    // Ctrl+Z / Ctrl+Y (or Ctrl+Shift+Z). Not while typing (text fields have
    // their own undo) or dragging. While TSPE's hotkey field waits for keys,
    // ImGui gets none, so choosing Ctrl+Z as the hotkey undoes nothing.
    // Handled before the sections are drawn, because undo rebuilds the monitor list.
    const ImGuiIO& io = ImGui::GetIO();
    // Shortcuts only while Sightline has the keyboard: no plugin capturing
    // input after it, and its window focused, or no window at all (a click on
    // the game screen, where the views are drawn, unfocuses every window).
    // Another plugin's window in focus takes them.
    const bool focused = host::owns_input() && (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
                                                !ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow));
    if (focused && io.KeyCtrl && !io.KeyAlt && !io.WantTextInput && !ImGui::IsAnyItemActive() && !g_view_drag.active) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) redo();
            else undo();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            redo();
        }
    }
    // Delete removes the selected view (Layout page only, nothing typed or open).
    if (focused && g_page == kLayout && g_mode == 4 && g_selected >= 0 && g_selected < static_cast<int>(g_cfg.monitors.size()) &&
        !io.KeyCtrl && !io.KeyAlt && !io.KeyShift && !io.WantTextInput && !ImGui::IsAnyItemActive() &&
        !g_view_drag.active && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        remove_view(std::string(g_cfg.monitors[g_selected].name));
    // Ctrl+Left / Ctrl+Right open the previous / next view (round the end),
    // Ctrl+1 to 9 the view of that tab. Not while typing: text fields move by
    // word with Ctrl+arrows.
    if (focused && g_page == kLayout && g_mode == 4 && !g_cfg.monitors.empty() && io.KeyCtrl && !io.KeyAlt && !io.KeyShift &&
        !io.WantTextInput && !ImGui::IsAnyItemActive() && !g_view_drag.active &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        const int n = static_cast<int>(g_cfg.monitors.size());
        const int at = g_selected >= 0 && g_selected < n ? g_selected : -1;
        int to = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) to = at < 0 ? n - 1 : (at + n - 1) % n;
        else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) to = at < 0 ? 0 : (at + 1) % n;
        for (int k = 0; k < 9 && to < 0; ++k)
            if (k < n && (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + k), false) ||
                          ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_Keypad1 + k), false)))
                to = k;
        if (to >= 0) {
            g_selected = to;
            g_select_request = to;
        }
    }

    if (!console::available()) {
        ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), T("The game console can't be used on this game version until TSPE is updated."));
        ImGui::BeginDisabled();
    }

    draw_pages();
    draw_danger_popup();
    if (g_reload.due) { // safe point: nothing is iterating the monitor list now
        g_reload.due = false;
        apply_with_reload({g_reload.monitor}, *g_reload.attr, g_reload.expected);
    }
    if (!console::available()) ImGui::EndDisabled();
    const ImVec2 place = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    ImGui::End();
    draw_mode_overlay(place, size); // last: covers everything when mode 4 is off
    if (!open) host::set_visible(false);
}

} // namespace sl::app
