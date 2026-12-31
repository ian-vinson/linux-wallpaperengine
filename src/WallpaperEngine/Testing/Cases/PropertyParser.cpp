#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <string>

#include "WallpaperEngine/Data/Builders/ColorBuilder.h"
#include "WallpaperEngine/Data/Builders/VectorBuilder.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Parsers/DynamicValueParser.h"
#include "WallpaperEngine/Data/Parsers/PropertyParser.h"
#include "WallpaperEngine/Data/Parsers/UserSettingParser.h"

using WallpaperEngine::Data::Builders::ColorBuilder;
using WallpaperEngine::Data::JSON::JSON;
using WallpaperEngine::Data::Model::DynamicValue;
using WallpaperEngine::Data::Parsers::PropertyParser;

TEST_CASE ("Bool properties without a value default to false") {
    const JSON propertyData = {
	{ "type", "bool" },
	{ "text", "Enabled" },
    };

    const auto property = PropertyParser::parse (propertyData, "enabled");

    REQUIRE (property != nullptr);
    CHECK (property->getType () == DynamicValue::Boolean);
    CHECK_FALSE (property->getBool ());
}

TEST_CASE ("Directory properties are parsed as file-like properties") {
    const JSON propertyData = {
	{ "type", "directory" },
	{ "text", "Folder" },
    };

    const auto property = PropertyParser::parse (propertyData, "folder");

    REQUIRE (property != nullptr);
    CHECK (property->dump ().find ("folder - file") != std::string::npos);
}

TEST_CASE ("Hex colors parse in every CSS length") {
    const auto rgba = [] (const std::string& value) {
	const auto c = ColorBuilder::parse (value);
	return std::array<int, 4> { static_cast<int> (c.r * 255.0f + 0.5f), static_cast<int> (c.g * 255.0f + 0.5f),
				    static_cast<int> (c.b * 255.0f + 0.5f), static_cast<int> (c.a * 255.0f + 0.5f) };
    };

    CHECK (rgba ("#f00") == std::array<int, 4> { 255, 0, 0, 255 });
    CHECK (rgba ("#f008") == std::array<int, 4> { 255, 0, 0, 136 });
    // six digits used to be read as GGBBAA with red 0
    CHECK (rgba ("#ff8000") == std::array<int, 4> { 255, 128, 0, 255 });
    // eight digits with red above 7f used to overflow std::stoi
    CHECK (rgba ("#ff000080") == std::array<int, 4> { 255, 0, 0, 128 });
    CHECK (rgba ("#11223344") == std::array<int, 4> { 17, 34, 51, 68 });
}

TEST_CASE ("Malformed hex colors throw") {
    CHECK_THROWS (ColorBuilder::parse ("#12345"));
    CHECK_THROWS (ColorBuilder::parse ("#gg0000"));
    CHECK_THROWS (ColorBuilder::parse ("#ff00zz"));
}

TEST_CASE ("Particle colors are converted from bytes, other colors are left alone") {
    // values from a stock light shaft: used unconverted they drew every particle solid white
    const auto shaft = ColorBuilder::parse ("208 196 150");
    const auto color = ColorBuilder::fromBytes (glm::vec3 (shaft.r, shaft.g, shaft.b));
    CHECK (std::abs (color.r - 0.8157f) < 0.001f);
    CHECK (std::abs (color.b - 0.5882f) < 0.001f);

    CHECK (ColorBuilder::parse ("1 1 1").r == 1.0f);
}

TEST_CASE ("Web pages get options with the type the author used") {
    const auto web = [] (const JSON& data) { return PropertyParser::parse (data, "option")->toWeb (); };

    CHECK (web ({ { "type", "bool" }, { "text", "" }, { "value", true } }) == JSON (true));
    CHECK (
	web ({ { "type", "slider" }, { "text", "" }, { "min", 0 }, { "max", 1 }, { "step", 0.1 }, { "value", 0.3 } })
	== JSON (0.3)
    );
    CHECK (web ({ { "type", "color" }, { "text", "" }, { "value", "1 0.5 0" } }) == JSON ("1 0.5 0"));

    const JSON numbers = JSON::parse (
	R"({"type":"combo","text":"","value":2,"options":[{"label":"a","value":1},{"label":"b","value":2}]})"
    );
    const JSON texts = JSON::parse (
	R"({"type":"combo","text":"","value":"2","options":[{"label":"a","value":"1"},{"label":"b","value":"2"}]})"
    );

    CHECK (web (numbers) == JSON (2));
    CHECK (web (texts) == JSON ("2"));
}

TEST_CASE ("Vectors are separated by spaces, commas or both") {
    using WallpaperEngine::Data::Builders::VectorBuilder;

    for (const auto* text : { "0.25 0.5 1", "0.25,0.5,1", "0.25, 0.5, 1" }) {
	CHECK (VectorBuilder::parse<glm::vec3> (text) == glm::vec3 (0.25f, 0.5f, 1.0f));
    }
    CHECK_THROWS (VectorBuilder::parse<glm::vec3> ("0.25,0.5"));
}

TEST_CASE ("Texts that look like a vector can still be read as they were written") {
    using WallpaperEngine::Data::Parsers::DynamicValueParser;

    const auto value
	= DynamicValueParser::parse (JSON ("0.5, 1, 1"), WallpaperEngine::Data::Model::Properties {}, false);

    CHECK (value->getVec3 () == glm::vec3 (0.5f, 1.0f, 1.0f));
    CHECK (value->getSourceText () == "0.5, 1, 1");
    CHECK_FALSE (
	DynamicValueParser::parse (JSON (5), WallpaperEngine::Data::Model::Properties {}, false)
	    ->getSourceText ()
	    .has_value ()
    );
}

namespace {
const WallpaperEngine::Data::Model::Properties& options () {
    static const auto result = [] {
	WallpaperEngine::Data::Model::Properties properties;
	const auto add = [&] (const std::string& name, const char* type, const JSON& value) {
	    properties.emplace (
		name, PropertyParser::parse ({ { "type", type }, { "text", name }, { "value", value } }, name)
	    );
	};
	add ("half", "slider", 0.5);
	add ("minus", "slider", -0.22);
	add ("on", "bool", true);
	add ("off", "bool", false);
	add ("color", "color", "0.5 0.25 1");
	add ("text", "textinput", "2 0.5 1");
	return properties;
    }();
    return result;
}

auto setting (const JSON& user, const JSON& value, const bool anyType = false) {
    return std::move (
	WallpaperEngine::Data::Parsers::UserSettingParser::parse (
	    { { "user", user }, { "value", value } }, options (), false, anyType
	)
	    ->value
    );
}
} // namespace

TEST_CASE ("Options only change settings they fit to") {
    // on or off
    CHECK (setting ("minus", true)->getBool ());
    CHECK_FALSE (setting ("half", false)->getBool ());
    CHECK_FALSE (setting ("text", false)->getBool ());
    CHECK_FALSE (setting ("off", true)->getBool ());
    // numbers
    CHECK (setting ("half", 0.8)->getFloat () == 0.5f);
    CHECK (setting ("off", 0.8)->getFloat () == 0.8f);
    CHECK (setting ("color", 0.8)->getFloat () == 0.8f);
    CHECK (setting ("text", 0.8)->getFloat () == 0.8f);
    // vectors
    CHECK (setting ("half", "1 2 3")->getVec3 () == glm::vec3 (0.5f));
    CHECK (setting ("off", "1 2")->getVec2 () == glm::vec2 (1.0f, 2.0f));
    CHECK (setting ("color", "1 2")->getVec2 () == glm::vec2 (0.5f, 0.25f));
    CHECK (setting ("text", "1 2 3")->getVec3 () == glm::vec3 (2.0f, 0.5f, 1.0f));
    // scripts get them all
    CHECK (setting ("minus", true, true)->getFloat () == -0.22f);
}

TEST_CASE ("Conditions compare the text of an option") {
    const auto when = [] (const char* name, const char* condition) {
	return setting ({ { "name", name }, { "condition", condition } }, true)->getBool ();
    };

    CHECK (when ("half", "0.5"));
    CHECK_FALSE (when ("half", "1"));
    CHECK (when ("on", "true"));
    CHECK_FALSE (when ("on", "1"));
    CHECK_FALSE (when ("off", "true"));
    CHECK (when ("text", "2 0.5 1"));
}
