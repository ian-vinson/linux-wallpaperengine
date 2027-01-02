#pragma once

#include <array>
#include <optional>
#include <string>

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>

#include "WallpaperState.h"

namespace WallpaperEngine::Render {
/**
 * How a finished wallpaper is shown on its screen. Works the same for every type of wallpaper.
 *
 * The names and ranges are the ones of --display and set-display, see docs/CONTROL_SOCKET.md
 */
struct DisplaySettings {
    /** Everything parse () knows, for --capabilities */
    static constexpr std::array NAMES = { "scaling",  "x",          "y",      "zoom",           "flip-x",
					  "flip-y",   "speed",      "volume", "muted",          "brightness",
					  "contrast", "saturation", "hue",    "audio-response", "repeat",
					  "parallax", "mouse",      "border" };

    /** Not set: whatever suits the wallpaper */
    std::optional<WallpaperState::TextureUVsScaling> scaling = std::nullopt;
    WallpaperState::Placement placement = {};
    float speed = 1.0f;
    float volume = 1.0f;
    float brightness = 1.0f;
    float contrast = 1.0f;
    float saturation = 1.0f;
    /** Degrees */
    float hue = 0.0f;
    bool audioResponse = true;
    /** Videos only: start again at the end */
    bool repeat = true;
    /** Scenes only: layers follow the mouse, if the scene wants that */
    bool parallax = true;
    /** Scenes and pages: follows the mouse and reacts to clicks */
    bool mouse = true;
    std::optional<glm::vec3> borderColour = std::nullopt;

    /**
     * Everything that isn't given has its default
     *
     * @throws nlohmann::json::exception or std::invalid_argument if a value makes no sense
     */
    static DisplaySettings parse (const nlohmann::json& json);

    /** @return The matrix that turns every colour by the given hue */
    [[nodiscard]] glm::mat3 hueMatrix () const;
};
} // namespace WallpaperEngine::Render
