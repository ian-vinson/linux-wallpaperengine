#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Parsers/CreationParser.h"

using WallpaperEngine::Data::JSON::JSON;
using WallpaperEngine::Data::Parsers::CreationParser;
using WallpaperEngine::FileSystem::Adapters::VirtualAdapter;

namespace {
// 2x2 pixels in colour, in grey, and the grey one again, but it says that it has 60000x60000
constexpr unsigned char COLOUR[]
    = { 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44,
	0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x02, 0x00, 0x00, 0x00, 0xfd,
	0xd4, 0x9a, 0x73, 0x00, 0x00, 0x00, 0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x3c,
	0x91, 0x62, 0xc4, 0xc0, 0xc0, 0xc0, 0xc4, 0x00, 0x06, 0x00, 0x11, 0x28, 0x01, 0x62, 0xda,
	0x75, 0xca, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };
constexpr unsigned char GREY[]
    = { 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
	0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x00, 0x00, 0x00, 0x00, 0x57, 0xdd, 0x52, 0xf8, 0x00, 0x00, 0x00,
	0x0e, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x6c, 0x60, 0x60, 0x62, 0x60, 0x00, 0x00, 0x02, 0x92, 0x00,
	0x84, 0xf7, 0x7c, 0xa3, 0x58, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };
constexpr unsigned char HUGE_GREY[]
    = { 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
	0xea, 0x60, 0x00, 0x00, 0xea, 0x60, 0x08, 0x00, 0x00, 0x00, 0x00, 0xa5, 0xb9, 0x2a, 0x9e, 0x00, 0x00, 0x00,
	0x0e, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x6c, 0x60, 0x60, 0x62, 0x60, 0x00, 0x00, 0x02, 0x92, 0x00,
	0x84, 0xf7, 0x7c, 0xa3, 0x58, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };

template <std::size_t N> std::string bytes (const unsigned char (&data)[N]) {
    return { reinterpret_cast<const char*> (data), N };
}

struct Folder {
    std::filesystem::path path
	= std::filesystem::temp_directory_path () / ("creation-" + std::to_string (getpid ()) + "-test");

    Folder () {
	std::filesystem::remove_all (path);
	std::filesystem::create_directories (path);
	this->write ("a.png", bytes (COLOUR));
	this->write ("m.png", bytes (GREY));
    }
    ~Folder () { std::filesystem::remove_all (path); }

    void write (const std::string& name, const std::string& data) const {
	std::ofstream (path / name, std::ios::binary) << data;
    }
};

JSON example () {
    return JSON::parse (R"({
	"mural-format": 2, "id": "x", "name": "Lake", "type": "scene", "size": [200, 100], "background": "#ff8000",
	"layers": [{
	    "id": "a", "name": "Lake", "kind": "picture", "file": "a.png", "x": 100, "y": 25, "width": 200, "height": 50,
	    "effects": [{ "name": "Water", "kind": "waves", "mask": "m.png", "strength": 40, "speed": 60, "waves": 3,
			  "direction": 90 }]
	}]
    })");
}
} // namespace

TEST_CASE ("Wallpapers made with Mural become scenes", "[creations]") {
    const Folder folder;
    folder.write ("mural.json", example ().dump ());
    REQUIRE (CreationParser::isCreation (folder.path));

    VirtualAdapter files;
    CreationParser::load (folder.path, files);

    const auto scene = JSON::parse (files.files.at ("scene.json"));
    REQUIRE (scene["objects"].size () == 1);
    REQUIRE (scene["general"]["clearcolor"].get<std::string> ().starts_with ("1.0"));
    // y is counted from the top in the file and from the bottom in scenes
    REQUIRE (scene["objects"][0]["origin"].get<std::string> ().starts_with ("100.000000 75.0"));
    REQUIRE (files.files.contains ("shaders/mural/waves.frag"));
    REQUIRE (files.files.at ("materials/" + files.files.at (CreationParser::maskFile (0, 0)) + ".tex")
		 .ends_with ("\x80\x80\x80\x80"));

    const auto project = JSON::parse (files.files.at ("project.json"));
    REQUIRE (project["general"]["properties"]["mural-0-0-direction"]["value"] == 90.0);

    // with a project.json it's another kind of wallpaper
    folder.write ("project.json", "{}");
    REQUIRE_FALSE (CreationParser::isCreation (folder.path));
}

TEST_CASE ("Every effect of Mural has its own settings", "[creations]") {
    const Folder folder;
    const std::map<std::string, JSON> settings = {
	{ "sway", { { "strength", 40 }, { "speed", 60 }, { "waves", 3 }, { "direction", 90 } } },
	{ "waves", { { "strength", 40 }, { "speed", 60 }, { "waves", 3 }, { "direction", 90 } } },
	{ "glow", { { "strength", 40 }, { "speed", 60 }, { "pulse", 0 }, { "spread", 9 }, { "colour", "#ff8000" } } },
	{ "colour",
	  { { "brightness", 100 },
	    { "contrast", 90 },
	    { "saturation", 0 },
	    { "hue", -180 },
	    { "tint", 5 },
	    { "colour", "#0000ff" } } },
	{ "breathe", { { "strength", 40 }, { "speed", 60 }, { "direction", 90 } } },
	{ "flow", { { "speed", 60 }, { "direction", 90 }, { "distance", 10 } } },
    };
    REQUIRE (settings.size () == CreationParser::EFFECTS.size ());

    for (const std::string kind : CreationParser::EFFECTS) {
	INFO (kind);
	auto data = example ();
	auto& effect = data["layers"][0]["effects"][0];
	effect = settings.at (kind);
	effect.update ({ { "name", "x" }, { "kind", kind }, { "mask", "m.png" } });
	folder.write ("mural.json", data.dump ());

	VirtualAdapter files;
	CreationParser::load (folder.path, files);
	REQUIRE (files.files.contains ("shaders/mural/" + kind + ".frag"));

	const auto properties = JSON::parse (files.files.at ("project.json"))["general"]["properties"];
	REQUIRE (properties.size () == settings.at (kind).size ());

	if (kind == "glow") {
	    REQUIRE (properties["mural-0-0-colour"]["type"] == "color");
	    REQUIRE (properties["mural-0-0-colour"]["value"].get<std::string> ().starts_with ("1.0"));
	}

	// each of them is needed, and no other
	for (const auto& [name, value] : settings.at (kind).items ()) {
	    for (const JSON& bad : { JSON (), JSON ("x"), JSON (true), JSON (1e9), JSON ("#12345g"), JSON ("#1234567") }) {
		auto wrong = data;
		wrong["layers"][0]["effects"][0][name] = bad;
		folder.write ("mural.json", wrong.dump ());
		VirtualAdapter unused;
		REQUIRE_THROWS_AS (CreationParser::load (folder.path, unused), std::runtime_error);
	    }

	    data["layers"][0]["effects"][0].erase (name);
	    folder.write ("mural.json", data.dump ());
	    VirtualAdapter unused;
	    REQUIRE_THROWS_AS (CreationParser::load (folder.path, unused), std::runtime_error);
	    data["layers"][0]["effects"][0][name] = value;
	}

	data["layers"][0]["effects"][0]["sparkle"] = 1;
	folder.write ("mural.json", data.dump ());
	VirtualAdapter unused;
	REQUIRE_THROWS_AS (CreationParser::load (folder.path, unused), std::runtime_error);
    }
}

TEST_CASE ("Mistakes in wallpapers made with Mural are refused", "[creations]") {
    const Folder folder;
    const auto refused = [&folder] (const std::string& text) {
	folder.write ("mural.json", text);
	VirtualAdapter files;
	REQUIRE_THROWS_AS (CreationParser::load (folder.path, files), std::runtime_error);
    };
    const std::vector<std::function<void (JSON&)>> mistakes = {
	[] (JSON& d) { d["mural-format"] = 1; },
	[] (JSON& d) { d["mural-format"] = "2"; },
	[] (JSON& d) { d["type"] = "web"; },
	[] (JSON& d) { d.erase ("size"); },
	[] (JSON& d) { d["size"] = { 200, 1000000 }; },
	[] (JSON& d) { d["size"] = { 200.5, 100 }; },
	[] (JSON& d) { d["background"] = "0 0 0"; },
	[] (JSON& d) { d["layers"] = JSON::array (); },
	[] (JSON& d) { d["layers"] = JSON::object (); },
	[] (JSON& d) { d["layers"] = std::vector<JSON> (33, d["layers"][0]); },
	[] (JSON& d) { d["layers"][0]["script"] = "alert()"; },
	[] (JSON& d) { d["layers"][0]["kind"] = "web"; },
	[] (JSON& d) { d["layers"][0]["visible"] = "yes"; },
	[] (JSON& d) { d["layers"][0]["x"] = "1"; },
	[] (JSON& d) { d["layers"][0]["width"] = 0; },
	[] (JSON& d) { d["layers"][0]["file"] = "../a.png"; },
	[] (JSON& d) { d["layers"][0]["file"] = "/etc/passwd"; },
	[] (JSON& d) { d["layers"][0]["file"] = "mural.json"; },
	[] (JSON& d) { d["layers"][0]["file"] = "missing.png"; },
	[] (JSON& d) { d["layers"][0]["file"] = std::string ("a.png\0.jpg", 10); },
	[] (JSON& d) { d["layers"][0]["file"] = "link.png"; },
	[] (JSON& d) { d["layers"][0]["effects"] = std::vector<JSON> (9, d["layers"][0]["effects"][0]); },
	[] (JSON& d) { d["layers"][0]["effects"][0]["shader"] = "x"; },
	[] (JSON& d) { d["layers"][0]["effects"][0]["kind"] = "../sway"; },
	[] (JSON& d) { d["layers"][0]["effects"][0]["speed"] = 1000; },
	[] (JSON& d) { d["layers"][0]["effects"][0]["speed"] = true; },
	[] (JSON& d) { d["layers"][0]["effects"][0].erase ("waves"); },
	// it has to be grey
	[] (JSON& d) { d["layers"][0]["effects"][0]["mask"] = "a.png"; },
	[] (JSON& d) { d["layers"][0]["effects"][0]["mask"] = "huge.png"; },
	[] (JSON& d) { d["layers"][0]["effects"][0]["mask"] = "half.png"; },
    };

    std::filesystem::create_symlink (folder.path / "a.png", folder.path / "link.png");
    folder.write ("huge.png", bytes (HUGE_GREY));
    folder.write ("half.png", bytes (GREY).substr (0, 40));
    refused ("");
    refused ("[]");
    refused ("{");
    refused (std::string (100000, '['));
    refused (std::string (300 * 1024, ' ') + example ().dump ());

    for (std::size_t index = 0; index < mistakes.size (); index++) {
	INFO ("mistake " << index);
	auto data = example ();
	mistakes[index](data);
	refused (data.dump ());
    }

    folder.write ("mural.json", example ().dump ());
    VirtualAdapter files;
    REQUIRE_NOTHROW (CreationParser::load (folder.path, files));
}
