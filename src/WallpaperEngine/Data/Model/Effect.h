#pragma once

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <optional>
#include <string>

#include "Types.h"

namespace WallpaperEngine::Data::Model {
enum PassCommandType { Command_Copy = 0, Command_Swap = 1 };

struct FBO {
    std::string name;
    std::string format;
    float scale;
    bool unique;
    /** The longer side isn't longer than this */
    std::optional<float> fit = std::nullopt;
    /** Set if the size doesn't depend on the layer */
    std::optional<glm::vec2> size = std::nullopt;
    /** Whether what's outside of the picture is a repetition of it */
    bool repeats = false;
    /** What's in there before anything is drawn */
    glm::vec4 clear = glm::vec4 (0.0f);
};

struct EffectPass {
    /** The material to use for this effect's pass */
    std::optional<MaterialUniquePtr> material;
    /** Texture bindings for this effect's pass */
    TextureMap binds;
    /** The command this material executes (if specified) */
    std::optional<PassCommandType> command;
    /** The source this material renders from (if specified) */
    std::optional<std::string> source;
    /** The target this material renders to (if specified) */
    std::optional<std::string> target;
};

struct Effect {
    /** Effect's name for the UI */
    std::string name;
    /** Effect's description for the UI */
    std::string description;
    /** Effect's group for the UI */
    std::string group;
    /** Effect's preview project */
    std::string preview;
    /** Effect's dependencies */
    std::vector<std::string> dependencies;
    /** The different passes for this effect */
    std::vector<EffectPassUniquePtr> passes;
    /** The fbos declared by this effect */
    std::vector<FBOUniquePtr> fbos;
};
} // namespace WallpaperEngine::Data::Model