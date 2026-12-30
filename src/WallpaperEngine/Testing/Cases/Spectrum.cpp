#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <numbers>
#include <vector>

#include "WallpaperEngine/Audio/Spectrum.h"

using namespace WallpaperEngine::Audio;
using Catch::Approx;

namespace {
/** Plays a tone at 60 pictures per second */
void play (Spectrum& spectrum, float seconds, float frequency, float left, float right) {
    constexpr int count = Spectrum::RATE / 60;
    std::vector<float> samples (count * 2);
    int position = 0;

    for (int picture = 0; picture < static_cast<int> (seconds * 60.0f); picture++) {
	for (int i = 0; i < count; i++, position++) {
	    const double turn = std::fmod (static_cast<double> (frequency) * position / Spectrum::RATE, 1.0);
	    const auto wave = static_cast<float> (std::sin (2.0 * std::numbers::pi * turn));

	    samples[i * 2] = wave * left;
	    samples[i * 2 + 1] = wave * right;
	}

	spectrum.add (samples);
	spectrum.update (1.0f / 60.0f);
    }
}
} // namespace

TEST_CASE ("A steady tone ends up just below 1, loud or not", "[spectrum]") {
    for (const float volume : { 0.5f, 0.05f }) {
	Spectrum spectrum;

	play (spectrum, 4.0f, 1000.0f, volume, volume);

	const auto& bands = spectrum.getBands ();

	REQUIRE (std::ranges::max (bands.left64) == Approx (0.992f).margin (0.01));
	REQUIRE (std::ranges::max (bands.left64) < 1.0f);
	REQUIRE (std::ranges::max_element (bands.left64) - bands.left64.begin () == 32);
	REQUIRE (bands.left64 == bands.right64);
    }
}

TEST_CASE ("A sudden loud tone is above 1 at first", "[spectrum]") {
    Spectrum spectrum;

    play (spectrum, 0.3f, 1000.0f, 0.5f, 0.5f);

    REQUIRE (std::ranges::max (spectrum.getBands ().left64) > 1.5f);
}

TEST_CASE ("The sides are apart, and the quiet one stays quieter", "[spectrum]") {
    Spectrum spectrum;

    play (spectrum, 4.0f, 1000.0f, 0.5f, 0.05f);
    REQUIRE (std::ranges::max (spectrum.getBands ().right64) == Approx (0.3f).margin (0.02));

    play (spectrum, 4.0f, 1000.0f, 0.5f, 0.0f);
    REQUIRE (std::ranges::max (spectrum.getBands ().right64) < 0.001f);
}

TEST_CASE ("The short lists have the loudest of the long one", "[spectrum]") {
    Spectrum spectrum;

    play (spectrum, 1.0f, 3000.0f, 0.3f, 0.2f);

    const auto& bands = spectrum.getBands ();

    for (size_t i = 0; i < 64; i++) {
	REQUIRE (bands.left32[i / 2] >= bands.left64[i]);
	REQUIRE (bands.right16[i / 4] >= bands.right64[i]);
    }

    REQUIRE (std::ranges::max (bands.left16) == std::ranges::max (bands.left64));
    REQUIRE (std::ranges::max (bands.right32) == std::ranges::max (bands.right64));
}

TEST_CASE ("Bands go back to 0 when no more sound comes in", "[spectrum]") {
    Spectrum spectrum;

    play (spectrum, 1.0f, 1000.0f, 0.5f, 0.5f);

    for (int i = 0; i < 60; i++) {
	spectrum.update (1.0f / 60.0f);
    }

    REQUIRE (std::ranges::max (spectrum.getBands ().left64) < 0.001f);
}
