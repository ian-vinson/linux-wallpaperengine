#pragma once

#include <compare>
#include <string>

namespace WallpaperEngine::Scripting {
class ScriptableObject;

/** What a value is for scripts. Any other kind of value they give it is ignored */
enum class ValueKind {
    /** Whatever it is now */
    Any,
    Boolean,
    Number,
    Text,
    Vector2,
    Vector3,
    /** Vector of three, even with an alpha */
    Color,
    /** Degrees for scripts, radians in here */
    Angles,
};

/** What a script belongs to: a setting of the scene without an object, otherwise something of that layer */
struct ScriptOwner {
    ScriptableObject* object = nullptr;
    /** Which effect of the layer, -1 for the layer itself */
    int effect = -1;
    /** Which material of the effect, -1 for the effect itself */
    int material = -1;
    /** Which of the animations of a puppet, -1 for anything else */
    int animationLayer = -1;
};

/** Scripts run in this order: layer by layer, each layer first, then its effects, with their materials last */
struct ScriptKey {
    int order;
    int effect;
    int material;
    std::string name;

    auto operator<=> (const ScriptKey&) const = default;
};
}
