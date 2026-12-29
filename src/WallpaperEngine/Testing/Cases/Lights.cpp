#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include "WallpaperEngine/Render/Lights.h"

using namespace WallpaperEngine::Render;
using WallpaperEngine::Data::Model::LightType;
using Catch::Approx;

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
