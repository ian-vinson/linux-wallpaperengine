#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include "WallpaperEngine/Render/Camera.h"

using Catch::Approx;
using WallpaperEngine::Render::Camera;

TEST_CASE ("Perspective in flat scenes only changes what isn't at depth 0", "[camera]") {
    const glm::mat4 flat = glm::translate (
	glm::ortho<float> (-640.0f, 640.0f, -360.0f, 360.0f, -2000.0f, 2000.0f), glm::vec3 (20.0f, 10.0f, 0.0f)
    );
    const glm::mat4 view = Camera::addPerspective (flat, 330.0f, 0.01f, 10000.0f);
    const auto see = [] (const glm::mat4& with, const float z) {
	const glm::vec4 point = with * glm::vec4 (-300.0f, 150.0f, z, 1.0f);
	return glm::vec4 (glm::vec3 (point) / point.w, point.w);
    };
    const glm::vec4 before = see (flat, 0.0f);

    for (const auto& [z, factor] : { std::pair (0.0f, 1.0f), { 165.0f, 2.0f }, { -330.0f, 0.5f } }) {
	const glm::vec4 after = see (view, z);
	CHECK (after.x == Approx (before.x * factor));
	CHECK (after.y == Approx (before.y * factor));
	CHECK (after.w > 0.0f);
	CHECK (std::abs (after.z) <= 1.0f);
    }

    // the closer the smaller, as usual
    CHECK (see (view, 100.0f).z < see (view, 0.0f).z);
    CHECK (see (view, 0.0f).z < see (view, -100.0f).z);
    // behind the eye
    CHECK (see (view, 331.0f).w < 0.0f);
}

TEST_CASE ("The mouse in 3D scenes is at the farthest point that is seen", "[camera]") {
    // read off in the running program: a field of view of 50 degrees, seen from 0 0 6
    for (const float far : { 100.0f, 50.0f }) {
	const glm::mat4 view = glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f))
	    * glm::perspective (glm::radians (50.0f), 1280.0f / 720.0f, 0.01f, far)
	    * glm::lookAt (glm::vec3 (0.0f, 0.0f, 6.0f), glm::vec3 (0.0f), glm::vec3 (0.0f, 1.0f, 0.0f));
	const glm::vec3 point = Camera::seenAt (view, { 0.25f, 0.25f });

	CHECK (point.x == Approx (-0.4145f * far).epsilon (0.01));
	CHECK (point.y == Approx (-0.23315f * far).epsilon (0.01));
	CHECK (point.z == Approx (6.0f - far).epsilon (0.01));
    }
}
