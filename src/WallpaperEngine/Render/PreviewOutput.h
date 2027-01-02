#pragma once

#include <GL/glew.h>
#include <cstdint>
#include <glm/vec2.hpp>
#include <string>

namespace WallpaperEngine::Render {
class CFBO;

/**
 * Throwaway, for the editor's prototype: puts every picture of a wallpaper into a file in memory, smaller than the
 * scene. On Wayland another program's window can't be part of Mural's, so the canvas has to get the picture this way.
 *
 * The file has 4096 bytes with the number of finished pictures (64 bits), width and height (32 bits each), and then
 * room for two pictures in BGRA from top to bottom. Picture n is in place n % 2.
 */
class PreviewOutput {
public:
    /** @param description FILE:WIDTHxHEIGHT */
    explicit PreviewOutput (const std::string& description);
    ~PreviewOutput ();

    PreviewOutput (const PreviewOutput&) = delete;
    PreviewOutput& operator= (const PreviewOutput&) = delete;

    void write (const CFBO& picture);

private:
    glm::ivec2 m_size = {};
    std::size_t m_length = 0;
    unsigned char* m_memory = nullptr;
    GLuint m_framebuffer = 0;
    GLuint m_texture = 0;
};
} // namespace WallpaperEngine::Render
