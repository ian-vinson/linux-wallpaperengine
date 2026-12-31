#pragma once

#include <vector>

#include <GL/glew.h>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace WallpaperEngine::Render {
class CFBO;

/** Bright things shine on everything around them: the bloom of a scene, and another one for what is brighter than white
 */
class Glow final {
public:
    struct Settings {
	float strength = 2.0f;
	float threshold = 1.0f;
	float feather = 0.1f;
	float scatter = 1.619f;
	int iterations = 8;
	glm::vec3 tint = glm::vec3 (1.0f);
    };

    static constexpr int MaxIterations = 8;

    Glow ();
    ~Glow ();
    Glow (const Glow&) = delete;
    Glow& operator= (const Glow&) = delete;

    /** The more pictures are added up, the weaker each has to be */
    [[nodiscard]] static float strengthOf (const Settings& settings);
    /** Threshold, start of the soft part, its width and its factor */
    [[nodiscard]] static glm::vec4 blendOf (const Settings& settings);

    /**
     * Adds the glow of scenes with HDR to the picture, nothing in it is brighter than white after that
     *
     * @param screen How many pixels of the screen the picture takes, that's what decides how far it reaches
     */
    void draw (const Settings& settings, const CFBO& scene, const glm::ivec2& screen);
    /** Adds the bloom of other scenes, only these three settings count */
    void
    drawPlain (float strength, float threshold, const glm::vec3& tint, const CFBO& scene, const glm::ivec2& screen);

private:
    struct Level {
	GLuint framebuffer = GL_NONE;
	GLuint texture = GL_NONE;
	glm::ivec2 size = {};
    };

    /** @param format How the pictures keep their colors: the plain bloom can't have more than white in them */
    void resize (const std::vector<glm::ivec2>& sizes, GLint format);
    void begin ();
    void end () const;
    /** @param framebuffer The picture gets smaller or bigger to fit into this one */
    void pass (
	GLuint program, GLuint picture, GLuint framebuffer, const glm::ivec2& size, const glm::vec2& step, float factor
    ) const;
    void clear ();

    GLuint m_bright = GL_NONE;
    GLuint m_copy = GL_NONE;
    GLuint m_smooth = GL_NONE;
    GLuint m_white = GL_NONE;
    GLuint m_plainBright = GL_NONE;
    GLuint m_plainBlur = GL_NONE;
    GLuint m_vertices = GL_NONE;
    std::vector<Level> m_levels = {};
    GLint m_format = 0;
    GLint m_previousVertices = 0;
};
} // namespace WallpaperEngine::Render
