#include "store.h"

#include "i18n.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <sstream>

namespace sl::store {
namespace {

constexpr char kBackupPrefix[] = "multimon_config-";

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::optional<std::string> read_file(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool write_file(const fs::path& p, const std::string& bytes)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    // Write a temporary file and move it over the target: a crash halfway
    // never leaves a half-written layout.
    fs::path tmp = p;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << bytes;
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) fs::remove(tmp, ec);
    return !ec;
}

std::string now_stamp()
{
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
    return buf;
}

} // namespace

bool valid_name(const std::string& name)
{
    if (name.empty() || name.size() > 40) return false;
    bool has_visible = false;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_') has_visible = true;
        else if (c != ' ') return false;
    }
    // Windows drops trailing spaces from file names: refuse them to avoid two names for one file.
    return has_visible && name.front() != ' ' && name.back() != ' ';
}

fs::path file_for(const fs::path& dir, const std::string& name)
{
    return dir / "layouts" / fs::path(name + ".sii") /* names are ASCII (valid_name) */;
}

std::vector<std::string> list(const fs::path& dir)
{
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir / "layouts", ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file() || it->path().extension() != L".sii") continue;
        const std::string name = it->path().stem().string();
        if (valid_name(name)) out.push_back(name);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return out;
}

bool save(const fs::path& dir, const std::string& name, const std::string& bytes, bool overwrite, std::string* error)
{
    if (!valid_name(name)) { if (error) *error = "invalid name"; return false; }
    const fs::path p = file_for(dir, name);
    if (!overwrite && fs::exists(p)) { if (error) *error = "a layout with this name exists"; return false; }
    if (!write_file(p, bytes)) { if (error) *error = "could not write " + p.string(); return false; }
    return true;
}

std::optional<std::string> load(const fs::path& dir, const std::string& name)
{
    if (!valid_name(name)) return std::nullopt;
    return read_file(file_for(dir, name));
}

bool rename(const fs::path& dir, const std::string& from, const std::string& to, std::string* error)
{
    if (!valid_name(from) || !valid_name(to)) { if (error) *error = "invalid name"; return false; }
    const fs::path a = file_for(dir, from), b = file_for(dir, to);
    if (!fs::exists(a)) { if (error) *error = "no such layout"; return false; }
    // Windows names ignore capitals: "Triple" and "triple" are the same file.
    if (lower(from) != lower(to) && fs::exists(b)) { if (error) *error = "a layout with this name exists"; return false; }
    std::error_code ec;
    fs::rename(a, b, ec);
    if (ec) { if (error) *error = ec.message(); return false; }
    return true;
}

bool remove_to_recycle_bin(const fs::path& dir, const std::string& name, std::string* error)
{
    const fs::path p = file_for(dir, name);
    if (!valid_name(name) || !fs::exists(p)) { if (error) *error = "no such layout"; return false; }
    return recycle(p, error);
}

bool recycle(const fs::path& p, std::string* error)
{
    if (!fs::exists(p)) { if (error) *error = "no such file"; return false; }
    std::wstring from = fs::absolute(p).wstring();
    from.push_back(L'\0'); // the API takes a double-null-terminated list
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    const int r = SHFileOperationW(&op);
    if (r != 0 || op.fAnyOperationsAborted || fs::exists(p)) {
        if (error) *error = "could not move it to the Recycle Bin (code " + std::to_string(r) + ")";
        return false;
    }
    return true;
}

std::vector<fs::path> backups(const fs::path& dir)
{
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir / "backups", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = it->path().filename().string();
        if (it->is_regular_file() && n.rfind(kBackupPrefix, 0) == 0 && it->path().extension() == L".sii")
            out.push_back(it->path());
    }
    // The stamp sorts by time: newest first.
    std::sort(out.begin(), out.end(), [](const fs::path& a, const fs::path& b) { return a.filename() > b.filename(); });
    return out;
}

std::string backup_when(const fs::path& file, const std::tm& now)
{
    // multimon_config-20261107-115700.sii
    const std::string s = file.stem().string();
    const auto dash = s.find('-');
    const std::string d = dash == std::string::npos ? std::string() : s.substr(dash + 1);
    if (d.size() != 15 || d[8] != '-' ||
        !std::all_of(d.begin(), d.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == '-'; }))
        return {};
    std::tm t{};
    t.tm_year = std::stoi(d.substr(0, 4)) - 1900;
    t.tm_mon = std::stoi(d.substr(4, 2)) - 1;
    t.tm_mday = std::stoi(d.substr(6, 2));
    t.tm_hour = 12; // noon on both days: whole days apart, whatever the clock change
    t.tm_isdst = -1;
    std::tm today = now;
    today.tm_hour = 12;
    today.tm_min = today.tm_sec = 0;
    today.tm_isdst = -1;
    const double days = std::difftime(std::mktime(&today), std::mktime(&t)) / 86400.0;
    const std::string time = d.substr(9, 2) + ":" + d.substr(11, 2);
    if (days > -0.5 && days < 0.5) return i18n::format(T("Today, %s"), time.c_str());
    if (days > 0.5 && days < 1.5) return i18n::format(T("Yesterday, %s"), time.c_str());
    static const char* const kMonths[] = {TN("Jan"), TN("Feb"), TN("Mar"), TN("Apr"), TN("May"), TN("Jun"),
                                          TN("Jul"), TN("Aug"), TN("Sep"), TN("Oct"), TN("Nov"), TN("Dec")};
    if (t.tm_mon < 0 || t.tm_mon > 11) return {};
    // "7 Nov, 09:30"; another year: "7 Nov 2025, 09:30". The order is the translation's.
    const std::string day = std::to_string(t.tm_mday), year = d.substr(0, 4);
    if (t.tm_year != now.tm_year)
        return i18n::format(T("%s %s %s, %s"), day.c_str(), T(kMonths[t.tm_mon]), year.c_str(), time.c_str());
    return i18n::format(T("%s %s, %s"), day.c_str(), T(kMonths[t.tm_mon]), time.c_str());
}

bool add_backup(const fs::path& dir, const std::string& bytes, int keep, const std::string& stamp)
{
    const fs::path p = dir / "backups" / (std::string(kBackupPrefix) + (stamp.empty() ? now_stamp() : stamp) + ".sii");
    if (!write_file(p, bytes)) return false;
    std::vector<fs::path> all = backups(dir);
    std::error_code ec;
    for (size_t i = static_cast<size_t>(std::max(keep, 1)); i < all.size(); ++i) fs::remove(all[i], ec);
    return true;
}

Settings read_settings(const fs::path& file)
{
    Settings s;
    std::ifstream f(file);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        // Hand-edited files may have spaces around '=' ("hotkey = Alt+F10").
        auto trim = [](const std::string& v) {
            const auto a = v.find_first_not_of(" \t");
            const auto b = v.find_last_not_of(" \t");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        };
        const std::string key = trim(line.substr(0, eq));
        if (!key.empty()) s[key] = trim(line.substr(eq + 1));
    }
    return s;
}

bool write_settings(const fs::path& file, const Settings& s, const std::string& comment)
{
    std::string text = comment.empty() ? "# Sightline settings (written by the plugin)\n" : comment;
    if (text.back() != '\n') text += '\n';
    for (const auto& [k, v] : s) text += k + "=" + v + "\n";
    return write_file(file, text);
}

} // namespace sl::store
