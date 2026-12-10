// Tests for copying Sightline 0.x's files into the TSPE folder (src/migrate.cpp).
// Build/run: tests\run_migrate_test.cmd

#include "migrate.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) { std::printf("FAIL %s\n", msg); ++g_fail; }          \
        else std::printf("ok   %s\n", msg);                                \
    } while (0)

static void write(const fs::path& p, const std::string& text)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static std::string read(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int main()
{
    using sl::migrate::copy_old_data;
    const fs::path root = fs::temp_directory_path() / "sightline_migrate_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path old_dir = root / ".sightline", new_dir = root / ".tspe" / "sightline";

    auto r = copy_old_data(old_dir, new_dir);
    CHECK(!r.ran && r.files == 0, "no old folder: nothing to do");

    // What Sightline 0.4 leaves behind.
    write(old_dir / "settings.ini", "hotkey=Alt+F10\n");
    write(old_dir / "profiles" / "three screens.sii", "three");
    write(old_dir / "profiles" / "panorama 360.sii", "pano");
    write(old_dir / "profiles" / "notes.txt", "not a layout");
    write(old_dir / "backups" / "original-multimon_config.sii", "original");
    write(old_dir / "backups" / "multimon_config-20261201-101010.sii", "copy");
    write(old_dir / "sightline.log", "old log");

    r = copy_old_data(old_dir, new_dir);
    CHECK(r.ran && r.files == 5 && r.failed == 0, "first run: settings, 2 layouts, 2 backups copied");
    CHECK(read(new_dir / "settings.ini") == "hotkey=Alt+F10\n", "settings.ini copied");
    CHECK(read(new_dir / "layouts" / "three screens.sii") == "three", "profiles\\ -> layouts\\");
    CHECK(read(new_dir / "layouts" / "panorama 360.sii") == "pano", "second layout");
    CHECK(!fs::exists(new_dir / "layouts" / "notes.txt") && !fs::exists(new_dir / "profiles"), "only .sii files, no profiles\\ folder");
    CHECK(read(new_dir / "backups" / "original-multimon_config.sii") == "original", "the original backup");
    CHECK(fs::exists(new_dir / "backups" / "multimon_config-20261201-101010.sii"), "a rotated backup");
    CHECK(!fs::exists(new_dir / "sightline.log"), "the old log stays behind");
    CHECK(read(old_dir / "profiles" / "three screens.sii") == "three" && fs::exists(old_dir / "settings.ini"),
          "the old folder is left as it was");

    // 1.0 has been used since: nothing is copied again or overwritten.
    write(new_dir / "settings.ini", "hotkey=Ctrl+Shift+M\n");
    write(old_dir / "profiles" / "new in 0.4.sii", "late");
    r = copy_old_data(old_dir, new_dir);
    CHECK(!r.ran && r.files == 0, "second run: nothing");
    CHECK(read(new_dir / "settings.ini") == "hotkey=Ctrl+Shift+M\n", "1.0's settings untouched");
    CHECK(!fs::exists(new_dir / "layouts" / "new in 0.4.sii"), "no late copies");

    // A first run that stopped halfway (no settings.ini yet in the new folder):
    // runs again, keeps what 1.0 already has.
    fs::remove(new_dir / "settings.ini", ec);
    write(new_dir / "layouts" / "three screens.sii", "edited in 1.0");
    r = copy_old_data(old_dir, new_dir);
    CHECK(r.ran && read(new_dir / "layouts" / "three screens.sii") == "edited in 1.0", "existing files are never overwritten");
    CHECK(read(new_dir / "layouts" / "new in 0.4.sii") == "late" && fs::exists(new_dir / "settings.ini"), "the missing ones are copied");

    fs::remove_all(root, ec);
    std::printf(g_fail ? "\n%d FAILED\n" : "\nPASS\n", g_fail);
    return g_fail ? 1 : 0;
}
