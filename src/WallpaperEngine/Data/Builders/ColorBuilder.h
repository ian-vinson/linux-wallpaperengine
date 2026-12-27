#pragma once

#include "WallpaperEngine/Data/Model/Color.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <string>

namespace WallpaperEngine::Data::Builders {
class ColorBuilder {
public:
    /**
     * White color constant
     */
    static const Model::Color White;
    /**
     * Black color constant
     */
    static const Model::Color Black;

    static WallpaperEngine::Data::Model::Color parse (const std::string& value, float alpha = 1.0f);

    /**
     * Converts a color written as 0-255 (only particles' colorrandom does that) to the 0-1 range
     */
    static constexpr glm::vec3 fromBytes (const glm::vec3& color) { return color / 255.0f; }
};
}