#include "AnimationTimeline.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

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

glm::vec4 AnimationTimeline::evaluate (const double elapsedSeconds) const {
    return this->evaluateFrame (this->frameAt (elapsedSeconds), this->wrapAt ());
}

glm::vec4 AnimationTimeline::evaluateFrame (const double frame, const float wrapAt) const {
    glm::vec4 result (0.0f);

    for (size_t i = 0; i < this->channels.size () && i < 4; ++i) {
	result[static_cast<glm::vec4::length_type> (i)]
	    = evaluateChannel (this->channels[i], static_cast<float> (frame), wrapAt);
    }

    if (this->relative) {
	result += this->baseValue;
    }

    return result;
}

void AnimationPosition::jump (const double to) {
    this->frame = to;
    this->fresh = true;
}

// all of this was measured in the real program
std::vector<AnimationEvent> AnimationPosition::advance (
    double frames, const AnimationMode mode, const double length, const std::vector<AnimationEvent>& events
) {
    std::vector<AnimationEvent> passed;

    if (!this->playing) {
	return passed;
    }
    if (length <= 0.0) {
	this->frame = 0.0;
	this->playing = mode != AnimationMode::Single;
	return passed;
    }

    // scripts can jump to places outside
    if (mode == AnimationMode::Single) {
	this->frame = std::clamp (this->frame, 0.0, length);
    } else if (this->frame < 0.0 || this->frame > length) {
	const double period = mode == AnimationMode::Mirror ? length * 2.0 : length;
	this->frame = std::fmod (std::fmod (this->frame, period) + period, period);
	if (this->frame > length) {
	    this->frame = period - this->frame;
	    this->reversed = !this->reversed;
	    this->fresh = false;
	}
    }

    bool forward = this->reversed ? frames < 0.0 : frames >= 0.0;
    double left = std::abs (frames);

    // nobody wants to hear about the same event again and again in a single frame
    if (const double most = length * 16.0; left > most) {
	left = most + std::fmod (left, length * 2.0);
    }

    while (true) {
	const double target = forward ? this->frame + left : this->frame - left;
	const double end = std::clamp (target, 0.0, length);
	const bool turns = forward ? target >= length : target <= 0.0 && left > 0.0;
	const auto isPassed = [&] (const AnimationEvent& event) {
	    if (event.frame == this->frame) {
		return this->fresh || (!forward && this->frame == 0.0 && turns);
	    }
	    return forward ? event.frame > this->frame && event.frame <= end
			   : event.frame < this->frame && event.frame >= end;
	};

	const size_t before = passed.size ();
	std::ranges::copy_if (events, std::back_inserter (passed), isPassed);
	if (!forward) {
	    std::ranges::stable_sort (
		passed.begin () + static_cast<std::ptrdiff_t> (before), passed.end (), std::ranges::greater {},
		&AnimationEvent::frame
	    );
	}

	left -= std::abs (end - this->frame);
	this->frame = end;
	this->fresh = false;

	if (!turns) {
	    return passed;
	}
	if (mode == AnimationMode::Single) {
	    this->playing = false;
	    return passed;
	}
	if (mode == AnimationMode::Mirror) {
	    this->reversed = !this->reversed;
	    forward = !forward;
	    if (left <= 0.0) {
		return passed;
	    }
	} else {
	    this->frame = forward ? 0.0 : length;
	    this->fresh = true;
	}
    }
}
