#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

#include "WallpaperEngine/Data/Parsers/ProjectParser.h"
#include "WallpaperEngine/WebBrowser/WebStorage.h"

using namespace WallpaperEngine::WebBrowser;

TEST_CASE ("Only the data of the page is kept", "[WebStorage]") {
    const auto root = std::filesystem::temp_directory_path () / "mural-webstorage-test";
    std::filesystem::remove_all (root);
    std::filesystem::create_directories (root / "from" / "Local Storage" / "leveldb");
    std::filesystem::create_directories (root / "to" / "IndexedDB");
    std::ofstream (root / "from" / "Local Storage" / "leveldb" / "1.log") << "new";
    std::ofstream (root / "from" / "Cookies") << "x";

    WebStorage::copy (root / "from", root / "to");
    REQUIRE (std::filesystem::exists (root / "to" / "Local Storage" / "leveldb" / "1.log"));
    REQUIRE_FALSE (std::filesystem::exists (root / "to" / "IndexedDB"));
    REQUIRE_FALSE (std::filesystem::exists (root / "to" / "Cookies"));

    // nothing to copy: what's there stays
    WebStorage::copy (root / "nothing", root / "to");
    REQUIRE (std::filesystem::exists (root / "to" / "Local Storage" / "leveldb" / "1.log"));
    std::filesystem::remove_all (root);
}

TEST_CASE ("The data of a wallpaper has a safe place", "[WebStorage]") {
    REQUIRE (WebStorage::folder ("123").filename () == "123");
    REQUIRE (WebStorage::folder ("..").empty ());
    REQUIRE (WebStorage::folder ("a/b").empty ());
    REQUIRE (WebStorage::folder ("-1").empty ());
    REQUIRE (WebStorage::folder ("").empty ());
}

TEST_CASE ("Wallpapers without an id get one that stays", "[WebStorage]") {
    using WallpaperEngine::Data::Parsers::ProjectParser;

    REQUIRE (ProjectParser::idFromFolder ("/workshop/content/431960/2856406172") == "2856406172");
    REQUIRE (ProjectParser::idFromFolder ("/home/me/a") == ProjectParser::idFromFolder ("/home/me/a"));
    REQUIRE (ProjectParser::idFromFolder ("/home/me/a") != ProjectParser::idFromFolder ("/home/me/b"));
    REQUIRE (ProjectParser::idFromFolder ("/home/me/a").starts_with ("local"));
}
