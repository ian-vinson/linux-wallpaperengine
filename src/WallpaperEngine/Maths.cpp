#include "Maths.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

using namespace WallpaperEngine::Maths;

float WallpaperEngine::Maths::randomFloat (std::mt19937& rng, float min, float max) {
    if (max < min) {
	std::swap (min, max);
    }
    std::uniform_real_distribution<float> dist (min, max);
    return dist (rng);
}

glm::vec3 WallpaperEngine::Maths::randomVec3 (std::mt19937& rng, const glm::vec3& min, const glm::vec3& max) {
    return glm::vec3 (
	randomFloat (rng, min.x, max.x), randomFloat (rng, min.y, max.y), randomFloat (rng, min.z, max.z)
    );
}

float WallpaperEngine::Maths::randomPart (std::mt19937& rng, const float exponent) {
    return std::pow (randomFloat (rng, 0.0f, 1.0f), exponent);
}

glm::vec3 WallpaperEngine::Maths::randomVec3 (
    std::mt19937& rng, const glm::vec3& min, const glm::vec3& max, const float exponent
) {
    const float x = randomPart (rng, exponent), y = randomPart (rng, exponent), z = randomPart (rng, exponent);
    return min + glm::vec3 (x, y, z) * (max - min);
}

glm::vec3 WallpaperEngine::Maths::randomInBall (std::mt19937& rng) {
    const float turn = randomFloat (rng, 0.0f, 6.2831853f);
    const float height = randomFloat (rng, -1.0f, 1.0f);
    const float around = std::sqrt (1.0f - height * height);
    return glm::vec3 (around * std::cos (turn), around * std::sin (turn), height)
	* std::cbrt (randomFloat (rng, 0.0f, 1.0f));
}

// Helper: Linear interpolation
float WallpaperEngine::Maths::lerp (float t, float a, float b) { return a + t * (b - a); }

// Helper: Fade value change over lifetime
float WallpaperEngine::Maths::fadeValue (float life, float startTime, float endTime, float startValue, float endValue) {
    if (life <= startTime) {
	return startValue;
    } else if (life >= endTime) {
	return endValue;
    } else {
	float t = (life - startTime) / (endTime - startTime);
	return lerp (t, startValue, endValue);
    }
}

glm::vec3 WallpaperEngine::Maths::cameraShake (
    const float time, const float speed, const float roughness, const bool flat
) {
    const double phase = static_cast<double> (time) * speed * speed;
    const glm::vec3 curve (std::cos (phase), std::sin (phase * 4.0 / 3.0), flat ? 0.0 : std::sin (phase));
    const float distance = glm::length (curve);

    if (roughness <= 0.1f || distance <= 0.0001f) {
	return curve;
    }

    return curve * std::pow (distance, roughness * roughness * roughness - 1.0f);
}

namespace {
/** Hue in turns, saturation and value */
glm::vec3 toHSV (const glm::vec3& color) {
    const float value = std::max ({ color.r, color.g, color.b });
    const float range = value - std::min ({ color.r, color.g, color.b });

    if (range <= 0.0f) {
	return { 0.0f, 0.0f, value };
    }

    const float hue = value == color.r ? (color.g - color.b) / range
	: value == color.g	       ? (color.b - color.r) / range + 2.0f
				       : (color.r - color.g) / range + 4.0f;
    return { hue / 6.0f, range / value, value };
}

glm::vec3 fromHSV (const glm::vec3& hsv) {
    const auto channel = [&hsv] (const float turn) {
	const float position = (hsv.x + turn - std::floor (hsv.x + turn)) * 6.0f;
	const float strength = std::clamp (std::abs (position - 3.0f) - 1.0f, 0.0f, 1.0f);
	return hsv.z * (1.0f + hsv.y * (strength - 1.0f));
    };
    return { channel (0.0f), channel (2.0f / 3.0f), channel (1.0f / 3.0f) };
}
} // namespace

glm::vec3 WallpaperEngine::Maths::recolor (const glm::vec3& color, const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 now = toHSV (color), before = toHSV (from), after = toHSV (to);

    return fromHSV (
	{ now.x + after.x - before.x, std::clamp (now.y + after.y - before.y, 0.0f, 1.0f),
	  std::clamp (now.z + after.z - before.z, 0.0f, 1.0f) }
    );
}
