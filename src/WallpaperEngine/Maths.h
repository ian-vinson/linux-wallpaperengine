#pragma once

#include <glm/vec3.hpp>
#include <random>

namespace WallpaperEngine::Maths {
float randomFloat (std::mt19937& rng, float min, float max);
glm::vec3 randomVec3 (std::mt19937& rng, const glm::vec3& min, const glm::vec3& max);
/** How far something random is on the way from its smallest to its biggest value. High exponents prefer the smallest */
float randomPart (std::mt19937& rng, float exponent);
/** Every axis is random on its own */
glm::vec3 randomVec3 (std::mt19937& rng, const glm::vec3& min, const glm::vec3& max, float exponent);
glm::vec3 randomInBall (std::mt19937& rng);
float lerp (float t, float a, float b);
float fadeValue (float life, float startTime, float endTime, float startValue, float endValue);

/**
 * Where the camera shake is at the given time, y up. Measured with scenes of our own, see docs/origin.
 *
 * It follows slow sine curves, at the square of the speed. The roughness, to the third power, says how much stronger
 * or weaker it is the further away it gets: at 1 that's nothing, and up to 0.1 it doesn't count.
 *
 * @param flat Flat scenes have no depth to move in, and it doesn't count for the distance either
 */
glm::vec3 cameraShake (float time, float speed, float roughness, bool flat);

/**
 * What a color turns into when the thing that has it is painted from one color to another: hue, saturation and
 * brightness move by the same amount. Measured with scenes of our own, see docs/origin
 */
glm::vec3 recolor (const glm::vec3& color, const glm::vec3& from, const glm::vec3& to);
}
