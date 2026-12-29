#pragma once

#include <array>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "WallpaperEngine/Data/Model/Object.h"

namespace WallpaperEngine::Render {
/** A light as it is in this frame */
struct LightState {
    Data::Model::LightType type;
    /** Where it is in the scene, with everything it belongs to */
    glm::mat4 world = glm::mat4 (1.0f);
    /** With the intensity */
    glm::vec3 color = {};
    float radius = 0.0f;
    float exponent = 0.0f;
    float innerCone = 0.0f;
    float outerCone = 0.0f;
    glm::vec3 controlPoint = {};
    bool castShadow = false;
    /** How wide the squares are that directional ones draw shadows in, see Shadows */
    glm::vec3 cascadeDistances = {};
    /** See Beams */
    bool castVolumetrics = false;
    float density = 0.0f;
    float volumetricsExponent = 1.0f;
};

/** The lights of a scene in the form shaders get them, new in every frame */
struct Lights {
    static constexpr int Max = 64;
    static constexpr int VectorsPerLight = 4;
    static constexpr int MaxLegacy = 4;
    /** Only directional lights throw shadows */
    static constexpr int MaxShadows = 4;
    static constexpr int Cascades = 3;

    /** How many of data are in use */
    int count = 0;
    /**
     * For shaders with "#require LightingV1", see ShaderUnit::generateLightingV1. For every light:
     * position and type, color and radius, direction and exponent, and the cosines of the cone or the end of the tube.
     * Directional ones have which shadows are theirs there, counted from 1
     */
    std::array<glm::vec4, Max * VectorsPerLight> data = {};

    /** How many lights of the old kind there were, more than there is room for replace the first ones */
    int legacyCount = 0;
    std::array<glm::vec3, MaxLegacy> legacyPositions = {};
    /** The color of the fourth is in the alpha of the others */
    std::array<glm::vec4, MaxLegacy - 1> legacyColors = {};

    /** Scenes say how many directional lights there can be, and how many of these places are for ones with shadows */
    int directionalPlaces = 0;
    int directionalShadowPlaces = 0;

    /** The lights that throw shadows, and what takes shaders from the scene to them */
    std::vector<LightState> shadowCasters = {};
    std::array<glm::mat4, MaxShadows * Cascades> shadowProjections = {};

    void clear ();
    void add (const LightState& light);

private:
    int m_directionalUsed = 0;
    int m_directionalShadowUsed = 0;

    enum class Place { None, Plain, Shadow };
    /** @return The place another directional light gets */
    Place takeDirectionalPlace (bool castShadow);
};
}
