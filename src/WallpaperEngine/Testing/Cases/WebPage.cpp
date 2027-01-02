#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

#include "WallpaperEngine/WebBrowser/WebPage.h"

using namespace WallpaperEngine::WebBrowser;
using Info = WallpaperEngine::Media::MediaSource::MediaInfo;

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

TEST_CASE ("Languages have the names web pages know", "[WebPage]") {
    REQUIRE (WebPage::language ("en_US.UTF-8") == "en-us");
    REQUIRE (WebPage::language ("de") == "de-de");
    REQUIRE (WebPage::language ("zh_CN.UTF-8") == "zh-chs");
    REQUIRE (WebPage::language ("zh_TW") == "zh-cht");
    REQUIRE (WebPage::language ("C.UTF-8") == "en-us");
    REQUIRE (WebPage::language ("") == "en-us");
}

TEST_CASE ("Files are found without looking at upper and lower case", "[WebPage]") {
    const Folder folder;

    REQUIRE (WebPage::findIgnoringCase (folder.path, "images/lock.png") == "Images/Lock.PNG");
    REQUIRE (WebPage::findIgnoringCase (folder.path, "/Images/Lock.PNG") == "Images/Lock.PNG");
    REQUIRE_FALSE (WebPage::findIgnoringCase (folder.path, "images/other.png").has_value ());
    REQUIRE_FALSE (WebPage::findIgnoringCase (folder.path / "Images", "../INDEX.html").has_value ());
}

TEST_CASE ("Web pages only get their own files", "[WebPage]") {
    const Folder folder;
    const auto page = folder.path / "Images";
    const auto file = std::filesystem::canonical (page / "Lock.PNG");

    REQUIRE (WebPage::findFile (page, "/lock.png") == file);
    REQUIRE (WebPage::findFile (page, "//lock.png") == file);
    REQUIRE (WebPage::findFile (page / "", "lock.png") == file);
    REQUIRE_FALSE (WebPage::findFile (page, "/").has_value ());
    REQUIRE_FALSE (WebPage::findFile (folder.path, "Images").has_value ());
    REQUIRE_FALSE (WebPage::findFile (page, file).has_value ());

    // files of other folders
    std::filesystem::create_directory (folder.path / "Images2");
    std::ofstream (folder.path / "Images2/other.txt") << "other";
    std::filesystem::create_symlink (folder.path / "Images2/other.txt", page / "link.txt");
    std::filesystem::create_directory_symlink (folder.path / "Images2", page / "linked");
    REQUIRE_FALSE (WebPage::findFile (page, "/../Images2/other.txt").has_value ());
    REQUIRE_FALSE (WebPage::findFile (page, "/link.txt").has_value ());
    REQUIRE_FALSE (WebPage::findFile (page, "/linked/other.txt").has_value ());

    // the wallpaper's folder itself may be a link
    std::filesystem::create_directory_symlink (page, folder.path / "wallpaper");
    REQUIRE (WebPage::findFile (folder.path / "wallpaper", "/Lock.PNG") == file);
}

TEST_CASE ("Web pages only hear about the music that changed", "[WebPage]") {
    Info media { .playbackState = WallpaperEngine::Media::MediaSource::Playing,
		 .title = "Title",
		 .artist = "Artist",
		 .duration = 200e6,
		 .position = 1.2e6 };
    const auto all = WebPage::mediaEvents (media, std::nullopt);

    REQUIRE (all.size () == 3);
    REQUIRE (all["Properties"]["title"] == "Title");
    REQUIRE (all["Properties"]["albumArtist"] == "Artist");
    REQUIRE (all["Playback"]["state"] == 1);
    REQUIRE (all["Timeline"]["duration"] == 200);
    REQUIRE (all["Timeline"]["position"] == 1);

    const Info last = media;
    REQUIRE (WebPage::mediaEvents (media, last).empty ());
    media.position = 1.4e6;
    REQUIRE (WebPage::mediaEvents (media, last).empty ());
    media.position = 3e6;
    REQUIRE (WebPage::mediaEvents (media, last).size () == 1);
}

TEST_CASE ("Web pages get the picture and its colors", "[WebPage]") {
    const Folder folder;
    const auto none = WebPage::thumbnailEvent (std::nullopt);

    REQUIRE (none["thumbnail"] == "data:image/png;base64,");
    REQUIRE (none["primaryColor"] == "#000000");

    // three pixels of dark blue, one of white
    const auto path = folder.path / "a b.ppm";
    std::ofstream (path, std::ios::binary) << "P6 4 1 255\n"
					   << std::string ("\0\0\x40\0\0\x40\0\0\x40\xff\xff\xff", 12);
    const auto event = WebPage::thumbnailEvent ("file://" + (folder.path / "a%20b.ppm").string ());

    REQUIRE (event["primaryColor"] == "#000040");
    REQUIRE (event["secondaryColor"] == "#FFFFFF");
    REQUIRE (event["textColor"] == "#FFFFFF");
    REQUIRE (event["highContrastColor"] == "#FFFFFF");
    REQUIRE (event["thumbnail"].get<std::string> ().ends_with ("base64,UDYgNCAxIDI1NQoAAEAAAEAAAED///8="));
}

TEST_CASE ("Pages that haven't drawn anything are one color", "[WebPage]") {
    std::vector<unsigned int> pixels (64 * 32, 0xFFFFFFFF);
    REQUIRE (WebPage::isBlank (pixels.data (), 64, 32));
    pixels.back () = 0xFFFFFFFE;
    REQUIRE_FALSE (WebPage::isBlank (pixels.data (), 64, 32));
    pixels.back () = 0xFFFFFFFF;
    pixels.front () = 0;
    REQUIRE_FALSE (WebPage::isBlank (pixels.data (), 64, 32));
    // a color whose bytes differ is still one color
    std::ranges::fill (pixels, 0xFF102030);
    REQUIRE (WebPage::isBlank (pixels.data (), 64, 32));
    REQUIRE (WebPage::isBlank (pixels.data (), 0, 0));
}
