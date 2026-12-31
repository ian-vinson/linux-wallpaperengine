#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include "WallpaperEngine/Render/Lights.h"
#include "WallpaperEngine/Render/Shadows.h"

using namespace WallpaperEngine::Render;
using Catch::Approx;
using WallpaperEngine::Data::Model::LightType;

namespace {
LightState light (const LightType type) {
    return {
	.type = type,
	.world = glm::translate (glm::mat4 (1.0f), glm::vec3 (640.0f, 360.0f, 100.0f)),
	.color = glm::vec3 (2.0f, 1.0f, 0.5f),
	.radius = 500.0f,
	.exponent = 2.0f,
	.innerCone = 20.0f,
	.outerCone = 40.0f,
	.controlPoint = glm::vec3 (200.0f, 0.0f, 0.0f),
    };
}

float cone (const Lights& lights, const float degrees) {
    const float x = (glm::cos (glm::radians (degrees)) - lights.data[3].y) / (lights.data[3].x - lights.data[3].y);
    const float t = glm::clamp (x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
}

// all numbers here were read off the real program with scenes of our own
TEST_CASE ("Lights are handed to shaders like in Wallpaper Engine") {
    Lights lights;

    SECTION ("point lights") {
	lights.add (light (LightType::Point));
	REQUIRE (lights.count == 1);
	REQUIRE (glm::vec3 (lights.data[0]) == glm::vec3 (640.0f, 360.0f, 100.0f));
	REQUIRE (lights.data[1] == glm::vec4 (2.0f, 1.0f, 0.5f, 500.0f));
	REQUIRE (lights.data[2].w == 2.0f);
	REQUIRE (lights.legacyCount == 0);
    }

    SECTION ("spot lights fade between their two cones") {
	lights.add (light (LightType::Spot));
	REQUIRE (cone (lights, 20.0f) == Approx (1.0f));
	REQUIRE (cone (lights, 25.0f) == Approx (230.0f / 255.0f).margin (0.01f));
	REQUIRE (cone (lights, 30.0f) == Approx (156.0f / 255.0f).margin (0.01f));
	REQUIRE (cone (lights, 35.0f) == Approx (57.0f / 255.0f).margin (0.01f));
	REQUIRE (cone (lights, 40.0f) == Approx (0.0f).margin (0.001f));
    }

    SECTION ("spot lights with an inner cone that is larger end at the outer one") {
	auto spot = light (LightType::Spot);
	std::swap (spot.innerCone, spot.outerCone);
	lights.add (spot);
	REQUIRE (cone (lights, 15.0f) == Approx (1.0f));
	REQUIRE (cone (lights, 20.5f) == Approx (0.0f));
    }

    SECTION ("tubes end where everything they belong to puts the other end") {
	auto tube = light (LightType::Tube);
	tube.world = glm::scale (tube.world, glm::vec3 (2.0f));
	lights.add (tube);
	REQUIRE (lights.data[3].x == Approx (1040.0f));
	REQUIRE (lights.data[3].y == Approx (360.0f));
    }

    SECTION ("directional lights shine along x, and get stronger with their scale") {
	auto directional = light (LightType::Directional);
	directional.world = glm::rotate (directional.world, 0.6f, glm::vec3 (0.0f, 0.0f, 1.0f));
	directional.world = glm::rotate (directional.world, 0.5f, glm::vec3 (0.0f, 1.0f, 0.0f));
	directional.world = glm::scale (directional.world, glm::vec3 (2.0f, 3.0f, 4.0f));
	lights.directionalPlaces = 1;
	lights.add (directional);
	REQUIRE (lights.data[2].x == Approx (1.449f).margin (0.01f));
	REQUIRE (lights.data[2].y == Approx (0.991f).margin (0.01f));
	REQUIRE (lights.data[2].z == Approx (-0.959f).margin (0.01f));
    }

    SECTION ("scenes limit how many directional lights there are") {
	lights.add (light (LightType::Directional));
	REQUIRE (lights.count == 0);

	lights.directionalPlaces = 2;
	lights.directionalShadowPlaces = 1;
	lights.add (light (LightType::Directional));
	lights.add (light (LightType::Directional));
	REQUIRE (lights.count == 1);
	auto shadow = light (LightType::Directional);
	shadow.castShadow = true;
	lights.add (shadow);
	REQUIRE (lights.count == 2);

	// the shader has to know which shadows are whose
	REQUIRE (lights.data[3].x == 0.0f);
	REQUIRE (lights.data[7].x == 1.0f);
	REQUIRE (lights.shadowCasters.size () == 1);

	lights.clear ();
	lights.add (shadow);
	lights.add (shadow);
	lights.add (shadow);
	REQUIRE (lights.count == 2);
    }

    SECTION ("there is a limit for all of them") {
	for (int i = 0; i < Lights::Max + 5; i++) {
	    lights.add (light (LightType::Point));
	}
	REQUIRE (lights.count == Lights::Max);
    }

    SECTION ("lights of the old kind only reach shaders of that time") {
	for (int i = 0; i < 5; i++) {
	    auto old = light (LightType::Legacy);
	    old.world[3].x = 100.0f * static_cast<float> (i);
	    old.color = glm::vec3 (static_cast<float> (i + 1), 0.5f, 0.25f);
	    lights.add (old);
	}
	REQUIRE (lights.count == 0);
	// the fifth takes the place of the first
	REQUIRE (lights.legacyPositions[0].x == 400.0f);
	REQUIRE (lights.legacyPositions[1].x == 100.0f);
	REQUIRE (glm::vec3 (lights.legacyColors[0]) == glm::vec3 (5.0f, 0.5f, 0.25f) * 250000.0f);
	REQUIRE (lights.legacyColors[0].w == 4.0f * 250000.0f);
	REQUIRE (lights.legacyColors[1].w == 0.5f * 250000.0f);
	REQUIRE (lights.legacyColors[2].w == 0.25f * 250000.0f);
    }
}

TEST_CASE ("Shadows are drawn where Wallpaper Engine draws them") {
    LightState sun = {
	.type = LightType::Directional,
	.world = glm::rotate (glm::mat4 (1.0f), 1.2f, glm::vec3 (0.0f, 1.0f, 0.0f)),
	.castShadow = true,
	.cascadeDistances = glm::vec3 (5.0f, 15.0f, 50.0f),
    };
    const glm::mat4 view = glm::lookAt (glm::vec3 (0.0f, 0.0f, 7.72f), glm::vec3 (0.0f), glm::vec3 (0.0f, 1.0f, 0.0f));
    const auto near = [] (const glm::vec3& is, const float x, const float y, const float z) {
	REQUIRE (is.x == Approx (x).margin (0.0015f));
	REQUIRE (is.y == Approx (y).margin (0.0015f));
	REQUIRE (is.z == Approx (z).margin (0.0005f));
    };

    SECTION ("three squares, each farther along what the camera sees") {
	const auto squares = Shadows::project (sun, view);
	near (squares[0][3], -0.7546f, 0.0f, 0.3803f);
	near (squares[0][0], 0.3722f, 0.0f, -0.0060f);
	near (squares[0][1], 0.0f, 0.3993f, 0.0f);
	near (squares[0][2], 0.1447f, 0.0f, 0.0155f);
	near (squares[1][3], -0.0098f, 0.0f, 0.3803f);
	near (squares[1][0], 0.1241f, 0.0f, -0.0060f);
	near (squares[2][3], 0.2496f, 0.0f, 0.4042f);
	near (squares[2][2], 0.0145f, 0.0f, 0.0124f);
    }

    SECTION ("turned in every direction, and the squares only move by whole points") {
	sun.world = glm::rotate (glm::mat4 (1.0f), -1.9f, glm::vec3 (0.0f, 0.0f, 1.0f));
	sun.world = glm::rotate (sun.world, 0.5f, glm::vec3 (0.0f, 1.0f, 0.0f));
	sun.world = glm::rotate (sun.world, 0.4f, glm::vec3 (1.0f, 0.0f, 0.0f));
	const auto from = [&sun] (const glm::vec3& eye) {
	    const glm::vec3 center = eye - glm::vec3 (3.0f, 3.0f, 8.0f);
	    return Shadows::project (sun, glm::lookAt (eye, center, glm::vec3 (0.0f, 1.0f, 0.0f)));
	};
	const auto before = from (glm::vec3 (3.0f, 4.0f, 8.0f));
	near (before[1][0], -0.0681f, 0.1080f, 0.0047f);
	near (before[1][2], 0.1076f, 0.0455f, 0.0080f);
	near (before[1][3], -0.0526f, -0.0215f, 0.3668f);
	near (before[2][3], 0.2964f, 0.2808f, 0.3934f);

	const auto after = from (glm::vec3 (3.013f, 4.02f, 8.0f));
	near (after[1][3], -0.0507f, -0.0215f, 0.3664f);
	near (after[2][3], 0.2964f, 0.2808f, 0.3931f);
    }
}
