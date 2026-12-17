#include "multimon.h"

#include "i18n.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace sl::multimon {

const std::vector<Attribute>& monitor_attributes()
{
    using M = Monitor;
    auto num = [](const char* n, float M::*p, float lo, float hi, float sp, const char* unit, const char* help) {
        return Attribute{n, Kind::number, p, nullptr, nullptr, lo, hi, sp, unit, help};
    };
    static const std::vector<Attribute> table = [&] {
    std::vector<Attribute> t = {
        num("normalized_x", &M::normalized_x, 0, 1, 0.001f, "0..1", "Left edge of this monitor on the virtual screen (0 = left)."),
        num("normalized_y", &M::normalized_y, 0, 1, 0.001f, "0..1", "Top edge of this monitor on the virtual screen (0 = top; higher values move it down)."),
        num("normalized_width", &M::normalized_width, 0, 1, 0.001f, "0..1", "Width on the virtual screen."),
        num("normalized_height", &M::normalized_height, 0, 1, 0.001f, "0..1", "Height on the virtual screen."),
        num("heading_offset", &M::heading_offset, -180, 180, 0.1f, "deg", "Turns this view: positive = left, negative = right."),
        num("pitch_offset", &M::pitch_offset, -90, 90, 0.1f, "deg", "Tilts this view up/down."),
        num("roll_offset", &M::roll_offset, -180, 180, 0.1f, "deg", "Rotates this view around its center."),
        num("horizontal_fov_relative_offset", &M::horizontal_fov_relative_offset, -20, 20, 0.01f, "x FOV",
            "Multiplied by the primary monitor's FOV and added to heading. 1 = one full view to the side."),
        num("vertical_fov_relative_offset", &M::vertical_fov_relative_offset, -20, 20, 0.01f, "x FOV",
            "Multiplied by the primary monitor's FOV and added to pitch."),
        num("horizontal_fov_override", &M::horizontal_fov_override, 0, 179, 0.1f, "deg",
            "0 = game FOV. Non-zero: used directly; the vertical one follows the aspect ratio."),
        num("vertical_fov_override", &M::vertical_fov_override, 0, 179, 0.1f, "deg",
            "0 = game FOV. Non-zero: used directly; the horizontal one follows the aspect ratio."),
        Attribute{"camera_space_offset", Kind::vec3, nullptr, &M::camera_space_offset, nullptr, -5, 5, 0.005f, "m?",
                  "Moves this view's camera from the standard position (verified in game):\n"
                  "x: - left / + right    y: - down / + up    z: - forward / + back"},
        num("frustum_subrect_x", &M::frustum_subrect_x, 0, 1, 0.001f, "0..1", TN("Part of the view cone drawn on this monitor.")),
        num("frustum_subrect_y", &M::frustum_subrect_y, 0, 1, 0.001f, "0..1", TN("Part of the view cone drawn on this monitor.")),
        num("frustum_subrect_width", &M::frustum_subrect_width, 0, 1, 0.001f, "0..1",
            TN("Part of the view cone drawn on this monitor. Changes the aspect: correct with the FOV overrides.")),
        num("frustum_subrect_height", &M::frustum_subrect_height, 0, 1, 0.001f, "0..1",
            TN("Part of the view cone drawn on this monitor. Changes the aspect: correct with the FOV overrides.")),
        Attribute{"render_interior", Kind::flag, nullptr, nullptr, &M::render_interior, 0, 0, 0, "", TN("Draw the cabin interior.")},
        Attribute{"render_exterior", Kind::flag, nullptr, nullptr, &M::render_exterior, 0, 0, 0, "",
                  TN("Draw the world outside the cabin (shadows still include it). Meant for a dashboard-only view.")},
    };
    for (Attribute& a : t) {
        const std::string n = a.name;
        // Observed in ATS 1.62.1.1 (2026-11-07):
        if (n == "normalized_width" || n == "normalized_height") a.heavy = true;   // stutter when dragged
        // 2026-11-08: dragging x/y in a field (a new value every frame) froze the
        // game too. Moving a view on the screen stays live (pixel steps, no freeze).
        if (n == "normalized_x" || n == "normalized_y") a.heavy = true;
        if (n == "render_exterior")
            a.danger_off = TN("Turning render_exterior OFF crashed the game in testing (ATS 1.62.1.1).\n"
                              "It is meant for a dashboard-only view. Save your work first.");
    }
    return t;
    }();
    return table;
}

// --- SII text -------------------------------------------------------------

namespace {

std::string trim(std::string s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

struct Unit {
    std::string cls, id;
    std::map<std::string, std::string> attrs;
};

bool parse_float(const std::string& v, float& out)
{
    char* end = nullptr;
    const std::string t = trim(v);
    out = std::strtof(t.c_str(), &end);
    return end && end != t.c_str() && *end == '\0';
}

std::string unquote(std::string v)
{
    v = trim(v);
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
    return v;
}

} // namespace

ParseResult parse(const std::string& text)
{
    std::vector<Unit> units;
    std::istringstream in(text);
    std::string line;
    Unit* cur = nullptr;
    int lineno = 0, depth = 0;
    while (std::getline(in, line)) {
        ++lineno;
        if (auto c = line.find('#'); c != std::string::npos) line.erase(c);
        if (auto c = line.find("//"); c != std::string::npos) line.erase(c);
        line = trim(line);
        if (line.empty() || line == "SiiNunit") continue;
        if (line == "{") { ++depth; continue; }
        if (line == "}") {
            if (cur) cur = nullptr;
            else --depth;
            continue;
        }
        if (line.back() == '{') { // "<class> : <id> {"
            const std::string head = trim(line.substr(0, line.size() - 1));
            const auto colon = head.find(':');
            if (colon == std::string::npos) return {std::nullopt, "line " + std::to_string(lineno) + ": unit without ':'"};
            units.push_back({trim(head.substr(0, colon)), trim(head.substr(colon + 1)), {}});
            cur = &units.back();
            continue;
        }
        if (!cur) continue;
        const auto colon = line.find(':');
        if (colon == std::string::npos) return {std::nullopt, "line " + std::to_string(lineno) + ": attribute without ':'"};
        cur->attrs[trim(line.substr(0, colon))] = trim(line.substr(colon + 1));
    }

    const Unit* root = nullptr;
    std::map<std::string, const Unit*> by_id;
    for (const auto& u : units) {
        if (u.cls == "multimon_config") root = &u;
        by_id[u.id] = &u;
    }
    if (!root) return {std::nullopt, "no multimon_config unit"};

    Config cfg;
    auto get_f = [](const Unit& u, const char* k, float& out) {
        auto it = u.attrs.find(k);
        if (it != u.attrs.end()) parse_float(it->second, out);
    };
    get_f(*root, "normalized_ui_x", cfg.normalized_ui_x);
    get_f(*root, "normalized_ui_width", cfg.normalized_ui_width);

    float count_f = 0;
    get_f(*root, "monitors", count_f);
    const int count = static_cast<int>(count_f);
    for (int i = 0; i < count; ++i) {
        auto ref = root->attrs.find("monitors[" + std::to_string(i) + "]");
        if (ref == root->attrs.end()) return {std::nullopt, "missing monitors[" + std::to_string(i) + "]"};
        auto unit = by_id.find(ref->second);
        if (unit == by_id.end()) return {std::nullopt, "monitors[" + std::to_string(i) + "] points to unknown unit " + ref->second};
        const Unit& u = *unit->second;

        Monitor m;
        if (auto n = u.attrs.find("name"); n != u.attrs.end()) m.name = unquote(n->second);
        for (const Attribute& a : monitor_attributes()) {
            auto it = u.attrs.find(a.name);
            if (it == u.attrs.end()) continue;
            switch (a.kind) {
            case Kind::number: parse_float(it->second, m.*(a.number)); break;
            case Kind::flag: m.*(a.flag) = trim(it->second) == "true"; break;
            case Kind::vec3: {
                std::string v = trim(it->second);
                if (v.size() >= 2 && v.front() == '(' && v.back() == ')') v = v.substr(1, v.size() - 2);
                float xyz[3] = {0, 0, 0};
                std::istringstream vs(v);
                std::string part;
                for (int k = 0; k < 3 && std::getline(vs, part, ','); ++k) parse_float(part, xyz[k]);
                for (int k = 0; k < 3; ++k) (m.*(a.vec3))[k] = xyz[k];
                break;
            }
            }
        }
        cfg.monitors.push_back(std::move(m));
    }
    return {cfg, {}};
}

std::optional<std::string> patch_attribute(const std::string& text, const std::string& monitor, const char* attribute,
                                           const std::string& value)
{
    // Walk the text line by line, remembering where each unit starts and ends,
    // to find the monitor_config unit whose name matches.
    struct Line {
        size_t begin, end; // [begin, end) without the line break
    };
    std::vector<Line> lines;
    for (size_t pos = 0; pos <= text.size();) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        size_t end = nl;
        if (end > pos && text[end - 1] == '\r') --end;
        lines.push_back({pos, end});
        pos = nl + 1;
    }
    auto str = [&](const Line& l) { return text.substr(l.begin, l.end - l.begin); };
    auto key_of = [](const std::string& l, std::string& value_out) {
        const std::string t = trim(l);
        const auto c = t.find(':');
        if (c == std::string::npos) return std::string();
        value_out = trim(t.substr(c + 1));
        return trim(t.substr(0, c));
    };

    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string head = trim(str(lines[i]));
        if (head.rfind("monitor_config", 0) != 0 || head.empty() || head.back() != '{') continue;
        // find the end of this unit and check its name
        size_t close = i + 1;
        bool name_match = false;
        size_t attr_line = std::string::npos;
        for (; close < lines.size(); ++close) {
            const std::string l = str(lines[close]);
            if (trim(l) == "}") break;
            std::string v;
            const std::string k = key_of(l, v);
            if (k == "name" && unquote(v) == monitor) name_match = true;
            if (k == attribute) attr_line = close;
        }
        if (!name_match) {
            i = close;
            continue;
        }
        if (attr_line == std::string::npos) return std::nullopt;
        const Line& l = lines[attr_line];
        const std::string old = str(l);
        const auto colon = old.find(':');
        const std::string replaced = old.substr(0, colon + 1) + " " + value;
        return text.substr(0, l.begin) + replaced + text.substr(l.end);
    }
    return std::nullopt;
}

bool command_safe_name(const std::string& name)
{
    if (name.empty() || name == "ui") return false;
    for (unsigned char c : name)
        if (!(std::isalnum(c) && c < 0x80) && c != '_') return false;
    return true;
}

namespace {
constexpr size_t kMaxViewName = 31; // what the Rename field takes

std::string safe_version(const std::string& name)
{
    std::string out;
    for (unsigned char c : name) {
        const bool keep = (std::isalnum(c) && c < 0x80) || c == '_';
        if (keep) out.push_back(static_cast<char>(c));
        else if (!out.empty() && out.back() != '_') out.push_back('_');
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.size() > kMaxViewName) out.resize(kMaxViewName);
    if (out.empty() || out == "ui") out = "view";
    return out;
}
} // namespace

std::string fix_view_names(const std::string& text, std::vector<Rename>* renames)
{
    const ParseResult parsed = parse(text);
    if (!parsed.config) return text;
    std::vector<std::string> taken;
    for (const Monitor& m : parsed.config->monitors)
        if (command_safe_name(m.name)) taken.push_back(m.name);
    auto is_taken = [&](const std::string& n) { return std::find(taken.begin(), taken.end(), n) != taken.end(); };

    std::string out = text;
    for (const Monitor& m : parsed.config->monitors) {
        if (m.name.empty() || command_safe_name(m.name)) continue;
        const std::string base = safe_version(m.name);
        std::string name = base;
        for (int i = 2; is_taken(name); ++i) {
            const std::string suffix = "_" + std::to_string(i);
            name = base.substr(0, std::min(base.size(), kMaxViewName - suffix.size())) + suffix;
        }
        // Views are patched in file order, and patch_attribute changes the
        // first view still carrying the old name, so duplicates work too.
        auto patched = patch_attribute(out, m.name, "name", name);
        if (!patched) continue;
        out = std::move(*patched);
        taken.push_back(name);
        if (renames) renames->push_back({m.name, name});
    }
    return out;
}

ParseResult load_file(const std::wstring& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return {std::nullopt, "cannot open file"};
    std::stringstream ss;
    ss << f.rdbuf();
    return parse(ss.str());
}

// --- Commands -------------------------------------------------------------

namespace {
std::string fmt(float v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%g", static_cast<double>(v));
    return buf;
}
} // namespace

std::string without_unit_ids(const std::string& text)
{
    static constexpr char kPrefix[] = "_nameless.";
    constexpr size_t kLen = sizeof(kPrefix) - 1;
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text.compare(i, kLen, kPrefix) == 0) {
            i += kLen;
            while (i < text.size() && (std::isxdigit(static_cast<unsigned char>(text[i])) || text[i] == '.')) ++i;
            continue;
        }
        out.push_back(text[i++]);
    }
    return out;
}

std::string format_value(const Monitor& m, const Attribute& a)
{
    switch (a.kind) {
    case Kind::number: return fmt(m.*(a.number));
    case Kind::flag: return m.*(a.flag) ? "true" : "false";
    case Kind::vec3: {
        const float* v = m.*(a.vec3);
        return fmt(v[0]) + " " + fmt(v[1]) + " " + fmt(v[2]);
    }
    }
    return {};
}

std::string set_command(const std::string& target, const Attribute& a, const Monitor& m)
{
    return "multimon set " + target + " " + a.name + " " + format_value(m, a);
}

std::string set_ui_command(const char* attribute, float value)
{
    return std::string("multimon set ui ") + attribute + " " + fmt(value);
}

// Verified in ATS 1.62.1.1 (4 x 90 panorama vs. the driver's left window): a
// positive heading_offset turns the view to the LEFT (counter-clockwise yaw).
// The views also join seamlessly all around (360 wraps).
const float kHeadingLeftSign = 1.0f;

float screen_width_cm(const Screens& s)
{
    if (!(s.diagonal_cm > 0) || !(s.aspect > 0)) return 0;
    return s.diagonal_cm * s.aspect / std::sqrt(s.aspect * s.aspect + 1.0f);
}

namespace {
constexpr float kDegPerRad = 57.29577951f;
}

namespace {
// `right_edge`: x is where a view ends, so a point on the seam between two
// screens belongs to the screen on its left (else to the one on its right).
float sight_angle_at(const Screens& s, float x, bool right_edge)
{
    const float w = screen_width_cm(s), d = s.distance_cm;
    const int n = std::max(1, s.across);
    if (!(w > 0) || !(d > 0)) return 0;
    const float pos = std::clamp(x, 0.0f, 1.0f) * n;
    const float seam = std::round(pos);
    int k = std::min(static_cast<int>(pos), n - 1); // the screen holding x
    if (std::fabs(pos - seam) < 1e-4f) k = std::clamp(static_cast<int>(seam) - (right_edge ? 1 : 0), 0, n - 1);
    const float along = (pos - k - 0.5f) * w;              // from that screen's center
    const float screen_step = 2 * std::atan(w / (2 * d)) + 2 * std::atan(std::max(0.0f, s.gap_cm) / (2 * d));
    return ((k - (n - 1) * 0.5f) * screen_step + std::atan(along / d)) * kDegPerRad;
}
} // namespace

float sight_angle(const Screens& s, float x) { return sight_angle_at(s, x, false); }

std::optional<Aim> aim(const Screens& s, float x0, float x1)
{
    if (!(screen_width_cm(s) > 0) || !(s.distance_cm > 0) || !(x1 > x0)) return std::nullopt;
    const float a0 = sight_angle_at(s, x0, false), a1 = sight_angle_at(s, x1, true);
    Aim out;
    out.fov = a1 - a0;
    // + to the right in sight; the game's heading turns left when positive.
    out.heading = -kHeadingLeftSign * (a0 + a1) * 0.5f;
    if (std::fabs(out.heading) < 1e-4f) out.heading = 0;
    if (!(out.fov > 0) || out.fov >= 179.0f) return std::nullopt;
    return out;
}

std::vector<Monitor> panorama_views(const Panorama& p)
{
    if (p.views < kPanoramaMinViews || p.views > kPanoramaMaxViews || !(p.total_deg >= 30 && p.total_deg <= 360)) return {};
    const float step = p.total_deg / p.views;
    if (step >= 179.0f) return {}; // a single view cannot see 179 degrees or more
    std::vector<Monitor> out;
    for (int i = 0; i < p.views; ++i) {
        Monitor m;
        m.name = "pano_" + std::to_string(i + 1);
        m.normalized_x = static_cast<float>(i) / p.views;
        m.normalized_width = 1.0f / p.views;
        m.normalized_y = 0;
        m.normalized_height = 1;
        // Centered: the middle of the screen looks straight ahead. Views on the
        // left of the screen look left.
        const float from_centre = (p.views - 1) * 0.5f - i; // > 0 for views left of center
        m.heading_offset = kHeadingLeftSign * from_centre * step;
        m.horizontal_fov_override = step;
        for (int k = 0; k < 3; ++k) m.camera_space_offset[k] = p.camera_offset[k];
        out.push_back(m);
    }
    return out;
}

std::vector<std::string> panorama_commands(const Panorama& p)
{
    const std::vector<Monitor> views = panorama_views(p);
    if (views.empty()) return {};
    auto attr = [](const char* name) -> const Attribute& {
        for (const Attribute& a : monitor_attributes())
            if (std::strcmp(a.name, name) == 0) return a;
        return monitor_attributes().front();
    };
    std::vector<std::string> cmds{"multimon init empty"};
    for (const Monitor& m : views)
        cmds.push_back("multimon add " + m.name + " " + fmt(m.normalized_x) + " " + fmt(m.normalized_y) + " " +
                       fmt(m.normalized_width) + " " + fmt(m.normalized_height));
    for (const Monitor& m : views) {
        cmds.push_back(set_command(m.name, attr("heading_offset"), m));
        cmds.push_back(set_command(m.name, attr("horizontal_fov_override"), m));
        if (m.camera_space_offset[0] != 0 || m.camera_space_offset[1] != 0 || m.camera_space_offset[2] != 0)
            cmds.push_back(set_command(m.name, attr("camera_space_offset"), m));
    }
    // The view nearest the center is the primary (base for relative FOV offsets).
    cmds.push_back("multimon make_primary " + views[views.size() / 2].name);
    return cmds;
}

namespace {
bool close(float a, float b)
{
    // The file keeps 6 decimals: relative for big numbers (degrees), absolute near 0.
    return std::fabs(a - b) <= 1e-4f * std::max(1.0f, std::max(std::fabs(a), std::fabs(b)));
}
} // namespace

bool same_layout(const Config& a, const Config& b)
{
    if (!close(a.normalized_ui_x, b.normalized_ui_x) || !close(a.normalized_ui_width, b.normalized_ui_width)) return false;
    if (a.monitors.size() != b.monitors.size()) return false;
    for (size_t i = 0; i < a.monitors.size(); ++i) {
        const Monitor &m = a.monitors[i], &n = b.monitors[i];
        for (const Attribute& at : monitor_attributes()) {
            if (at.kind == Kind::number && !close(m.*(at.number), n.*(at.number))) return false;
            if (at.kind == Kind::flag && m.*(at.flag) != n.*(at.flag)) return false;
            if (at.kind == Kind::vec3)
                for (int k = 0; k < 3; ++k)
                    if (!close((m.*(at.vec3))[k], (n.*(at.vec3))[k])) return false;
        }
    }
    return true;
}

std::string summary(const Config& c)
{
    static constexpr char kDot[] = " \xC2\xB7 ";
    const size_t n = c.monitors.size();
    std::string s = n == 1 ? std::string(T("1 view")) : i18n::format(T("%zu views"), n);
    const float x = c.normalized_ui_x, w = c.normalized_ui_width;
    if (std::fabs(x) < 0.005f && std::fabs(w - 1) < 0.005f) s += std::string(kDot) + T("HUD whole window");
    else if (std::fabs(x - 1.0f / 3) < 0.005f && std::fabs(w - 1.0f / 3) < 0.005f) s += std::string(kDot) + T("HUD center third");
    else {
        s += kDot + i18n::format(T("HUD %.0f-%.0f %%"), x * 100, (x + w) * 100);
    }
    bool all_hidden = n > 0;
    for (const Monitor& m : c.monitors) all_hidden = all_hidden && !m.render_interior;
    if (all_hidden) s += std::string(kDot) + T("cabin hidden");
    return s;
}

std::wstring config_dir(const char* game_id)
{
    const wchar_t* folder = nullptr;
    if (game_id && std::strcmp(game_id, "ats") == 0) folder = L"American Truck Simulator";
    else if (game_id && std::strcmp(game_id, "eut2") == 0) folder = L"Euro Truck Simulator 2";
    if (!folder) return {};
    // Tests (fake_game) point this to a temporary folder, so they never touch
    // the player's real Documents.
    wchar_t override_dir[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"SIGHTLINE_TEST_DOCUMENTS", override_dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::wstring(override_dir) + L"\\" + folder;
    PWSTR docs = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) return {};
    std::wstring dir = std::wstring(docs) + L"\\" + folder;
    CoTaskMemFree(docs);
    return dir;
}

} // namespace sl::multimon
