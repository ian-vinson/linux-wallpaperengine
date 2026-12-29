#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

/**
 * Reads the .mdl file of a puppet warp layer and poses it. No rendering in here, so it can be tested alone.
 */
#include "WallpaperEngine/Data/Model/AnimationTimeline.h"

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
    /** often empty */
    std::string name = {};
};

/** A named point on a bone that other layers can be fixed to */
struct PuppetAttachment {
    std::string name = {};
    size_t bone = 0;
    glm::mat4 matrix = glm::mat4 (1.0f);
};

enum class PuppetPlayMode { Loop, Mirror, Single };

struct PuppetAnimation {
    uint32_t id = 0;
    std::string name = {};
    PuppetPlayMode mode = PuppetPlayMode::Loop;
    float fps = 30.0f;
    /** keyframes indexed [bone][frame], every bone has the same (non-zero) number of frames */
    std::vector<std::vector<PuppetKeyframe>> tracks = {};
    /** Sorted by frame */
    std::vector<Data::Model::AnimationEvent> events = {};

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
    std::vector<PuppetAttachment> attachments = {};

    /**
     * Parses a puppet, throws std::runtime_error if there is no usable mesh. A skeleton or animation that can't be
     * read is left out, the mesh can still be shown in its bind pose.
     */
    static PuppetModel parse (const std::vector<char>& data);

    /** Only reads the bones, animations and attachments, for 3D models. There are no bones if it has none. */
    static PuppetModel parseSkeleton (const std::vector<char>& data);

    [[nodiscard]] const PuppetAnimation* findAnimation (uint32_t id) const;

    /**
     * @return Vertex positions with the given animations applied in order, the bind pose if there are none
     */
    [[nodiscard]] std::vector<glm::vec2> pose (const std::vector<PuppetPlayback>& playing) const;

    /**
     * @return Where an attachment is with the given animations applied, nothing if there's no such attachment
     */
    [[nodiscard]] std::optional<glm::mat4>
    attachment (const std::string& name, const std::vector<PuppetPlayback>& playing) const;

    /** @return Where every bone is with the given animations applied, the bind pose if there are none */
    [[nodiscard]] std::vector<glm::mat4> boneTransforms (const std::vector<PuppetPlayback>& playing) const;

    /** @return How far every bone moves what's fixed to it away from the bind pose */
    [[nodiscard]] std::vector<glm::mat4x3> skinMatrices (const std::vector<PuppetPlayback>& playing) const;

private:
    /** Where every bone is with the given animations applied, there have to be some */
    [[nodiscard]] std::vector<glm::mat4> boneMatrices (const std::vector<PuppetPlayback>& playing) const;
    /** The pose the animations move the puppet away from, normally the one it was drawn in */
    [[nodiscard]] std::vector<PuppetKeyframe> findRestPose () const;
    /** Always the same, so it's only looked for once */
    mutable std::vector<PuppetKeyframe> m_restPose = {};
};
}
