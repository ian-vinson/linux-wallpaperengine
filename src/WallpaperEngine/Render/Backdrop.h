#pragma once

#include <GL/glew.h>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

namespace WallpaperEngine::Render {
/** Fills the buffer of a layer with what is behind the layer in the scene, without any opacity */
class Backdrop final {
public:
    Backdrop ();
    ~Backdrop ();
    Backdrop (const Backdrop&) = delete;
    Backdrop& operator= (const Backdrop&) = delete;

    /**
     * Draws over the whole framebuffer that is bound
     *
     * @param scene The texture with the scene so far
     * @param area Left, bottom, right and top of the layer in the scene
     * @param projection From there to the screen
     * @param color Blended over it, with its opacity
     */
    void draw (GLuint scene, const glm::vec4& area, const glm::mat4& projection, const glm::vec4& color) const;

private:
    GLuint m_program = GL_NONE;
    GLuint m_vertices = GL_NONE;
};
} // namespace WallpaperEngine::Render
