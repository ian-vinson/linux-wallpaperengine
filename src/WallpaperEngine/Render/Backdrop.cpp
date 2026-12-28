#include "Backdrop.h"

#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render;

namespace {
constexpr auto VERTEX = R"(#version 330 core
uniform vec4 uArea;
uniform mat4 uProjection;
out vec3 vScreen;
void main () {
    vec2 corner = vec2 (gl_VertexID & 1, gl_VertexID >> 1);
    vScreen = (uProjection * vec4 (mix (uArea.xy, uArea.zw, corner), 0.0, 1.0)).xyw;
    gl_Position = vec4 (corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr auto FRAGMENT = R"(#version 330 core
uniform sampler2D uScene;
uniform vec4 uColor;
in vec3 vScreen;
out vec4 color;
void main () {
    vec3 behind = texture (uScene, vScreen.xy / vScreen.z * 0.5 + 0.5).rgb;
    color = vec4 (mix (behind, uColor.rgb, uColor.a), uColor.a * uColor.a);
}
)";

GLuint compile (const GLenum type, const char* source) {
    const GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);
    return shader;
}
} // namespace

Backdrop::Backdrop () {
    const GLuint vertex = compile (GL_VERTEX_SHADER, VERTEX);
    const GLuint fragment = compile (GL_FRAGMENT_SHADER, FRAGMENT);
    this->m_program = glCreateProgram ();
    glAttachShader (this->m_program, vertex);
    glAttachShader (this->m_program, fragment);
    glLinkProgram (this->m_program);
    glDeleteShader (vertex);
    glDeleteShader (fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv (this->m_program, GL_LINK_STATUS, &linked);
    if (linked == GL_FALSE) {
	sLog.error ("Cannot build the shader for what is behind a text");
    }

    glGenVertexArrays (1, &this->m_vertices);
}

Backdrop::~Backdrop () {
    glDeleteProgram (this->m_program);
    glDeleteVertexArrays (1, &this->m_vertices);
}

void Backdrop::draw (
    const GLuint scene, const glm::vec4& area, const glm::mat4& projection, const glm::vec4& color
) const {
    GLint previous = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previous);

    glUseProgram (this->m_program);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, scene);
    glUniform1i (glGetUniformLocation (this->m_program, "uScene"), 0);
    glUniform4fv (glGetUniformLocation (this->m_program, "uArea"), 1, glm::value_ptr (area));
    glUniform4fv (glGetUniformLocation (this->m_program, "uColor"), 1, glm::value_ptr (color));
    glUniformMatrix4fv (
	glGetUniformLocation (this->m_program, "uProjection"), 1, GL_FALSE, glm::value_ptr (projection)
    );

    glDisable (GL_BLEND);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glBindVertexArray (this->m_vertices);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);

    glBindVertexArray (previous);
    glUseProgram (0);
}
