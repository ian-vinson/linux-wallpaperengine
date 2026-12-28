#pragma once

#include <optional>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/AnimationTimeline.h"
#include "WallpaperEngine/Data/Model/Types.h"

namespace WallpaperEngine::Data::Parsers {
using json = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class DynamicValueParser {
public:
    static Model::DynamicValueUniquePtr parse (const json& data, const Properties& properties, bool expectColor);

    /** The timeline of a value, its "animation" in the scene file */
    static Model::AnimationTimeline parseAnimation (const json& data, const glm::vec4& baseValue);

    /** One of the events of a timeline or of a puppet's animation, nothing if it isn't one */
    static std::optional<Model::AnimationEvent> parseAnimationEvent (const json& data);
};
}