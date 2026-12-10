// Tests for the layout, backup and settings files (src/store.cpp).
// Works in a temporary folder; never touches the game's folders.
// Build/run: tests\run_store_test.cmd

#include "store.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

static int g_fail = 0;
#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) { std::printf("FAIL %s\n", msg); ++g_fail; }          \
        else std::printf("ok   %s\n", msg);                                \
    } while (0)

int main()
{
    using namespace sl::store;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "sightline_store_test";
    std::error_code ec;
    fs::remove_all(dir, ec);

    // names
    CHECK(valid_name("Triple 3x60") && valid_name("street-view_360"), "valid names");
    CHECK(!valid_name("") && !valid_name("   ") && !valid_name("a/b") && !valid_name("..\\x") && !valid_name("a:b"),
          "path characters and empty names refused");
    CHECK(!valid_name(" lead") && !valid_name("trail "), "leading/trailing spaces refused");
    CHECK(!valid_name(std::string(41, 'a')), "too long refused");

    // save / list / load
    std::string err;
    CHECK(list(dir).empty(), "no folder -> no layouts");
    CHECK(save(dir, "single", "A\r\nB", false, &err), "save new layout");
    CHECK(save(dir, "Street view", "360", false, &err), "save second layout");
    CHECK(!save(dir, "single", "other", false, &err), "no silent overwrite");
    CHECK(save(dir, "single", "A2", true, &err), "overwrite when asked");
    auto names = list(dir);
    CHECK(names.size() == 2 && names[0] == "single" && names[1] == "Street view", "sorted ignoring case");
    auto bytes = load(dir, "single");
    CHECK(bytes && *bytes == "A2", "load returns the exact bytes");
    CHECK(!load(dir, "missing"), "missing layout -> nothing");
    CHECK(!fs::exists(file_for(dir, "single").string() + ".tmp"), "no temporary file left");

    // rename
    CHECK(!rename(dir, "single", "Street view", &err), "rename onto another layout refused");
    CHECK(!rename(dir, "missing", "x", &err) && !rename(dir, "single", "a/b", &err), "missing or invalid -> refused");
    CHECK(rename(dir, "single", "One screen", &err) && load(dir, "One screen") == std::optional<std::string>("A2") &&
              !load(dir, "single"),
          "renamed, same bytes");
    CHECK(rename(dir, "One screen", "one screen", &err) && list(dir)[0] == "one screen", "capitals only");
    CHECK(rename(dir, "one screen", "single", &err), "renamed back");

    // backup dates for people
    {
        std::tm now{};
        now.tm_year = 2026 - 1900;
        now.tm_mon = 2; // 1 March 2026, 09:00: yesterday is in February
        now.tm_mday = 1;
        now.tm_hour = 9;
        auto when = [&](const char* name) { return backup_when(name, now); };
        CHECK(when("multimon_config-20260301-003520.sii") == "Today, 00:35", "today");
        CHECK(when("multimon_config-20260228-211000.sii") == "Yesterday, 21:10", "yesterday across a month end");
        CHECK(when("multimon_config-20260107-115700.sii") == "7 Jan, 11:57", "this year");
        CHECK(when("multimon_config-20251231-235959.sii") == "31 Dec 2025, 23:59", "another year shows it");
        CHECK(when("original-multimon_config.sii").empty() && when("multimon_config-2026x301-003520.sii").empty(),
              "no date in the name -> empty");
    }

    // recycle bin (real shell call, on a temp file)
    CHECK(remove_to_recycle_bin(dir, "Street view", &err), "moved to the Recycle Bin");
    CHECK(list(dir).size() == 1, "gone from the list");
    CHECK(!remove_to_recycle_bin(dir, "Street view", &err), "second removal fails cleanly");

    // backups: newest first, only `keep` remain; the original is never rotated out
    {
        fs::create_directories(dir / "backups");
        std::ofstream(dir / "backups" / "original-multimon_config.sii") << "orig";
    }
    for (int i = 1; i <= 5; ++i) {
        char stamp[32];
        std::snprintf(stamp, sizeof(stamp), "20261107-12000%d", i);
        add_backup(dir, "v" + std::to_string(i), 3, stamp);
    }
    auto b = backups(dir);
    CHECK(b.size() == 3, "keeps the newest 3");
    CHECK(!b.empty() && b[0].filename() == "multimon_config-20261107-120005.sii", "newest first");
    CHECK(add_backup(dir, "now", 3), "backup with the current time");
    CHECK(fs::exists(dir / "backups" / "original-multimon_config.sii"), "original backup survives the rotation");

    // settings
    Settings s{{"show_views", "1"}, {"screens_across", "3"}};
    const fs::path ini = dir / "settings.ini";
    CHECK(write_settings(ini, s), "write settings");
    auto r = read_settings(ini);
    CHECK(r.size() == 2 && r["screens_across"] == "3" && r["show_views"] == "1", "settings round trip");
    CHECK(read_settings(dir / "nope.ini").empty(), "missing settings -> defaults");
    {
        std::ofstream(ini) << "# comment\r\n  hotkey = Alt+F10  \r\n; other\r\nbroken line\r\n";
    }
    r = read_settings(ini);
    CHECK(r.size() == 1 && r["hotkey"] == "Alt+F10", "hand-edited: spaces, CRLF, comments");
    CHECK(write_settings(ini, s, "# help line\n# second"), "write with a comment header");
    r = read_settings(ini);
    CHECK(r.size() == 2, "comment header is not read as a setting");

    fs::remove_all(dir, ec);
    std::printf(g_fail ? "\n%d FAILED\n" : "\nPASS\n", g_fail);
    return g_fail ? 1 : 0;
}
