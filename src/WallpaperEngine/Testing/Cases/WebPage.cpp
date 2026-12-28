#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

#include "WallpaperEngine/WebBrowser/WebPage.h"

using namespace WallpaperEngine::WebBrowser;

namespace {
struct Folder {
    std::filesystem::path path = std::filesystem::temp_directory_path () / "mural-webpage-test";
    Folder () {
	std::filesystem::remove_all (path);
	std::filesystem::create_directories (path / "Images");
	std::ofstream (path / "Images" / "Lock.PNG") << "x";
	std::ofstream (path / "index.html") << "x";
    }
    ~Folder () { std::filesystem::remove_all (path); }
};
}

TEST_CASE ("Paths in options of web pages are encoded", "[WebPage]") {
    REQUIRE (WebPage::encodePath ("/home/me/a b#1%.png") == "/home/me/a%20b%231%25.png");
    REQUIRE (WebPage::encodePath ("ü") == "%C3%BC");
    REQUIRE (WebPage::encodePath ("").empty ());
}

TEST_CASE ("Files are found without looking at upper and lower case", "[WebPage]") {
    const Folder folder;

    REQUIRE (WebPage::findIgnoringCase (folder.path, "images/lock.png") == "Images/Lock.PNG");
    REQUIRE (WebPage::findIgnoringCase (folder.path, "/Images/Lock.PNG") == "Images/Lock.PNG");
    REQUIRE_FALSE (WebPage::findIgnoringCase (folder.path, "images/other.png").has_value ());
    REQUIRE_FALSE (WebPage::findIgnoringCase (folder.path / "Images", "../INDEX.html").has_value ());
}
