#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/vec4.hpp>
#include <nlohmann/json.hpp>

#include "WallpaperEngine/Render/DisplaySettings.h"

using namespace WallpaperEngine::Render;
using Catch::Approx;
using Scaling = WallpaperState::TextureUVsScaling;

namespace {
/** A 4:3 wallpaper on a 16:9 screen */
WallpaperState shown (const nlohmann::json& json, const bool vflip = true) {
    const auto display = DisplaySettings::parse (json);
    WallpaperState state (display.scaling.value_or (Scaling::DefaultUVs), 0);

    state.setPlacement (display.placement);
    state.updateState (glm::ivec4 { 0, 0, 1600, 900 }, vflip, 800, 600);

    return state;
}
} // namespace

TEST_CASE ("Display settings that aren't given change nothing", "[display]") {
    WallpaperState plain (Scaling::DefaultUVs, 0);

    plain.updateState (glm::ivec4 { 0, 0, 1600, 900 }, true, 800, 600);

    const auto expected = plain.getTextureUVs ();
    const auto actual = shown (nlohmann::json::object ()).getTextureUVs ();

    REQUIRE (actual.ustart == expected.ustart);
    REQUIRE (actual.uend == expected.uend);
    REQUIRE (actual.vstart == expected.vstart);
    REQUIRE (actual.vend == expected.vend);
}

TEST_CASE ("Moving a wallpaper that fills the screen never leaves a gap", "[display]") {
    for (const bool vflip : { true, false }) {
	for (const int zoom : { 100, 101, 137, 400 }) {
	    for (int position = 0; position <= 100; position += 5) {
		const auto state
		    = shown ({ { "scaling", "fill" }, { "zoom", zoom }, { "x", position }, { "y", position } }, vflip);

		for (const double corner : { 0.0, 1.0 }) {
		    const auto place = state.toWallpaper ({ corner, corner });

		    REQUIRE (place.x >= -1e-6);
		    REQUIRE (place.x <= 1.0 + 1e-6);
		    REQUIRE (place.y >= -1e-6);
		    REQUIRE (place.y <= 1.0 + 1e-6);
		}
	    }
	}
    }
}

TEST_CASE ("Positions put the edges of wallpaper and screen together", "[display]") {
    for (const bool vflip : { true, false }) {
	const auto topLeft = shown ({ { "scaling", "stretch" }, { "zoom", 200 }, { "x", 0 }, { "y", 0 } }, vflip);

	REQUIRE (topLeft.toWallpaper ({ 0.0, 0.0 }).x == Approx (0.0));
	REQUIRE (topLeft.toWallpaper ({ 0.0, 0.0 }).y == Approx (0.0));
	REQUIRE (topLeft.toWallpaper ({ 1.0, 1.0 }).x == Approx (0.5));
	REQUIRE (topLeft.toWallpaper ({ 1.0, 1.0 }).y == Approx (0.5));

	// smaller than the screen
	const auto right = shown ({ { "scaling", "stretch" }, { "zoom", 50 }, { "x", 100 } }, vflip);

	REQUIRE (right.toWallpaper ({ 1.0, 0.5 }).x == Approx (1.0));
	REQUIRE (right.toWallpaper ({ 0.0, 0.5 }).x == Approx (-1.0));
    }
}

TEST_CASE ("Flipping mirrors the wallpaper and the pointer", "[display]") {
    const auto state = shown ({ { "scaling", "stretch" }, { "flip-x", true }, { "flip-y", true } });

    REQUIRE (state.toWallpaper ({ 0.25, 0.1 }).x == Approx (0.75));
    REQUIRE (state.toWallpaper ({ 0.25, 0.1 }).y == Approx (0.9));
}

TEST_CASE ("A flipped wallpaper stays where it is", "[display]") {
    for (const bool vflip : { true, false }) {
	// a quarter of the screen in its top left corner
	const auto state = shown (
	    { { "scaling", "stretch" },
	      { "zoom", 50 },
	      { "x", 0 },
	      { "y", 0 },
	      { "flip-x", true },
	      { "flip-y", true } },
	    vflip
	);

	REQUIRE (state.toWallpaper ({ 0.0, 0.0 }).x == Approx (1.0));
	REQUIRE (state.toWallpaper ({ 0.0, 0.0 }).y == Approx (1.0));
	REQUIRE (state.toWallpaper ({ 0.5, 0.5 }).x == Approx (0.0));
	REQUIRE (state.toWallpaper ({ 0.5, 0.5 }).y == Approx (0.0));
    }
}

TEST_CASE ("The original size doesn't scale", "[display]") {
    const auto state = shown ({ { "scaling", "original" } });

    // 800 of 1600 pixels, in the middle
    REQUIRE (state.toWallpaper ({ 0.25, 0.0 }).x == Approx (0.0));
    REQUIRE (state.toWallpaper ({ 0.75, 0.0 }).x == Approx (1.0));
}

TEST_CASE ("Hue turns colours and leaves grey alone", "[display]") {
    DisplaySettings display;

    for (const float hue : { -90.0f, 0.0f, 45.0f, 180.0f, 360.0f }) {
	display.hue = hue;
	const auto grey = display.hueMatrix () * glm::vec3 (0.5f);

	REQUIRE (grey.r == Approx (0.5f).margin (1e-4));
	REQUIRE (grey.g == Approx (0.5f).margin (1e-4));
	REQUIRE (grey.b == Approx (0.5f).margin (1e-4));
    }

    display.hue = 120.0f;
    const auto red = display.hueMatrix () * glm::vec3 (1.0f, 0.0f, 0.0f);

    REQUIRE (red.g > red.r);
    REQUIRE (red.g > red.b);
}

TEST_CASE ("Display settings are checked", "[display]") {
    REQUIRE (DisplaySettings::parse ({ { "zoom", 99999 } }).placement.zoom == Approx (10.0f));
    REQUIRE (DisplaySettings::parse ({ { "speed", -5 } }).speed > 0.0f);
    REQUIRE (DisplaySettings::parse ({ { "volume", 40 }, { "muted", true } }).volume == 0.0f);
    REQUIRE (DisplaySettings::parse ({ { "border", "#ff8000" } }).borderColour->g == Approx (128.0f / 255.0f));
    REQUIRE (DisplaySettings::parse (nlohmann::json::object ()).parallax);
    REQUIRE_FALSE (DisplaySettings::parse ({ { "parallax", false } }).parallax);
    REQUIRE_THROWS (DisplaySettings::parse ({ { "parallax", "no" } }));
    REQUIRE (DisplaySettings::parse (nlohmann::json::object ()).mouse);
    REQUIRE_FALSE (DisplaySettings::parse ({ { "mouse", false } }).mouse);
    REQUIRE_THROWS (DisplaySettings::parse ({ { "mouse", 0.5 } }));
    REQUIRE_THROWS (DisplaySettings::parse ({ { "zoom", "big" } }));
    REQUIRE_THROWS (DisplaySettings::parse ({ { "border", "red" } }));
    REQUIRE_THROWS (DisplaySettings::parse ({ { "scaling", "sideways" } }));
    REQUIRE_THROWS (DisplaySettings::parse (nlohmann::json::array ()));
}
