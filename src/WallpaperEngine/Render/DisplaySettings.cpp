#include "DisplaySettings.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <glm/trigonometric.hpp>

#include "WallpaperEngine/Application/ApplicationContext.h"

using namespace WallpaperEngine::Render;

namespace {
float number (const nlohmann::json& json, const char* name, const float fallback, const float min, const float max) {
    const auto it = json.find (name);

    if (it == json.end ()) {
	return fallback;
    }

    const auto value = it->get<float> ();

    if (!std::isfinite (value)) {
	throw std::invalid_argument (std::string (name) + " is not a number");
    }

    return std::clamp (value, min, max);
}

glm::vec3 colour (const std::string& value) {
    if (value.size () != 7 || value[0] != '#'
	|| value.find_first_not_of ("0123456789abcdefABCDEF", 1) != std::string::npos) {
	throw std::invalid_argument ("border has to look like #rrggbb");
    }

    const auto all = std::stoul (value.substr (1), nullptr, 16);

    return glm::vec3 { (all >> 16) & 0xff, (all >> 8) & 0xff, all & 0xff } / 255.0f;
}
} // namespace

DisplaySettings DisplaySettings::parse (const nlohmann::json& json) {
    if (!json.is_object ()) {
	throw std::invalid_argument ("display has to be an object");
    }

    DisplaySettings result;

    if (const auto scaling = json.value ("scaling", std::string ("default")); scaling != "default") {
	result.scaling = Application::ApplicationContext::parseScalingMode (scaling);
    }

    result.placement.x = number (json, "x", 50.0f, 0.0f, 100.0f) / 100.0f;
    result.placement.y = number (json, "y", 50.0f, 0.0f, 100.0f) / 100.0f;
    result.placement.zoom = number (json, "zoom", 100.0f, 10.0f, 1000.0f) / 100.0f;
    result.placement.flipX = json.value ("flip-x", false);
    result.placement.flipY = json.value ("flip-y", false);
    result.speed = number (json, "speed", 100.0f, 5.0f, 1000.0f) / 100.0f;
    result.volume = json.value ("muted", false) ? 0.0f : number (json, "volume", 100.0f, 0.0f, 100.0f) / 100.0f;
    result.brightness = number (json, "brightness", 100.0f, 0.0f, 400.0f) / 100.0f;
    result.contrast = number (json, "contrast", 100.0f, 0.0f, 400.0f) / 100.0f;
    result.saturation = number (json, "saturation", 100.0f, 0.0f, 400.0f) / 100.0f;
    result.hue = number (json, "hue", 0.0f, -360.0f, 360.0f);
    result.audioResponse = json.value ("audio-response", true);
    result.repeat = json.value ("repeat", true);
    result.parallax = json.value ("parallax", true);
    result.mouse = json.value ("mouse", true);

    if (json.contains ("border")) {
	result.borderColour = colour (json["border"].get<std::string> ());
    }

    return result;
}

glm::mat3 DisplaySettings::hueMatrix () const {
    const float c = std::cos (glm::radians (this->hue));
    const float s = std::sin (glm::radians (this->hue));

    // hueRotate from the W3C's Filter Effects: https://www.w3.org/TR/filter-effects-1/#feColorMatrixElement
    // The numbers are written like there, in rows, while glm wants columns.
    return glm::transpose (
	glm::mat3 (
	    0.213f + c * 0.787f - s * 0.213f, 0.715f - c * 0.715f - s * 0.715f, 0.072f - c * 0.072f + s * 0.928f,
	    0.213f - c * 0.213f + s * 0.143f, 0.715f + c * 0.285f + s * 0.140f, 0.072f - c * 0.072f - s * 0.283f,
	    0.213f - c * 0.213f - s * 0.787f, 0.715f - c * 0.715f + s * 0.715f, 0.072f + c * 0.928f + s * 0.072f
	)
    );
}
