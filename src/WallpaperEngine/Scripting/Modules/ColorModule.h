#pragma once
#include "ScriptModule.h"

#include <glm/vec3.hpp>

namespace WallpaperEngine::Scripting {
class ScriptEngine;
}
namespace WallpaperEngine::Scripting::Modules {
class ColorModule : public ScriptModule {
public:
    ColorModule (ScriptEngine& engine);
    ~ColorModule () override;

    /** Hue, saturation and value of a color, all from 0 to 1 */
    [[nodiscard]] static glm::dvec3 toHsv (const glm::dvec3& rgb);
    [[nodiscard]] static glm::dvec3 toRgb (const glm::dvec3& hsv);

protected:
    uint32_t m_instanceId;
};
}