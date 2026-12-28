#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Parsers/DynamicValueParser.h"

using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Data::JSON::JSON;
using WallpaperEngine::Data::Parsers::DynamicValueParser;

namespace {
AnimationTimeline timeline (const char* mode, const bool wrap) {
    const auto key = [] (const float frame, const float value) {
	return JSON { { "frame", frame }, { "value", value } };
    };
    const JSON data = { { "c0", JSON::array ({ key (0.0f, 0.2f), key (30.0f, 0.8f) }) },
			{ "options",
			  { { "fps", 30.0f },
			    { "length", 60.0f },
			    { "mode", mode },
			    { "name", "fade" },
			    { "startpaused", true },
			    { "wraploop", wrap } } } };
    return DynamicValueParser::parseAnimation (data, glm::vec4 (0.0f));
}
}

TEST_CASE ("The options of timelines are read") {
    const auto result = timeline ("loop", true);

    CHECK (result.mode == AnimationMode::Loop);
    CHECK (result.name == "fade");
    CHECK (result.startPaused);
    CHECK (result.wrapLoop);
    CHECK (result.durationSeconds () == Catch::Approx (2.0));
}

// the numbers are from a recording of the real program
TEST_CASE ("Timelines hold their last key or glide back to the first") {
    CHECK (timeline ("loop", false).evaluate (1.53).x == Catch::Approx (0.8f));
    CHECK (timeline ("loop", true).evaluate (1.53).x == Catch::Approx (0.483f).margin (0.002));
    CHECK (timeline ("loop", true).evaluate (0.5).x == Catch::Approx (0.5f));
    CHECK (timeline ("single", true).evaluate (2.0).x == Catch::Approx (0.2f));
    CHECK (timeline ("single", false).evaluate (9.0).x == Catch::Approx (0.8f));
}

TEST_CASE ("Mirrored timelines go back the way they came") {
    const auto result = timeline ("mirror", false);

    CHECK (result.frameAt (1.93) == Catch::Approx (57.9));
    CHECK (result.frameAt (2.13) == Catch::Approx (56.1));
    CHECK (result.evaluate (3.33).x == Catch::Approx (0.603f).margin (0.002));
}
