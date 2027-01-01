#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sys/wait.h>
#include <unistd.h>

#include "WallpaperEngine/WebBrowser/BrowserFolder.h"

using WallpaperEngine::WebBrowser::BrowserFolder;

TEST_CASE ("Only the browser folders of engines that are gone are removed", "[BrowserFolder]") {
    const auto other = BrowserFolder::parent () / "not-ours-test";
    int pipes[2];
    REQUIRE (pipe (pipes) == 0);

    // an engine that crashes
    const pid_t child = fork ();
    if (child == 0) {
	const BrowserFolder folder;
	std::ofstream (folder.path () / "file") << "x";
	const std::string path = folder.path ().string ();
	_exit (write (pipes[1], path.c_str (), path.size ()) == static_cast<ssize_t> (path.size ()) ? 0 : 1);
    }
    int status = 1;
    REQUIRE (waitpid (child, &status, 0) == child);
    REQUIRE (status == 0);
    char buffer[4096];
    const auto length = read (pipes[0], buffer, sizeof (buffer));
    REQUIRE (length > 0);
    const std::filesystem::path crashed (std::string (buffer, length));
    REQUIRE (std::filesystem::exists (crashed / "file"));

    std::filesystem::path used;
    {
	const BrowserFolder running;
	used = running.path ();
	std::filesystem::create_directories (other);

	BrowserFolder::removeAbandoned ();
	REQUIRE_FALSE (std::filesystem::exists (crashed));
	REQUIRE (std::filesystem::exists (used));
	REQUIRE (std::filesystem::exists (other));
    }
    REQUIRE_FALSE (std::filesystem::exists (used));
    std::filesystem::remove (other);
    close (pipes[0]);
    close (pipes[1]);
}
