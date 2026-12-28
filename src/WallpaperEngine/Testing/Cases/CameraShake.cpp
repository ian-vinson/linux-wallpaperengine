#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <glm/geometric.hpp>

#include "WallpaperEngine/Maths.h"

using namespace WallpaperEngine;
using Catch::Approx;

TEST_CASE ("The camera shake goes from side to side and faster up and down", "[shake]") {
    const auto start = Maths::cameraShake (0.0f, 1.0f, 1.0f, true);

    REQUIRE (start.x == Approx (1.0f));
    REQUIRE (start.y == Approx (0.0f).margin (0.0001));
    REQUIRE (start.z == 0.0f);

    const auto later = Maths::cameraShake (2.0f, 1.0f, 1.0f, true);

    REQUIRE (later.x == Approx (std::cos (2.0f)));
    REQUIRE (later.y == Approx (std::sin (8.0f / 3.0f)));
}

TEST_CASE ("The camera shake goes at the square of the speed", "[shake]") {
    const auto fast = Maths::cameraShake (1.0f, 3.0f, 1.0f, true);
    const auto slow = Maths::cameraShake (9.0f, 1.0f, 1.0f, true);

    REQUIRE (fast.x == Approx (slow.x).margin (0.0001));
    REQUIRE (fast.y == Approx (slow.y).margin (0.0001));
}

TEST_CASE ("Roughness changes how far the camera shake goes, not where to", "[shake]") {
    const auto plain = Maths::cameraShake (0.8f, 1.0f, 1.0f, true);
    const float distance = glm::length (plain);

    for (const float roughness : { 0.12f, 0.5f, 1.5f, 2.0f }) {
	const auto rough = Maths::cameraShake (0.8f, 1.0f, roughness, true);

	REQUIRE (glm::length (rough) == Approx (std::pow (distance, std::pow (roughness, 3.0f))).epsilon (0.001));
	REQUIRE (glm::dot (glm::normalize (rough), glm::normalize (plain)) == Approx (1.0f));
    }

    // it's off up to here
    REQUIRE (Maths::cameraShake (0.8f, 1.0f, 0.0f, true) == plain);
    REQUIRE (Maths::cameraShake (0.8f, 1.0f, 0.1f, true) == plain);
}

TEST_CASE ("The camera shake survives the place where nothing moves", "[shake]") {
    // both curves cross the middle here
    const auto middle = Maths::cameraShake (1.5f * 3.14159265f, 1.0f, 0.5f, true);

    REQUIRE (std::isfinite (middle.x));
    REQUIRE (std::isfinite (middle.y));
}

TEST_CASE ("In 3D scenes the camera shake goes back and forth too", "[shake]") {
    const auto deep = Maths::cameraShake (1.0f, 1.0f, 2.0f, false);
    const float distance = std::sqrt (1.0f + std::pow (std::sin (4.0f / 3.0f), 2.0f));

    REQUIRE (deep.z == Approx (std::sin (1.0f) * std::pow (distance, 7.0f)));
}
