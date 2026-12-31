#pragma once

#include <array>
#include <vector>

#include <GL/glew.h>
#include <glm/mat4x3.hpp>
#include <glm/mat4x4.hpp>

#include "WallpaperEngine/Render/Lights.h"

namespace WallpaperEngine::Render {
/** Where directional light can't get to: how close things are to it, in squares of growing size around what is seen */
class Shadows final {
public:
    /** How many points the squares have on every side */
    static constexpr int Size = 1024;
    /** Where shaders find the squares, above what materials can have */
    static constexpr int TextureUnit = 15;

    /** The places of what every vertex has */
    enum Attribute : GLuint { Position, TexCoord, Bones, BoneWeights };

    Shadows ();
    ~Shadows ();
    Shadows (const Shadows&) = delete;
    Shadows& operator= (const Shadows&) = delete;

    /**
     * @param light A directional light
     * @param view From the scene to what the camera sees
     * @return From the scene to the squares: -1 to 1 across, and a depth from 0 to 1, which is next to the light
     */
    [[nodiscard]] static std::array<glm::mat4, Lights::Cascades>
    project (const LightState& light, const glm::mat4& view);

    /** Makes room for that many squares. Things can be drawn from then on until end */
    void begin (int squares);
    /** Empties a square, everything drawn after this goes there */
    void aim (const glm::mat4& projection, int square);
    /**
     * Prepares for the next thing to be drawn
     *
     * @param cutout A texture with holes where it can be seen through, or none
     * @param bones What moves the vertices, can be empty
     */
    void use (const glm::mat4& model, GLuint cutout, const std::vector<glm::mat4x3>& bones);
    /** Hands the squares to the shaders */
    void end ();

private:
    GLuint m_program = GL_NONE;
    GLuint m_framebuffer = GL_NONE;
    GLuint m_squares = GL_NONE;
    GLuint m_bones = GL_NONE;
    GLuint m_bonesTexture = GL_NONE;
    int m_count = 0;
    glm::mat4 m_projection = glm::mat4 (1.0f);
};
} // namespace WallpaperEngine::Render
