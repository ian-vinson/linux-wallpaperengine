#pragma once

#include <GL/glew.h>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include "WallpaperEngine/Render/Lights.h"

namespace WallpaperEngine::Render {
class CFBO;

/** Draws what can be seen of the light itself in the air: a ball, a cone or everything for directional ones */
class Beams final {
public:
    /** Directional light can be seen this far */
    static constexpr float DirectionalDistance = 100.0f;

    Beams ();
    ~Beams ();
    Beams (const Beams&) = delete;
    Beams& operator= (const Beams&) = delete;

    /** @return Whether there would be anything to see */
    [[nodiscard]] static bool isVisible (const LightState& light);

    /**
     * Adds the light to the picture of the scene
     *
     * @param viewProjection From the scene to the framebuffer
     * @param flat Whether the camera has no place, so nothing can be behind it
     */
    void draw (const LightState& light, const CFBO& scene, const glm::mat4& viewProjection, bool flat);

private:
    void resize (const glm::ivec2& size);

    GLuint m_light = GL_NONE;
    GLuint m_blur = GL_NONE;
    GLuint m_combine = GL_NONE;
    GLuint m_vertices = GL_NONE;
    GLuint m_framebuffers[2] = {};
    GLuint m_textures[2] = {};
    glm::ivec2 m_size = {};
};
} // namespace WallpaperEngine::Render
