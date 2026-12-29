#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <set>

#include "WallpaperEngine/Render/CameraPaths.h"

using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Render::CameraPaths;

namespace {
/** From one place to the next in a second */
CameraPath path (const float from, const AnimationMode mode = AnimationMode::Single, const bool visible = true) {
    const auto still = [mode] (const std::vector<glm::vec2>& ends) {
	AnimationTimeline result { .mode = mode, .fps = 30.0f, .length = 30.0f };
	for (const auto& end : ends) {
	    result.channels.push_back ({ { .frame = 0.0f, .value = end.x }, { .frame = 30.0f, .value = end.y } });
	}
	return result;
    };
    return { .eye = still ({ { from, from + 1.0f }, { 0, 0 }, { 3, 3 } }),
	     .center = still ({ { 0, 0 }, { 0, 0 }, { 0, 0 } }),
	     .up = still ({ { 0, 0 }, { 1, 1 }, { 0, 0 } }),
	     .visible = visible };
}

/** @return The x of the camera at the start of every path */
std::vector<float> places (CameraPaths& paths, const int count) {
    std::vector<float> result;
    // the first time only starts them
    paths.advance (0.5);
    for (int i = 0; i < count; i++) {
	result.push_back (paths.getView ().eye.x);
	// halfway, to the end, and to the start of the next one
	for (int step = 0; step < 3; step++) {
	    paths.advance (0.5);
	}
    }
    return result;
}
}

// how they go on is measured with scenes of our own in the real program
TEST_CASE ("Cameras fly along their paths one after the other") {
    CameraPathQueue queue { .paths = { path (1), path (3), path (5, AnimationMode::Single, false), path (7) } };

    SECTION ("and stay at the end") {
	CameraPaths paths (queue, 1);
	CHECK (paths.getView ().eye.x == Catch::Approx (1.0f));
	CHECK (paths.getView ().fov == 0.0f);
	paths.advance (0.5);
	paths.advance (0.5);
	CHECK (paths.getView ().eye.x == Catch::Approx (1.5f));
	for (int step = 0; step < 20; step++) {
	    paths.advance (0.5);
	}
	CHECK (paths.isFinished ());
	CHECK (paths.getView ().eye.x == Catch::Approx (8.0f));
    }

    SECTION ("and start over") {
	queue.repeat = true;
	CameraPaths paths (queue, 1);
	CHECK (places (paths, 5) == std::vector<float> { 1.0f, 3.0f, 7.0f, 1.0f, 3.0f });
	CHECK_FALSE (paths.isFinished ());
    }

    SECTION ("but not past one that loops") {
	queue.paths[0] = path (1, AnimationMode::Loop);
	CameraPaths paths (queue, 1);
	for (const float x : places (paths, 20)) {
	    CHECK (x <= 2.0f);
	}
    }
}

TEST_CASE ("Shuffled camera paths all come once in every round, and none twice in a row") {
    const CameraPathQueue queue { .paths = { path (1), path (3), path (5) }, .random = true, .repeat = true };

    for (uint32_t seed = 0; seed < 20; seed++) {
	CameraPaths paths (queue, seed);
	const auto all = places (paths, 30);
	for (size_t i = 0; i < all.size (); i += 3) {
	    CHECK (std::set<float> (all.begin () + i, all.begin () + i + 3).size () == 3);
	}
	for (size_t i = 1; i < all.size (); i++) {
	    CHECK (all[i] != all[i - 1]);
	}
    }
}

TEST_CASE ("Cameras without paths have nothing to follow") {
    const CameraPathQueue queue;
    CameraPaths paths (queue, 1);
    paths.advance (1.0);
    CHECK (paths.isEmpty ());
    CHECK_FALSE (paths.isFinished ());
}
