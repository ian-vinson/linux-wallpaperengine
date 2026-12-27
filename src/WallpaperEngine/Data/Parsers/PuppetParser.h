#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

/**
 * Reads the .mdl file of a puppet warp layer and poses it. No rendering in here, so it can be tested alone.
 */
namespace WallpaperEngine::Data::Parsers {
struct PuppetKeyframe {
    glm::vec3 position = {};
    /** euler angles in radians */
    glm::vec3 rotation = {};
    glm::vec3 scale = glm::vec3 (1.0f);
};

struct PuppetBone {
    /** always lower than the bone's own index, -1 for roots */
    int parent = -1;
    glm::mat4 inverseBindWorld = glm::mat4 (1.0f);
};

enum class PuppetPlayMode { Loop, Mirror, Single };

struct PuppetAnimation {
    uint32_t id = 0;
    std::string name = {};
    PuppetPlayMode mode = PuppetPlayMode::Loop;
    float fps = 30.0f;
    /** keyframes indexed [bone][frame], every bone has the same (non-zero) number of frames */
    std::vector<std::vector<PuppetKeyframe>> tracks = {};

    /**
     * @return The (fractional) keyframe shown after the given time in seconds
     */
    [[nodiscard]] float framePosition (float time, float rate) const;
};

/** One animation playing on a puppet, see PuppetModel::pose */
struct PuppetPlayback {
    const PuppetAnimation* animation = nullptr;
    float framePosition = 0.0f;
    float weight = 1.0f;
    /** adds its difference from the puppet's rest pose, instead of blending towards its pose */
    bool additive = false;
};

struct PuppetModel {
    std::string version = {};
    size_t meshBlocks = 0;
    std::vector<glm::vec2> positions = {};
    std::vector<glm::vec2> texcoords = {};
    std::vector<glm::uvec4> boneIndices = {};
    std::vector<glm::vec4> boneWeights = {};
    std::vector<uint16_t> indices = {};
    std::vector<PuppetBone> bones = {};
    std::vector<PuppetAnimation> animations = {};

    /**
     * Parses a puppet, throws std::runtime_error if there is no usable mesh. A skeleton or animation that can't be
     * read is left out, the mesh can still be shown in its bind pose.
     */
    static PuppetModel parse (const std::vector<char>& data);

    [[nodiscard]] const PuppetAnimation* findAnimation (uint32_t id) const;

    /**
     * @return Vertex positions with the given animations applied in order, the bind pose if there are none
     */
    [[nodiscard]] std::vector<glm::vec2> pose (const std::vector<PuppetPlayback>& playing) const;

private:
    /** The pose the animations move the puppet away from, normally the one it was drawn in */
    [[nodiscard]] std::vector<PuppetKeyframe> restPose () const;
};
}
