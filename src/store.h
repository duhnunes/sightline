#pragma once

// Sightline's own folder: named layouts, automatic backups and settings.
//
//   <Documents>/<game>/.sightline/
//       layouts/<name>.sii   a complete multimon_config.sii (the game's format,
//                             so a layout can be shared as a plain file)
//       backups/multimon_config-YYYYMMDD-HHMMSS.sii   the file before each Save
//       backups/original-multimon_config.sii          before Sightline was first opened
//       settings.ini          Sightline preferences (key=value)
//
// Never the user's personal folders: everything lives under ".sightline"
// (the dot sorts it first in Explorer; on Windows it does NOT hide the folder).
// Pure file operations (no game): tested offline in tests/store_test.cpp.

#include <ctime>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sl::store {

namespace fs = std::filesystem;

// Letters, digits, space, '-' and '_' (1..40 chars, not only spaces): safe as a
// file name on Windows and readable in the UI.
bool valid_name(const std::string& name);

// Layout names (without .sii), sorted case-insensitively.
std::vector<std::string> list(const fs::path& dir);

fs::path file_for(const fs::path& dir, const std::string& name);

// Writes the layout. Fails if it exists and `overwrite` is false.
bool save(const fs::path& dir, const std::string& name, const std::string& bytes, bool overwrite, std::string* error);

std::optional<std::string> load(const fs::path& dir, const std::string& name);

// Renames the layout's file. Fails if `to` is taken by another layout (a
// change of capitals only, "Triple" -> "triple", is allowed).
bool rename(const fs::path& dir, const std::string& from, const std::string& to, std::string* error);

// Moves the layout to the Recycle Bin (undoable). Falls back to nothing if
// that fails: a layout is never deleted for good.
bool remove_to_recycle_bin(const fs::path& dir, const std::string& name, std::string* error);

// Any file to the Recycle Bin (the user can still get it back).
bool recycle(const fs::path& file, std::string* error);

// --- Backups ----------------------------------------------------------------

// Copies `bytes` to backups\multimon_config-<stamp>.sii and keeps only the
// newest `keep` backups. `stamp` is YYYYMMDD-HHMMSS (now when empty).
bool add_backup(const fs::path& dir, const std::string& bytes, int keep, const std::string& stamp = {});
// Newest first.
std::vector<fs::path> backups(const fs::path& dir);

// When a backup was made, for people: "Today, 11:57", "Yesterday, 11:57",
// "7 Nov, 11:57", or "7 Nov 2025, 11:57" in another year. `file` is a backup
// (multimon_config-YYYYMMDD-HHMMSS.sii), `now` the local time. Empty when the
// name holds no date.
std::string backup_when(const fs::path& file, const std::tm& now);

// --- Settings ---------------------------------------------------------------

using Settings = std::map<std::string, std::string>;
Settings read_settings(const fs::path& file);
// `comment` (lines starting with "#") goes at the top of the file.
bool write_settings(const fs::path& file, const Settings& s, const std::string& comment = {});

} // namespace sl::store
