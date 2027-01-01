#include "BrowserFolder.h"

#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <system_error>
#include <thread>
#include <unistd.h>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::WebBrowser;

namespace {
constexpr const char* PREFIX = "run-";

/** Helpers of the browser must not keep the lock, so they don't get it */
int openFolder (const std::filesystem::path& path) {
    return open (path.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
}

/** Holds the lock of the folder with all the others, so nobody removes one that isn't locked yet. @return -1 if it
 * isn't ours */
int lockParent () {
    const int folder = openFolder (BrowserFolder::parent ());
    struct stat info {};

    if (folder < 0) {
	return -1;
    }

    // everybody can write next to it, so somebody else could have made it
    if (fstat (folder, &info) != 0 || info.st_uid != getuid () || (info.st_mode & 077) != 0
	|| flock (folder, LOCK_EX) != 0) {
	close (folder);
	return -1;
    }

    return folder;
}
} // namespace

std::filesystem::path BrowserFolder::parent () {
    // the browser gets another place for temporary files later, this one stays
    static const auto path
	= std::filesystem::temp_directory_path () / ("linux-wallpaperengine-" + std::to_string (getuid ()));
    return path;
}

BrowserFolder::BrowserFolder () {
    mkdir (parent ().c_str (), 0700);
    const int all = lockParent ();

    if (all < 0) {
	sLog.error ("Cannot use ", parent ().string (), ", the browser's files go next to it");
    }

    std::string name = all < 0 ? parent ().string () + "-XXXXXX" : (parent () / PREFIX).string () + "XXXXXX";

    if (mkdtemp (name.data ()) != nullptr) {
	this->m_path = name;
	this->m_lock = openFolder (this->m_path);

	if (this->m_lock >= 0) {
	    flock (this->m_lock, LOCK_EX | LOCK_NB);
	}
    }
    if (all >= 0) {
	close (all);
    }
    if (this->m_path.empty ()) {
	sLog.exception ("Cannot create a folder for the browser in ", parent ().string ());
    }
}

BrowserFolder::~BrowserFolder () {
    std::error_code error;

    // processes that are still ending can write their last file in the meantime
    for (int i = 0; i < 10; i++) {
	std::filesystem::remove_all (this->m_path, error);
	std::this_thread::sleep_for (std::chrono::milliseconds (i * 5));

	if (!error && !std::filesystem::exists (this->m_path)) {
	    break;
	}
    }

    if (error) {
	sLog.error ("Cannot remove the browser's folder ", this->m_path.string (), ": ", error.message ());
    }
    if (this->m_lock >= 0) {
	close (this->m_lock);
    }
}

void BrowserFolder::removeAbandoned () {
    const int all = lockParent ();

    if (all < 0) {
	return;
    }

    std::error_code error;

    for (auto it = std::filesystem::directory_iterator (parent (), error);
	 !error && it != std::filesystem::directory_iterator (); it.increment (error)) {
	if (!it->path ().filename ().string ().starts_with (PREFIX)) {
	    continue;
	}

	// the system gives the lock back when an engine ends, however that happens
	if (const int folder = openFolder (it->path ()); folder >= 0) {
	    if (flock (folder, LOCK_EX | LOCK_NB) == 0) {
		std::error_code ignored;
		std::filesystem::remove_all (it->path (), ignored);
	    }
	    close (folder);
	}
    }

    close (all);
}
