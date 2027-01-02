#pragma once

#include <GL/glew.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <glm/vec2.hpp>
#include <vector>

namespace WallpaperEngine::Render {
class CWallpaper;

/**
 * Keeps the newest picture of a wallpaper in a file, for editors. On Wayland a window can't be part of another
 * program's window, so an editor draws the picture itself. The file is described in docs/CONTROL_SOCKET.md.
 */
class PreviewOutput {
public:
    static constexpr glm::ivec2 LARGEST = { 3840, 2160 };

    explicit PreviewOutput (const std::filesystem::path& file);
    ~PreviewOutput ();

    PreviewOutput (const PreviewOutput&) = delete;
    PreviewOutput& operator= (const PreviewOutput&) = delete;

    /** @return Whether pictures can have this size. They do from the next one on */
    bool resize (const glm::ivec2& size);
    /** Keeps all of the wallpaper, with the colors somebody chose for it, but not where it is on the screen */
    void write (const CWallpaper& wallpaper);

private:
    /** Something to draw in, with its texture */
    struct Target {
	glm::ivec2 size = {};
	GLuint framebuffer = 0;
	GLuint texture = 0;
    };

    static Target makeTarget (const glm::ivec2& size);
    void forgetTargets ();
    void prepareTargets (const glm::ivec2& from);

    glm::ivec2 m_size = { 1280, 720 };
    glm::ivec2 m_from = {};
    /** From the largest to the size of the preview. Each has at least half the size of the one before */
    std::vector<Target> m_targets = {};
    /** As large as the last of them, with the colors */
    Target m_final = {};
    std::size_t m_length = 0;
    unsigned char* m_memory = nullptr;
};
} // namespace WallpaperEngine::Render
