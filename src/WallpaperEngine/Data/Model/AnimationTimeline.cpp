#include "AnimationTimeline.h"

#include <algorithm>
#include <cmath>

using namespace WallpaperEngine::Data::Model;

namespace {
float bezier (const float v0, const float v1, const float v2, const float v3, const float u) {
    const float mu = 1.0f - u;
    return mu * mu * mu * v0 + 3.0f * mu * mu * u * v1 + 3.0f * mu * u * u * v2 + u * u * u * v3;
}

/**
 * The value between two keys, t goes from 0 to 1. Measured in the real program with handles of many shapes: half the
 * length between the keys is 1 for the x of a handle, y is in the unit of the value, and a handle that isn't enabled
 * is a point on its key.
 */
float between (
    const float from, const float to, const AnimationTangent& front, const AnimationTangent& back,
    const float t
) {
    const glm::vec2 start = front.enabled ? glm::vec2 (front.x * 0.5f, front.y) : glm::vec2 (0.0f);
    const glm::vec2 end = back.enabled ? glm::vec2 (back.x * 0.5f, back.y) : glm::vec2 (0.0f);

    if (start == glm::vec2 (0.0f) && end == glm::vec2 (0.0f)) {
	return from + (to - from) * t;
    }

    // the place on the curve where its time is t
    float low = 0.0f, high = 1.0f;
    for (int i = 0; i < 24; ++i) {
	const float middle = (low + high) * 0.5f;
	(bezier (0.0f, start.x, 1.0f + end.x, 1.0f, middle) < t ? low : high) = middle;
    }

    return bezier (from, from + start.y, to + end.y, to, (low + high) * 0.5f);
}

/**
 * The value of a channel at a frame. Before its first key it has the value of that, and after its last one it keeps
 * the value or, with a wrapAt after it, goes back to the first until then.
 */
float evaluateChannel (const std::vector<AnimationKeyframe>& keyframes, float currentFrame, float wrapAt) {
    if (keyframes.empty ()) {
	return 0.0f;
    }

    const auto& first = keyframes.front ();
    const auto& last = keyframes.back ();

    if (keyframes.size () == 1 || currentFrame <= first.frame) {
	return first.value;
    }

    if (currentFrame >= last.frame) {
	if (wrapAt <= last.frame) {
	    return last.value;
	}

	// measured: the handle of the first key plays no role on the way back to it
	const float t = std::min ((currentFrame - last.frame) / (wrapAt - last.frame), 1.0f);
	return between (last.value, first.value, last.front, {}, t);
    }

    size_t i = 0;
    while (i + 1 < keyframes.size () && keyframes[i + 1].frame <= currentFrame) {
	++i;
    }

    const auto& a = keyframes[i];
    const auto& b = keyframes[i + 1];
    return between (a.value, b.value, a.front, b.back, (currentFrame - a.frame) / (b.frame - a.frame));
}
} // namespace

double AnimationTimeline::frameAt (const double elapsedSeconds) const {
    const double frame = elapsedSeconds * this->fps;

    if (this->mode == AnimationMode::Mirror && this->length > 0.0f && frame > this->length) {
        const double wrapped = std::fmod (frame, this->length * 2.0);
        return wrapped > this->length ? this->length * 2.0 - wrapped : wrapped;
    }

    return frame;
}

glm::vec4 AnimationTimeline::evaluate (double elapsedSeconds) const {
    const auto currentFrame = static_cast<float> (this->frameAt (elapsedSeconds));
    glm::vec4 result (0.0f);

    for (size_t i = 0; i < this->channels.size () && i < 4; ++i) {
        result[static_cast<glm::vec4::length_type> (i)] = evaluateChannel (this->channels[i], currentFrame, this->wrapLoop ? this->length : 0.0f);
    }

    if (this->relative) {
        result += this->baseValue;
    }

    return result;
}
