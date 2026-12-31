#include "WebStorage.h"

#include <cstdlib>
#include <unistd.h>

#include "WallpaperEngine/Logging/Log.h"

namespace WallpaperEngine::WebBrowser::WebStorage {
namespace {
    constexpr const char* PARTS[] = { "Local Storage", "IndexedDB" };
    constexpr std::uintmax_t MAX_SIZE = 256 * 1024 * 1024;

    std::uintmax_t sizeOf (const std::filesystem::path& folder) {
	std::uintmax_t size = 0;

	for (const auto& entry : std::filesystem::recursive_directory_iterator (folder)) {
	    size += entry.is_regular_file () ? entry.file_size () : 0;
	}

	return size;
    }
} // namespace

std::filesystem::path folder (const std::string& id) {
    // it becomes the name of a folder. Negative ones are only counted, so the next time it could be another wallpaper
    if (id.empty () || id.starts_with ('-') || id == "." || id == ".." || id.find ('/') != std::string::npos) {
	return {};
    }

    const char* data = std::getenv ("XDG_DATA_HOME");
    const char* home = std::getenv ("HOME");

    if (data != nullptr && *data == '/') {
	return std::filesystem::path (data) / "linux-wallpaperengine" / "web" / id;
    }

    return home == nullptr || *home == '\0'
	? std::filesystem::path ()
	: std::filesystem::path (home) / ".local" / "share" / "linux-wallpaperengine" / "web" / id;
}

void copy (const std::filesystem::path& from, const std::filesystem::path& to) {
    if (from.empty () || to.empty ()) {
	return;
    }

    // written next to it first, so it's never there by half
    const std::filesystem::path unfinished = to.string () + ".new" + std::to_string (getpid ());

    try {
	bool found = false;

	for (const auto* part : PARTS) {
	    if (!std::filesystem::is_directory (from / part)) {
		continue;
	    }
	    if (sizeOf (from / part) > MAX_SIZE) {
		sLog.error ("The page's data is too big to be kept: ", (from / part).string ());
		continue;
	    }
	    std::filesystem::create_directories (unfinished);
	    std::filesystem::copy (from / part, unfinished / part, std::filesystem::copy_options::recursive);
	    found = true;
	}

	if (found) {
	    std::filesystem::permissions (unfinished, std::filesystem::perms::owner_all);
	    std::filesystem::remove_all (to);
	    std::filesystem::rename (unfinished, to);
	}
    } catch (const std::filesystem::filesystem_error& e) {
	std::error_code ignored;
	std::filesystem::remove_all (unfinished, ignored);
	sLog.error ("Cannot copy the page's data: ", e.what ());
    }
}
} // namespace WallpaperEngine::WebBrowser::WebStorage
