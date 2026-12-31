#include <catch2/catch_approx.hpp>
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

TEST_CASE ("Particles are drawn from age 0 until their lifetime is over", "[particles]") {
    ParticleInstance particle;
    particle.alive = true;
    particle.lifetime = 0.02f;

    // measured in the running program: one that lives shorter than a frame is still drawn once
    REQUIRE (particle.isAlive ());
    REQUIRE (!particle.isAlive (1.0f / 30.0f));

    // and there is no time added at the end, where sprite sheets would start again
    particle.age = particle.lifetime;
    REQUIRE (!particle.isAlive ());
}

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

TEST_CASE ("Particles follow the sound", "[particles]") {
    // values and results measured in the running program
    Audio::Bands bands;
    bands.left16[8] = 1.0f;
    bands.left16[11] = 0.5f;
    bands.right16[8] = 0.6f;

    const auto is = [&bands] (const SoundResponse& response, const float expected) {
	return soundFactor (response, bands) == Catch::Approx (expected).margin (0.03);
    };
    const glm::vec2 all (0.0f, 1.0f);

    REQUIRE (is ({}, 1.0f));
    REQUIRE (is ({ .mode = 1, .bounds = all, .exponent = 1.0f, .first = 11, .last = 11 }, 0.5f));
    REQUIRE (is ({ .mode = 2, .bounds = all, .exponent = 1.0f, .first = 8, .last = 8 }, 0.65f));
    REQUIRE (is ({ .mode = 3, .bounds = all, .exponent = 1.0f, .first = 8, .last = 8 }, 0.9f));
    REQUIRE (is ({ .mode = 3, .bounds = all, .exponent = 1.0f, .first = 11, .last = 11 }, 0.16f));
    REQUIRE (is ({ .mode = 1, .bounds = all, .exponent = 3.0f, .first = 11, .last = 11 }, 0.13f));
    REQUIRE (is ({ .mode = 1, .bounds = { 0.2f, 1.0f }, .exponent = 2.0f, .first = 11, .last = 11 }, 0.11f));
    REQUIRE (is ({ .mode = 1, .bounds = { 0.9f, 0.2f }, .exponent = 1.0f, .first = 11, .last = 11 }, 0.61f));
    REQUIRE (is ({ .mode = 1, .bounds = { 0.5f, 0.5f }, .exponent = 1.0f, .first = 11, .last = 11 }, 1.0f));

    // the range can be the wrong way around, and without options only the lowest sounds count
    REQUIRE (is ({ .mode = 1, .bounds = all, .exponent = 1.0f, .first = 15, .last = 1 }, 1.0f));
    REQUIRE (is ({ .mode = 1 }, 0.0f));
}

TEST_CASE ("The sound changes how fast particles appear, but not those that come all at once", "[particles]") {
    std::mt19937 rng (1);
    EmissionTimer timer (ParticleEmitter { .instantaneous = 5, .rate = 0.0f });
    EmissionTimer steady (ParticleEmitter { .rate = 8.0f });
    uint32_t amount = 0;

    REQUIRE (timer.advance (rng, 1.0f / 64.0f, 1.0f, 0.0f) == 5);

    for (int i = 0; i < 64; i++) {
	REQUIRE (steady.advance (rng, 1.0f / 64.0f, 1.0f, 0.0f) == 0);
    }
    for (int i = 0; i < 64; i++) {
	amount += steady.advance (rng, 1.0f / 64.0f, 1.0f, 0.5f);
    }

    REQUIRE (amount == 4);
}

TEST_CASE ("Sequences of particles start again or go back at the end, which belongs to them", "[particles]") {
    const auto part = [] (const unsigned int index, const float count, const bool mirror = false) {
	return Catch::Approx (sequencePart (index, count, mirror)).margin (0.0001);
    };

    REQUIRE (0.0f == part (0, 4.0f));
    REQUIRE (0.75f == part (3, 4.0f));
    REQUIRE (1.0f == part (4, 4.0f));
    REQUIRE (0.25f == part (5, 4.0f));
    REQUIRE (1.0f == part (8, 4.0f));
    REQUIRE (0.5f == part (3, 2.0f));
    REQUIRE (0.75f == part (5, 4.0f, true));
    REQUIRE (0.0f == part (8, 4.0f, true));
    // it doesn't have to be a whole number, and can be nothing
    REQUIRE (0.3636f == part (3, 2.2f));
    REQUIRE (0.0f == part (3, 0.0f));
}

TEST_CASE ("Rings of particles start at the top and go around the axis", "[particles]") {
    const auto at
	= [] (const glm::vec3& found, const glm::vec3& expected) { return glm::distance (found, expected) < 0.01f; };
    const glm::vec3 up (0.0f, 1.0f, 0.0f), depth (0.0f, 0.0f, 1.0f), speed (10.0f, 20.0f, 5.0f);

    RingPlace place = placeOnRing ({ 60.0f, 0.0f, 0.0f }, depth, 0.0f, speed);
    REQUIRE (at (place.position, { 0.0f, 60.0f, 0.0f }));
    REQUIRE (at (place.velocity, { 10.0f, 20.0f, 5.0f }));

    place = placeOnRing ({ 60.0f, 0.0f, 0.0f }, depth, 0.25f, speed);
    REQUIRE (at (place.position, { 60.0f, 0.0f, 0.0f }));
    REQUIRE (at (place.velocity, { 20.0f, -10.0f, 5.0f }));

    // the same way around for the opposite one, and that's what it is without an axis
    REQUIRE (at (placeOnRing ({ 60.0f, 0.0f, 0.0f }, -depth, 0.25f, speed).position, { 60.0f, 0.0f, 0.0f }));
    REQUIRE (at (placeOnRing ({ 60.0f, 0.0f, 0.0f }, {}, 0.25f, speed).position, { 60.0f, 0.0f, 0.0f }));

    // how far along the axis it is doesn't change
    place = placeOnRing ({ 48.0f, 36.0f, 0.0f }, up, 0.125f, speed);
    REQUIRE (at (place.position, { 33.94f, 36.0f, -33.94f }));
    REQUIRE (place.velocity.x == Catch::Approx (21.21f).margin (0.01));
    REQUIRE (place.velocity.y == Catch::Approx (5.0f));

    // seen in the running program
    const glm::vec3 tilted (0.3f, 0.2f, 1.0f);
    REQUIRE (
	glm::distance (glm::vec2 (placeOnRing ({ 48.0f, 36.0f, 0.0f }, tilted, 0.0f, speed).position), { 49.0f, 33.0f })
	< 1.0f
    );
    REQUIRE (
	glm::distance (
	    glm::vec2 (placeOnRing ({ 48.0f, 36.0f, 0.0f }, tilted, 0.125f, speed).position), { 59.0f, -8.0f }
	)
	< 1.0f
    );
    REQUIRE (
	glm::distance (
	    glm::vec2 (placeOnRing ({ 48.0f, 36.0f, 0.0f }, tilted, 0.25f, speed).position), { 37.0f, -43.0f }
	)
	< 1.0f
    );
}

TEST_CASE ("Turbulence is as strong as in the running program, and almost the same for what's close", "[particles]") {
    std::mt19937 rng (1);
    std::uniform_real_distribution<float> anywhere (-9.0f, 9.0f);
    glm::vec2 squares (0.0f);
    float near = 0.0f, far = 0.0f;
    constexpr int PLACES = 4000;

    for (int i = 0; i < PLACES; i++) {
	const glm::vec3 place (anywhere (rng), anywhere (rng), 0.0f);
	const glm::vec2 push (turbulencePush (place));

	squares += push * push;
	near += glm::distance (push, glm::vec2 (turbulencePush (place + glm::vec3 (0.05f, 0.0f, 0.0f))));
	far += glm::distance (push, glm::vec2 (turbulencePush (place + glm::vec3 (0.8f, 0.0f, 0.0f))));
    }

    REQUIRE (std::sqrt (squares.x / PLACES) == Catch::Approx (0.44f).margin (0.04));
    REQUIRE (std::sqrt (squares.y / PLACES) == Catch::Approx (0.44f).margin (0.04));
    REQUIRE (near / PLACES < 0.2f);
    REQUIRE (far / PLACES > 0.6f);
}

TEST_CASE ("Round emitters are balls that were made flat, with a hole in the middle", "[particles]") {
    const auto near = [] (const glm::vec3& a, const glm::vec3& b) { return glm::length (a - b) < 0.001f; };
    REQUIRE (near (placeInSphere ({ 0.3f, 0.4f, 0.5f }, { 1.0f, 1.0f, 0.0f }, 0.0f, 100.0f), { 30.0f, 40.0f, 0.0f }));
    // the hole is as big in every direction, whatever the directions say
    REQUIRE (near (placeInSphere ({ 0.3f, 0.4f, 0.5f }, { 1.0f, 1.0f, 0.0f }, 50.0f, 150.0f), { 60.0f, 80.0f, 0.0f }));
    REQUIRE (near (placeInSphere ({ 0.0f, 1.0f, 0.0f }, { 1.0f, 0.5f, 0.0f }, 50.0f, 150.0f), { 0.0f, 100.0f, 0.0f }));
    REQUIRE (near (placeInSphere ({ 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 0.0f }, 50.0f, 150.0f), { 0.0f, 0.0f, 0.0f }));

    std::mt19937 rng (1);
    float squares = 0.0f, parts = 0.0f;
    for (int i = 0; i < 20000; i++) {
	const glm::vec3 point = WallpaperEngine::Maths::randomInBall (rng);
	REQUIRE (glm::length (point) <= 1.0001f);
	squares += point.x * point.x;
	parts += WallpaperEngine::Maths::randomPart (rng, 3.0f);
    }
    REQUIRE (std::abs (squares / 20000.0f - 0.2f) < 0.01f);
    REQUIRE (std::abs (parts / 20000.0f - 0.25f) < 0.01f);
}

TEST_CASE ("The exponent of a random vector prefers its smallest value", "[particles]") {
    std::mt19937 rng (1);
    glm::vec3 sum (0.0f);
    constexpr int COUNT = 20000;

    for (int i = 0; i < COUNT; i++) {
	sum += WallpaperEngine::Maths::randomVec3 (rng, glm::vec3 (0.0f), glm::vec3 (10.0f), 3.0f);
    }

    // measured in the running program: the same 1/(exponent+1) part as a single random number
    REQUIRE (sum.x / COUNT == Catch::Approx (2.5f).margin (0.1f));
    REQUIRE (sum.y / COUNT == Catch::Approx (2.5f).margin (0.1f));
    REQUIRE (sum.z / COUNT == Catch::Approx (2.5f).margin (0.1f));
}
