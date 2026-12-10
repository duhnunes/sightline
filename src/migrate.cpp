#include "migrate.h"

namespace sl::migrate {

namespace fs = std::filesystem;

namespace {

void copy_one(const fs::path& from, const fs::path& to, Result& r)
{
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    if (fs::copy_file(from, to, fs::copy_options::skip_existing, ec) && !ec) ++r.files;
    else if (ec) ++r.failed;
}

void copy_folder(const fs::path& from, const fs::path& to, Result& r)
{
    std::error_code ec;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".sii") continue;
        copy_one(it->path(), to / it->path().filename(), r);
    }
}

} // namespace

Result copy_old_data(const fs::path& old_dir, const fs::path& new_dir)
{
    Result r;
    std::error_code ec;
    if (!fs::is_directory(old_dir, ec) || fs::exists(new_dir / "settings.ini", ec)) return r;
    r.ran = true;
    copy_folder(old_dir / "profiles", new_dir / "layouts", r);
    copy_folder(old_dir / "backups", new_dir / "backups", r);
    // Last: its presence is what says "already copied".
    if (fs::exists(old_dir / "settings.ini", ec)) copy_one(old_dir / "settings.ini", new_dir / "settings.ini", r);
    return r;
}

} // namespace sl::migrate
