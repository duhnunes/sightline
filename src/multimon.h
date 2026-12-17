#pragma once

// The multimon configuration model, its file format, and the console commands
// that change it in the running game.
//
// Attribute meanings: https://eurotrucksimulator2.com/multimon_config.php

#include <optional>
#include <string>
#include <vector>

namespace sl::multimon {

struct Monitor {
    std::string name;
    float normalized_x = 0, normalized_y = 0, normalized_width = 1, normalized_height = 1;
    float horizontal_fov_relative_offset = 0, vertical_fov_relative_offset = 0;
    float heading_offset = 0, pitch_offset = 0, roll_offset = 0;
    float camera_space_offset[3] = {0, 0, 0};
    float horizontal_fov_override = 0, vertical_fov_override = 0;
    float frustum_subrect_x = 0, frustum_subrect_y = 0, frustum_subrect_width = 1, frustum_subrect_height = 1;
    bool render_interior = true, render_exterior = true;
};

struct Config {
    float normalized_ui_x = 0, normalized_ui_width = 1;
    std::vector<Monitor> monitors; // in file order (monitors[0..n])
};

// --- Attribute table: drives both the UI and the commands -------------------

enum class Kind { number, vec3, flag };

struct Attribute {
    const char* name;  // exactly as in the file and the `multimon set` command
    Kind kind;
    float Monitor::*number;     // Kind::number
    float (Monitor::*vec3)[3];  // Kind::vec3
    bool Monitor::*flag;        // Kind::flag
    float min, max, speed;      // UI hints
    const char* unit;
    const char* help;
    // Changing it makes the game rebuild render targets (stutters even at
    // 4 updates/s): the UI applies it only when the slider is released.
    bool heavy = false;
    // Turning it OFF crashed the game in testing: the UI asks first.
    const char* danger_off = nullptr;
    // Note: flags are applied through the file (app.cpp, apply_with_reload)
    // because `multimon set <m> <flag> true` is ignored by the game.
};

const std::vector<Attribute>& monitor_attributes();

// --- File (SII text) --------------------------------------------------------

struct ParseResult {
    std::optional<Config> config;
    std::string error; // set when config is empty
};
ParseResult parse(const std::string& text);
ParseResult load_file(const std::wstring& path);

// Change one attribute of one monitor inside SII text, keeping everything else
// byte-for-byte. Returns the new text, or nothing if the monitor/attribute line
// was not found. Used for flags: `multimon set <m> render_interior true` is
// accepted but ignored by ATS 1.62.1.1, while the file accepts it.
std::optional<std::string> patch_attribute(const std::string& text, const std::string& monitor, const char* attribute,
                                           const std::string& value);

// A name the game's console commands can reach: letters, digits and '_', and
// not "ui" (the HUD's target). The file format takes any quoted name
// (`name: "my view"`), but a command reads only the first word ("my").
bool command_safe_name(const std::string& name);

struct Rename {
    std::string from, to;
};

// Gives every view whose name the commands cannot reach a name they can
// ("my view" -> "my_view"), unique among the views, keeping the rest of the
// text byte-for-byte. Views with no name are left as they are. Returns the
// text unchanged when there is nothing to rename.
std::string fix_view_names(const std::string& text, std::vector<Rename>* renames = nullptr);

// The same configuration saved twice differs only in the unit ids the game
// generates on every save ("_nameless.245.3734.84e8"): this drops them, so two
// snapshots can be compared (undo skips steps where nothing changed).
std::string without_unit_ids(const std::string& text);

// --- Commands for the running game --------------------------------------------

std::string format_value(const Monitor& m, const Attribute& a);         // "71", "true", "0.9 0.1 0.2"
std::string set_command(const std::string& target, const Attribute& a, const Monitor& m); // target = monitor name
std::string set_ui_command(const char* attribute, float value);

// True when both run the same layout: the HUD and every view's numbers and
// flags, in the same order, within the rounding the game's file adds. View
// names are not compared (they are never shown in the game).
bool same_layout(const Config& a, const Config& b);

// One line for lists: "3 views · HUD center third · cabin hidden" (UTF-8).
std::string summary(const Config& c);

// --- Panorama template ------------------------------------------------------
//
// N views side by side, each turned so that together they cover `total_deg`
// of the horizon (360 = all around, like a street-view camera). Each view gets
// total/N degrees of horizontal FOV; the game derives the vertical FOV from
// the view's aspect ratio when only the horizontal one is overridden.

struct Panorama {
    int views = 3;           // 2..4 (the game allows up to 4 monitors)
    float total_deg = 180;   // 30..360
    float camera_offset[3] = {0, 0, 0}; // same camera_space_offset on every view
};

constexpr int kPanoramaMinViews = 2, kPanoramaMaxViews = 4;

// The views, left to right on the screen, already holding their values.
// Names: pano_1 .. pano_N. Empty when the parameters are out of range.
std::vector<Monitor> panorama_views(const Panorama& p);
// Console commands that build it from scratch (init empty, add, set, make_primary).
std::vector<std::string> panorama_commands(const Panorama& p);
// Which way positive heading_offset turns. Set from in-game testing.
extern const float kHeadingLeftSign;

// --- Field of view from the player's screens --------------------------------
//
// The "correct" field of view: a view covers the same angle in the game as
// its part of the real screen covers in the player's sight, so the road looks
// as it would through the windshield. For one screen of width w seen from d:
// 2 * atan(w / 2d). With several screens side by side (Eyefinity / Surround),
// each one is taken as turned to face the eyes, the gap between two screens'
// pictures (the bezels) adding its own angle.

struct Screens {
    float diagonal_cm = 0; // one screen's picture, corner to corner
    float aspect = 16.0f / 9.0f; // one screen's width / height
    int across = 1;        // side by side, in one game window
    float distance_cm = 0; // eyes to the screen in front of them
    float gap_cm = 0;      // between the pictures of two screens
};

// Width of one screen's picture. 0 when the screens are not set.
float screen_width_cm(const Screens& s);

// The angle from straight ahead to the point at `x` across the game window
// (0 = left edge, 1 = right), degrees, + to the right.
float sight_angle(const Screens& s, float x);

struct Aim {
    float fov = 0;     // horizontal_fov_override, degrees
    float heading = 0; // heading_offset, degrees (kHeadingLeftSign applied)
};

// The view spanning x0..x1 of the window: the angle it covers, and where it
// looks. Exact for a view that fills whole screens; close for one that does
// not (the game's view is always centered on where it looks). Empty when the
// screens are not set or the view would cover 179 degrees or more.
std::optional<Aim> aim(const Screens& s, float x0, float x1);

// Where the game keeps the file: <Documents>\<game folder>\multimon_config.sii
// game_id: "ats" or "eut2" (from the SDK). Empty when unknown.
std::wstring config_dir(const char* game_id);

} // namespace sl::multimon
