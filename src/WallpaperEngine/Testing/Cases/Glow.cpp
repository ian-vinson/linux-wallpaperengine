#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/Glow.h"

using namespace WallpaperEngine::Render;
using Catch::Approx;

// all numbers were read from the real program

TEST_CASE ("The glow of HDR gets weaker with every step") {
    const auto strength = [] (const int iterations, const float scatter, const float strength_ = 1.0f) {
	return Glow::strengthOf ({ .strength = strength_, .scatter = scatter, .iterations = iterations });
    };

    REQUIRE (strength (1, 1.3f) == Approx (0.5f));
    REQUIRE (strength (2, 1.3f, 3.0f) == Approx (1.5f));
    REQUIRE (strength (3, 1.3f) == Approx (0.4346f).margin (0.001));
    REQUIRE (strength (5, 0.5f) == Approx (0.8887f).margin (0.001));
    REQUIRE (strength (5, 3.0f) == Approx (0.0357f).margin (0.001));
    REQUIRE (strength (8, 1.619f, 2.0f) == Approx (0.1052f).margin (0.001));
    REQUIRE (strength (3, 0.0f) == Approx (1.0f));

    // never more than eight, never less than one
    REQUIRE (strength (10, 1.3f) == strength (8, 1.3f));
    REQUIRE (strength (0, 1.3f) == strength (1, 1.3f));
}

TEST_CASE ("The glow of HDR starts softly below its threshold") {
    const auto usual = Glow::blendOf ({ .threshold = 0.8f, .feather = 0.3f });
    REQUIRE (usual.x == Approx (0.8f));
    REQUIRE (usual.y == Approx (0.56f));
    REQUIRE (usual.z == Approx (0.48f));
    REQUIRE (usual.w == Approx (1.0403f).margin (0.002));

    const auto hard = Glow::blendOf ({ .threshold = 0.8f, .feather = 0.0f });
    REQUIRE (hard.y == Approx (0.8f));
    REQUIRE (hard.z == 0.0f);
}

TEST_CASE ("Framebuffers know the format of the screen from the scene") {
    FBOProvider scene (nullptr);
    const FBOProvider layer (&scene);
    const FBOProvider effect (&layer);

    REQUIRE (effect.getScreenFormat () == TextureFormat_ARGB8888);
    scene.setScreenFormat (TextureFormat_RGBA16161616f);
    REQUIRE (effect.getScreenFormat () == TextureFormat_RGBA16161616f);
}
