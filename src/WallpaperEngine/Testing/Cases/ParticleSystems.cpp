#include <catch2/catch_test_macros.hpp>
#include <random>

#include "WallpaperEngine/Maths.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;

namespace {
/** How many particles appear within that time, at 64 steps a second so that the sums are exact */
uint32_t emitted (EmissionTimer& timer, const float seconds, const float countFactor = 1.0f) {
    std::mt19937 rng (1);
    uint32_t amount = 0;

    for (int i = 0; i < static_cast<int> (seconds * 64.0f); i++) {
	amount += timer.advance (rng, 1.0f / 64.0f, countFactor);
    }

    return amount;
}
} // namespace

TEST_CASE ("The first particle takes as long as every other one", "[particles]") {
    EmissionTimer timer (ParticleEmitter { .rate = 2.0f });

    REQUIRE (emitted (timer, 0.25f) == 0);
    REQUIRE (emitted (timer, 0.25f) == 1);
    REQUIRE (emitted (timer, 5.0f) == 10);
}

TEST_CASE ("After a burst the next particles wait until it would have been their turn", "[particles]") {
    EmissionTimer timer (ParticleEmitter { .instantaneous = 5, .rate = 1.0f });

    REQUIRE (emitted (timer, 5.5f) == 5);
    REQUIRE (emitted (timer, 0.5f) == 1);
}

TEST_CASE ("The count of a layer changes the rate, but not a burst", "[particles]") {
    EmissionTimer burst (ParticleEmitter { .instantaneous = 5, .rate = 0.0f });
    EmissionTimer steady (ParticleEmitter { .rate = 2.0f });

    REQUIRE (emitted (burst, 2.0f, 3.0f) == 5);
    REQUIRE (emitted (steady, 2.0f, 3.0f) == 12);
}

TEST_CASE ("Emitters wait for their delay and stop after their duration", "[particles]") {
    EmissionTimer timer (ParticleEmitter { .instantaneous = 3, .rate = 0.0f, .delay = 1.0f, .duration = 1.0f });

    REQUIRE (emitted (timer, 0.9f) == 0);
    REQUIRE (emitted (timer, 0.2f) == 3);

    EmissionTimer steady (ParticleEmitter { .rate = 8.0f, .duration = 1.0f });

    REQUIRE (emitted (steady, 10.0f) < 9);
}

TEST_CASE ("Color changes turn with the color of the layer", "[particles]") {
    const auto close = [] (const glm::vec3& a, const glm::vec3& b) { return glm::length (a - b) < 0.02f; };
    const glm::vec3 white (1.0f), sky (0.6f, 0.8f, 1.0f);

    // measured in the running program
    REQUIRE (close (Maths::recolor ({ 1.0f, 0.0f, 0.0f }, white, sky), { 0.0f, 0.5f, 1.0f }));
    REQUIRE (close (Maths::recolor ({ 0.0f, 1.0f, 0.0f }, white, sky), { 1.0f, 0.0f, 0.5f }));
    REQUIRE (close (Maths::recolor (glm::vec3 (0.5f), white, sky), sky * 0.5f));
    REQUIRE (close (Maths::recolor ({ 1.0f, 0.5f, 0.0f }, white, white), { 1.0f, 0.5f, 0.0f }));
    REQUIRE (close (Maths::recolor ({ 0.8f, 0.6f, 0.4f }, { 1.0f, 0.0f, 0.0f }, sky), { 0.8f, 0.8f, 0.8f }));
    REQUIRE (close (Maths::recolor (glm::vec3 (0.5f), white, glm::vec3 (0.9f)), glm::vec3 (0.4f)));
    REQUIRE (close (Maths::recolor (glm::vec3 (0.5f), glm::vec3 (0.784f), white), glm::vec3 (0.716f)));
}
