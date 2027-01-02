#pragma once

#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace WallpaperEngine::Data::Model {

/** A handle that bends the way to the next or from the previous key. An x of 1 is half the time between them */
struct AnimationTangent {
    bool enabled = false;
    float x = 0.0f;
    float y = 0.0f;
};

struct AnimationKeyframe {
    float frame = 0.0f;
    float value = 0.0f;
    AnimationTangent back;
    AnimationTangent front;
};

/** A named place that scripts are told about when an animation passes it */
struct AnimationEvent {
    std::string name;
    float frame = 0.0f;
};

enum class AnimationMode {
    Unknown,
    Single,
    Loop,
    Mirror,
};

/** Where something that plays is */
struct AnimationPosition {
    double frame = 0.0;
    /** A mirrored animation on its way back */
    bool reversed = false;
    /** It was put there, so an event at this very frame is still to come */
    bool fresh = true;
    /** Cleared when an animation that plays once comes to its end */
    bool playing = true;

    /**
     * Goes on by some frames, which can be negative
     *
     * @param length Number of the last frame
     * @param events Sorted by frame
     * @return The events on the way, in the order they were passed
     */
    std::vector<AnimationEvent>
    advance (double frames, AnimationMode mode, double length, const std::vector<AnimationEvent>& events = {});

    /** Jumps to a frame. A mirrored animation keeps its direction */
    void jump (double to);
};

/**
 * A parsed Wallpaper Engine "Timeline Animation" (editor: property cogwheel -> "Bind Timeline
 * Animation", see Wallpaper Engine's public documentation). One channel per vector component (c0/c1/c2/...);
 * scalar properties have exactly one channel.
 */
struct AnimationTimeline {
    /** What scripts find it by */
    std::string name = {};
    std::vector<std::vector<AnimationKeyframe>> channels;
    AnimationMode mode = AnimationMode::Unknown;
    float fps = 30.0f;
    float length = 0.0f;
    bool relative = false;
    /** Stays at its first frame until a script starts it */
    bool startPaused = false;
    /** Glides from the last keyframe back to the first one, which it reaches at the very end */
    bool wrapLoop = false;
    /** Sorted by frame */
    std::vector<AnimationEvent> events = {};
    /** The property next to this one whose timeline sets the pace for both, empty if it has its own */
    std::string parent = {};
    /** The property's static "value" field, snapshotted at parse time -- added back in when
     * relative == true, so the animation composes onto the base value rather than replacing it. */
    glm::vec4 baseValue = {};

    /**
     * Evaluates every channel at the given elapsed time (in seconds) and combines them into a
     * vec4 (unused channels left at 0, or added to baseValue's corresponding component when
     * relative). Each channel independently clamps to its own first/last keyframe outside its
     * own range, so for AnimationMode::Single this naturally implements WE's documented
     * "hold final state forever" once elapsedSeconds exceeds the timeline's duration.
     */
    [[nodiscard]] glm::vec4 evaluate (double elapsedSeconds) const;
    /** Same for a frame. Timelines that share the pace of another glide back like that one, at wrapAt if it isn't 0 */
    [[nodiscard]] glm::vec4 evaluateFrame (double frame, float wrapAt) const;
    [[nodiscard]] float wrapAt () const { return this->wrapLoop ? this->length : 0.0f; }

    /** Total timeline duration in seconds (length is in frames). */
    [[nodiscard]] double durationSeconds () const {
	return this->fps > 0.0f ? static_cast<double> (this->length) / static_cast<double> (this->fps) : 0.0;
    }

    /** @return Which frame it shows after the given time in seconds, with the way loops and mirrors go */
    [[nodiscard]] double frameAt (double elapsedSeconds) const;
};

} // namespace WallpaperEngine::Data::Model
