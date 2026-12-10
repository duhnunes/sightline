#pragma once

// Sightline 0.x kept its files in Documents\<game>\.sightline\. From 1.0 they
// live in TSPE's folder for the plugin, Documents\<game>\.tspe\sightline\, and
// "profiles" are called "layouts" (the game and TSPE use "profile" for the
// player profile). The first time 1.0 runs, the old files are COPIED over;
// the old folder stays as it was, as a backup.
// Pure file work: tested offline in tests/migrate_test.cpp.

#include <filesystem>

namespace sl::migrate {

struct Result {
    bool ran = false;  // there was something to copy and nothing in the new folder yet
    int files = 0;     // files copied
    int failed = 0;    // files that could not be copied
};

// old_dir: ...\.sightline   new_dir: ...\.tspe\sightline
// Copies settings.ini, backups\*.sii and profiles\*.sii (into layouts\).
// Runs only when old_dir exists and new_dir has no settings.ini yet, so it
// never overwrites anything made with 1.0. Logs nothing: the caller does.
Result copy_old_data(const std::filesystem::path& old_dir, const std::filesystem::path& new_dir);

} // namespace sl::migrate
