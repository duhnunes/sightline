// Tests for the multimon model: parsing multimon_config.sii and building commands.
// tests/data/two_monitors.sii is a real file written by ATS 1.62.
// Build/run: tests\run_multimon_test.cmd

#include "multimon.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int g_fail = 0;
#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) { std::printf("FAIL %s\n", msg); ++g_fail; }          \
        else std::printf("ok   %s\n", msg);                                \
    } while (0)

static bool eq(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static const sl::multimon::Attribute& attr(const char* name)
{
    for (const auto& a : sl::multimon::monitor_attributes())
        if (std::string(a.name) == name) return a;
    std::printf("no attribute %s\n", name);
    std::abort();
}

int main()
{
    using namespace sl::multimon;

    // 1) real file from the game
    auto r = load_file(L"tests\\data\\two_monitors.sii");
    CHECK(r.config.has_value(), "real file parses");
    if (!r.config) { std::printf("error: %s\n", r.error.c_str()); return 1; }
    const Config& c = *r.config;
    CHECK(eq(c.normalized_ui_x, 0.333333f) && eq(c.normalized_ui_width, 0.333333f), "ui attributes");
    CHECK(c.monitors.size() == 2, "two monitors in file order");
    const Monitor& left = c.monitors[0];
    const Monitor& right = c.monitors[1];
    CHECK(left.name == "left" && right.name == "right", "monitor names");
    CHECK(eq(left.normalized_width, 0.5f) && eq(right.normalized_x, 0.5f), "normalized rects");
    CHECK(eq(left.horizontal_fov_relative_offset, -10.0f), "negative relative offset");
    CHECK(eq(left.camera_space_offset[0], 0.9f) && eq(left.camera_space_offset[1], 0.1f) &&
              eq(left.camera_space_offset[2], 0.2f), "vector attribute");
    CHECK(eq(left.horizontal_fov_override, 71.0f) && eq(right.horizontal_fov_override, 90.0f), "fov overrides");
    CHECK(left.render_interior && left.render_exterior, "flags");
    CHECK(monitor_attributes().size() == 18, "18 attributes besides the name (as in the file)");

    // 2) commands
    CHECK(set_command("left", attr("horizontal_fov_override"), left) == "multimon set left horizontal_fov_override 71",
          "number command");
    CHECK(set_command("left", attr("camera_space_offset"), left) == "multimon set left camera_space_offset 0.9 0.1 0.2",
          "vector command");
    Monitor m = right;
    m.render_interior = false;
    CHECK(set_command("right", attr("render_interior"), m) == "multimon set right render_interior false", "flag command");
    CHECK(set_ui_command("normalized_ui_x", 0.25f) == "multimon set ui normalized_ui_x 0.25", "ui command");

    // 3) malformed input is reported, never crashes
    CHECK(!parse("").config && !parse("").error.empty(), "empty text rejected");
    CHECK(!parse("SiiNunit\n{\nmulti_config : x {\n}\n}\n").config, "no multimon_config unit rejected");
    auto bad_ref = parse("SiiNunit\n{\nmultimon_config : a {\n monitors: 1\n monitors[0]: nope\n}\n}\n");
    CHECK(!bad_ref.config && bad_ref.error.find("unknown unit") != std::string::npos, "dangling monitor reference");
    auto comments = parse("SiiNunit\n{\n# comment\nmultimon_config : a { \n normalized_ui_x: 0.5 // trailing\n monitors: 0\n}\n}\n");
    CHECK(comments.config && eq(comments.config->normalized_ui_x, 0.5f), "comments ignored");

    // 4) editing one attribute inside the SII text
    {
        std::ifstream f("tests\\data\\two_monitors.sii", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        // make 'right' interior false first, then flip it back with a patch
        auto off = patch_attribute(text, "right", "render_interior", "false");
        CHECK(off.has_value(), "patch finds the right monitor's attribute");
        auto parsed = parse(*off);
        CHECK(parsed.config && !parsed.config->monitors[1].render_interior && parsed.config->monitors[0].render_interior,
              "only 'right' changed");
        CHECK(off->size() == text.size() + 1, "only one line changed (true -> false is one byte longer)");
        CHECK(off->find("\r\n") != std::string::npos, "CRLF line endings kept");
        auto on = patch_attribute(*off, "right", "render_interior", "true");
        CHECK(on && *on == text, "patching back restores the original bytes");
        CHECK(!patch_attribute(text, "center", "render_interior", "true"), "unknown monitor -> nothing");
        CHECK(!patch_attribute(text, "left", "no_such_attribute", "1"), "unknown attribute -> nothing");
    }

    // 5) panorama template
    {
        Panorama p;
        p.views = 4;
        p.total_deg = 360;
        auto v = panorama_views(p);
        CHECK(v.size() == 4, "360: four views");
        const float s = kHeadingLeftSign;
        CHECK(v.size() == 4 && eq(v[0].heading_offset, s * 135) && eq(v[1].heading_offset, s * 45) &&
                  eq(v[2].heading_offset, -s * 45) && eq(v[3].heading_offset, -s * 135),
              "360: headings 135 / 45 / -45 / -135 (left to right)");
        CHECK(v.size() == 4 && eq(v[0].horizontal_fov_override, 90) && eq(v[3].normalized_x, 0.75f) &&
                  eq(v[3].normalized_width, 0.25f),
              "360: 90 deg each, quarters of the screen");

        p.views = 3;
        p.total_deg = 180;
        v = panorama_views(p);
        CHECK(v.size() == 3 && eq(v[1].heading_offset, 0) && eq(v[0].heading_offset, s * 60) &&
                  eq(v[1].horizontal_fov_override, 60),
              "3 x 60: center looks ahead");

        p.camera_offset[1] = 2.5f;
        auto cmds = panorama_commands(p);
        CHECK(!cmds.empty() && cmds.front() == "multimon init empty", "starts from an empty layout");
        CHECK(cmds.size() == 1 + 3 + 3 * 3 + 1, "add + heading + fov + offset per view, then primary");
        bool has_add = false, has_offset = false;
        for (const auto& c : cmds) {
            if (c == "multimon add pano_2 0.333333 0 0.333333 1") has_add = true;
            if (c == "multimon set pano_3 camera_space_offset 0 2.5 0") has_offset = true;
        }
        CHECK(has_add, "add command text");
        CHECK(has_offset, "camera offset command text");
        CHECK(cmds.back() == "multimon make_primary pano_2", "center view is primary");

        p.views = 2;
        p.total_deg = 360; // 180 per view: impossible
        CHECK(panorama_views(p).empty(), "rejects 180 deg per view");
        p.views = 5;
        p.total_deg = 180;
        CHECK(panorama_views(p).empty(), "rejects more than 4 views");
    }

    // 6) comparing two saves of the same layout (undo)
    {
        std::ifstream f("tests\\data\\two_monitors.sii", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string a = ss.str();
        std::string b = a; // the same layout saved again: new ids, same content
        for (size_t p = 0; (p = b.find("3734", p)) != std::string::npos; p += 4) b.replace(p, 4, "9f0c");
        CHECK(a != b && without_unit_ids(a) == without_unit_ids(b), "same layout, new ids -> equal");
        auto changed = patch_attribute(a, "left", "heading_offset", "15.000000");
        CHECK(changed && without_unit_ids(a) != without_unit_ids(*changed), "a changed value -> different");
        CHECK(without_unit_ids(a).find("_nameless") == std::string::npos, "every id removed");
        CHECK(without_unit_ids("monitors[0]: _nameless.245.3734.84e8\r\n") == "monitors[0]: \r\n", "id at end of line");
    }

    // 6b) renaming a view through the file (Layout: Rename)
    {
        std::ifstream f("tests\\data\\two_monitors.sii", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const auto renamed = patch_attribute(ss.str(), "left", "name", "center");
        auto p = renamed ? parse(*renamed) : ParseResult{};
        CHECK(p.config && p.config->monitors.size() == 2 && p.config->monitors[0].name == "center" &&
                  p.config->monitors[1].name == "right",
              "rename: the view keeps its place, the other is untouched");
        CHECK(p.config && eq(p.config->monitors[0].horizontal_fov_override, 71) && eq(p.config->monitors[0].camera_space_offset[0], 0.9f),
              "rename: its values are kept");
        CHECK(!patch_attribute(ss.str(), "missing", "name", "x"), "rename: unknown view -> nothing");
    }

    // 7) same layout and the one-line summary (Profiles list)
    {
        Config a = c, b = c;
        CHECK(same_layout(a, b), "a layout equals itself");
        b.monitors[0].heading_offset += 0.00001f;
        b.normalized_ui_x += 0.0000004f;
        CHECK(same_layout(a, b), "file rounding is not a change");
        b.monitors[0].heading_offset += 1.0f;
        CHECK(!same_layout(a, b), "a turned view is a change");
        b = c;
        b.monitors[1].render_interior = !b.monitors[1].render_interior;
        CHECK(!same_layout(a, b), "a flag is a change");
        b = c;
        b.monitors[0].camera_space_offset[2] += 0.5f;
        CHECK(!same_layout(a, b), "a moved camera is a change");
        b = c;
        b.monitors.pop_back();
        CHECK(!same_layout(a, b), "a missing view is a change");
        b = c;
        b.monitors[0].name = "renamed";
        CHECK(same_layout(a, b), "view names do not count");

        const std::string dot = " \xC2\xB7 ";
        CHECK(summary(c) == "2 views" + dot + "HUD center third", "summary: real file");
        Config s = c;
        s.normalized_ui_x = 0;
        s.normalized_ui_width = 1;
        s.monitors.resize(1);
        CHECK(summary(s) == "1 view" + dot + "HUD whole window", "summary: one view, whole window");
        s.normalized_ui_x = 0.25f;
        s.normalized_ui_width = 0.5f;
        s.monitors[0].render_interior = false;
        CHECK(summary(s) == "1 view" + dot + "HUD 25-75 %" + dot + "cabin hidden", "summary: custom HUD, cabin hidden");
    }

    // 7b) view names the console commands cannot reach
    {
        CHECK(command_safe_name("left") && command_safe_name("pano_1") && command_safe_name("A9"), "safe names");
        CHECK(!command_safe_name("") && !command_safe_name("ui") && !command_safe_name("my view") &&
                  !command_safe_name("tela\xc3\xa0") && !command_safe_name("a-b"),
              "unsafe names");
        auto unit = [](const char* id, const char* name) {
            return std::string("monitor_config : ") + id + " {\n name: " + name +
                   "\n normalized_x: 0\n normalized_y: 0\n normalized_width: 1\n normalized_height: 1\n}\n";
        };
        const std::string text = std::string("SiiNunit\n{\nmultimon_config : _nameless.1 {\n normalized_ui_x: 0\n"
                                             " normalized_ui_width: 1\n monitors: 6\n") +
                                 " monitors[0]: _nameless.a\n monitors[1]: _nameless.b\n monitors[2]: _nameless.c\n"
                                 " monitors[3]: _nameless.d\n monitors[4]: _nameless.e\n monitors[5]: _nameless.f\n}\n\n" +
                                 unit("_nameless.a", "\"my view\"") + unit("_nameless.b", "my_view") +
                                 unit("_nameless.c", "\"my view\"") + unit("_nameless.d", "ui") +
                                 unit("_nameless.e", "\"???\"") + unit("_nameless.f", "\"tela \xc3\xa0 esquerda\"") + "}\n";
        std::vector<Rename> renames;
        const std::string fixed = fix_view_names(text, &renames);
        auto fr = parse(fixed);
        CHECK(fr.config && fr.config->monitors.size() == 6, "fixed text still parses");
        if (fr.config) {
            const auto& v = fr.config->monitors;
            CHECK(v[0].name == "my_view_2" && v[1].name == "my_view" && v[2].name == "my_view_3",
                  "space -> '_', unique against existing and repeated names");
            CHECK(v[3].name == "view" && v[4].name == "view_2", "'ui' and a name of symbols get 'view'");
            CHECK(v[5].name == "tela_esquerda", "non-ASCII letters dropped");
            bool all_safe = true;
            for (const auto& m : v) all_safe = all_safe && command_safe_name(m.name);
            CHECK(all_safe, "every name is safe after fixing");
        }
        CHECK(renames.size() == 5 && renames[0].from == "my view" && renames[0].to == "my_view_2", "renames reported");
        std::string real;
        {
            std::ifstream f("tests\\data\\two_monitors.sii", std::ios::binary);
            std::stringstream ss;
            ss << f.rdbuf();
            real = ss.str();
        }
        std::vector<Rename> none;
        CHECK(fix_view_names(real, &none) == real && none.empty(), "safe names: text unchanged byte for byte");
    }

    // 7c) field of view from the player's screens (values worked out by hand)
    {
        Screens one;
        one.diagonal_cm = 27 * 2.54f; // a 27" 16:9 screen
        one.distance_cm = 70;
        CHECK(std::fabs(screen_width_cm(one) - 59.773f) < 0.01f, "27\" 16:9 is 59.8 cm wide");
        auto whole = aim(one, 0, 1);
        CHECK(whole && std::fabs(whole->fov - 46.240f) < 0.01f && whole->heading == 0, "one screen at 70 cm: 46.2 deg, straight ahead");
        auto left_half = aim(one, 0, 0.5f);
        CHECK(left_half && std::fabs(left_half->fov - 23.120f) < 0.01f && std::fabs(left_half->heading - 11.560f) < 0.01f,
              "left half: half the angle, turned left");
        Screens three = one;
        three.across = 3;
        auto l = aim(three, 0, 1.0f / 3), c = aim(three, 1.0f / 3, 2.0f / 3), r = aim(three, 2.0f / 3, 1);
        CHECK(l && c && r && std::fabs(l->fov - 46.240f) < 0.01f && std::fabs(c->fov - 46.240f) < 0.01f &&
                  std::fabs(r->fov - 46.240f) < 0.01f,
              "three screens: each view covers one screen");
        CHECK(l && c && r && std::fabs(l->heading - 46.240f) < 0.01f && c->heading == 0 && std::fabs(r->heading + 46.240f) < 0.01f,
              "three screens: sides turned by one screen, left positive");
        three.gap_cm = 2;
        auto lg = aim(three, 0, 1.0f / 3);
        CHECK(lg && std::fabs(lg->fov - 46.240f) < 0.01f && std::fabs(lg->heading - 47.877f) < 0.01f, "bezels add their angle to the turn");
        Screens ultrawide;
        ultrawide.diagonal_cm = 34 * 2.54f;
        ultrawide.aspect = 21.0f / 9.0f;
        ultrawide.distance_cm = 60;
        auto uw = aim(ultrawide, 0, 1);
        CHECK(uw && std::fabs(uw->fov - 66.968f) < 0.01f, "34\" 21:9 at 60 cm: 67.0 deg");
        Screens close = three;
        close.distance_cm = 5;
        CHECK(!aim(close, 0, 1), "179 deg or more: no answer");
        CHECK(!aim(Screens{}, 0, 1), "screens not set: no answer");
    }

    // 8) where the file lives
    const std::wstring dir = config_dir("ats");
    CHECK(dir.size() > 24 && dir.substr(dir.size() - 24) == L"American Truck Simulator", "ATS documents folder");
    CHECK(config_dir("unknown").empty(), "unknown game -> no folder");

    std::printf(g_fail ? "FAILED (%d)\n" : "PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
