#include "Glow.h"

#include <algorithm>
#include <cmath>
#include <string>

#include <glm/common.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CFBO.h"

using namespace WallpaperEngine::Render;

// the steps and their numbers were measured in the real program, see docs/origin

namespace {
constexpr auto VERTEX = R"(#version 330 core
out vec2 vPlace;
void main () {
    vPlace = vec2 (gl_VertexID & 1, gl_VertexID >> 1);
    gl_Position = vec4 (vPlace * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr auto CORNERS = R"(#version 330 core
uniform sampler2D uPicture;
uniform vec2 uStep;
uniform float uFactor;
in vec2 vPlace;
out vec4 color;

vec3 at (vec2 place);

vec3 corners () {
    return 0.25 * (at (vPlace + uStep) + at (vPlace - uStep) + at (vPlace + vec2 (uStep.x, -uStep.y))
	+ at (vPlace + vec2 (-uStep.x, uStep.y)));
}
)";

constexpr auto PLAIN = R"(
vec3 at (vec2 place) { return texture (uPicture, place).rgb; }
)";

// a cubic B-spline out of four reads between the pixels
constexpr auto SMOOTH = R"(
vec3 at (vec2 place) {
    vec2 size = vec2 (textureSize (uPicture, 0));
    vec2 pixel = place * size - 0.5;
    vec2 part = fract (pixel);
    pixel = floor (pixel) + 0.5;

    vec2 rest = 1.0 - part;
    vec2 w0 = rest * rest * rest / 6.0;
    vec2 w1 = (4.0 - 6.0 * part * part + 3.0 * part * part * part) / 6.0;
    vec2 w3 = part * part * part / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;

    vec2 low = w0 + w1;
    vec2 high = w2 + w3;
    vec2 first = (pixel - 1.0 + w1 / low) / size;
    vec2 second = (pixel + 1.0 + w3 / high) / size;

    return low.y * (low.x * texture (uPicture, first).rgb + high.x * texture (uPicture, vec2 (second.x, first.y)).rgb)
	+ high.y * (low.x * texture (uPicture, vec2 (first.x, second.y)).rgb + high.x * texture (uPicture, second).rgb);
}
)";

constexpr auto COPY = R"(
void main () {
    color = vec4 (corners () * uFactor, 1.0);
}
)";

constexpr auto BRIGHT = R"(
uniform vec4 uBlend;
uniform vec3 uTint;
void main () {
    vec3 light = max (corners (), vec3 (0.0));
    float most = max (light.r, max (light.g, light.b));
    float soft = clamp (most - uBlend.y, 0.0, uBlend.z);
    float part = max (soft * soft * uBlend.w, most - uBlend.x) / max (most, 1e-5);
    color = vec4 (light * part * uFactor * uTint, 1.0);
}
)";

// the colors get stronger too
constexpr auto PLAIN_BRIGHT = R"(
uniform float uThreshold;
uniform vec3 uTint;
void main () {
    vec3 light = corners ();
    light *= clamp (max (light.r, max (light.g, light.b)) - uThreshold, 0.0, 1.0);
    light = 2.0 * light - dot (vec3 (0.2989, 0.5870, 0.1140), light);
    color = vec4 (max (light * uFactor * uTint, vec3 (0.0)), 1.0);
}
)";

// a bell curve over 13 pixels
constexpr auto PLAIN_BLUR = R"(
void main () {
    const float parts[7] = float[] (0.171834, 0.156756, 0.119007, 0.075189, 0.039533, 0.017298, 0.006299);
    vec3 sum = at (vPlace) * parts[0];
    for (int i = 1; i < 7; i++) {
	sum += (at (vPlace - uStep * float (i)) + at (vPlace + uStep * float (i))) * parts[i];
    }
    color = vec4 (sum, 1.0);
}
)";

constexpr auto WHITE = R"(#version 330 core
out vec4 color;
void main () {
    color = vec4 (1.0);
}
)";

GLuint build (const std::string& fragmentSource) {
    const GLuint program = glCreateProgram ();

    for (const auto& [type, source] :
	 { std::pair { GL_VERTEX_SHADER, VERTEX }, std::pair { GL_FRAGMENT_SHADER, fragmentSource.c_str () } }) {
	const GLuint shader = glCreateShader (type);
	glShaderSource (shader, 1, &source, nullptr);
	glCompileShader (shader);
	glAttachShader (program, shader);
	glDeleteShader (shader);
    }
    glLinkProgram (program);

    GLint linked = GL_FALSE;
    glGetProgramiv (program, GL_LINK_STATUS, &linked);
    if (linked == GL_FALSE) {
	char log[1024] = {};
	glGetProgramInfoLog (program, sizeof (log), nullptr, log);
	sLog.error ("Cannot build a shader for the glow: ", log);
    }
    return program;
}
} // namespace

Glow::Glow () :
    m_bright (build (std::string (CORNERS) + PLAIN + BRIGHT)), m_copy (build (std::string (CORNERS) + PLAIN + COPY)),
    m_smooth (build (std::string (CORNERS) + SMOOTH + COPY)), m_white (build (WHITE)),
    m_plainBright (build (std::string (CORNERS) + PLAIN + PLAIN_BRIGHT)),
    m_plainBlur (build (std::string (CORNERS) + PLAIN + PLAIN_BLUR)) {
    glGenVertexArrays (1, &this->m_vertices);
}

Glow::~Glow () {
    this->clear ();
    glDeleteProgram (this->m_bright);
    glDeleteProgram (this->m_copy);
    glDeleteProgram (this->m_smooth);
    glDeleteProgram (this->m_white);
    glDeleteProgram (this->m_plainBright);
    glDeleteProgram (this->m_plainBlur);
    glDeleteVertexArrays (1, &this->m_vertices);
}

float Glow::strengthOf (const Settings& settings) {
    const int more = std::clamp (settings.iterations, 1, MaxIterations) - 2;
    return settings.strength / (1.0f + std::pow (settings.scatter, static_cast<float> (std::max (more, 0))));
}

glm::vec4 Glow::blendOf (const Settings& settings) {
    const float knee = settings.threshold * settings.feather;
    return { settings.threshold, settings.threshold - knee, knee * 2.0f, 0.25f / (knee + 1e-5f) };
}

void Glow::clear () {
    for (const auto& level : this->m_levels) {
	glDeleteFramebuffers (1, &level.framebuffer);
	glDeleteTextures (1, &level.texture);
    }
    this->m_levels.clear ();
}

void Glow::resize (const std::vector<glm::ivec2>& sizes, const GLint format) {
    if (this->m_format == format && std::ranges::equal (sizes, this->m_levels, {}, {}, &Level::size)) {
	return;
    }
    this->clear ();
    this->m_format = format;

    for (const auto& size : sizes) {
	auto& level = this->m_levels.emplace_back ();
	level.size = size;
	glGenTextures (1, &level.texture);
	glBindTexture (GL_TEXTURE_2D, level.texture);
	glTexImage2D (GL_TEXTURE_2D, 0, format, size.x, size.y, 0, GL_RGBA, GL_FLOAT, nullptr);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glGenFramebuffers (1, &level.framebuffer);
	glBindFramebuffer (GL_FRAMEBUFFER, level.framebuffer);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, level.texture, 0);
    }
}

void Glow::begin () {
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &this->m_previousVertices);
    glActiveTexture (GL_TEXTURE0);
    glDisable (GL_BLEND);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDepthMask (false);
    glColorMask (true, true, true, true);
    glBlendFunc (GL_ONE, GL_ONE);
    glBindVertexArray (this->m_vertices);
}

void Glow::end () const {
    glColorMask (true, true, true, true);
    glDisable (GL_BLEND);
    glBindTexture (GL_TEXTURE_2D, GL_NONE);
    glBindVertexArray (this->m_previousVertices);
    glUseProgram (0);
}

void Glow::pass (
    const GLuint program, const GLuint picture, const GLuint framebuffer, const glm::ivec2& size, const glm::vec2& step,
    const float factor
) const {
    glUseProgram (program);
    glUniform1i (glGetUniformLocation (program, "uPicture"), 0);
    glUniform2fv (glGetUniformLocation (program, "uStep"), 1, glm::value_ptr (step));
    glUniform1f (glGetUniformLocation (program, "uFactor"), factor);
    glBindTexture (GL_TEXTURE_2D, picture);
    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
    glViewport (0, 0, size.x, size.y);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
}

void Glow::draw (const Settings& settings, const CFBO& scene, const glm::ivec2& screen) {
    const glm::ivec2 full (scene.getRealWidth (), scene.getRealHeight ());
    const int count = std::clamp (settings.iterations, 1, MaxIterations);

    this->begin ();
    std::vector<glm::ivec2> sizes;
    for (glm::ivec2 size = screen; static_cast<int> (sizes.size ()) < count;) {
	sizes.push_back (size = glm::max (size / 2, glm::ivec2 (1)));
    }
    this->resize (sizes, GL_RGBA16F);

    glUseProgram (this->m_bright);
    glUniform4fv (glGetUniformLocation (this->m_bright, "uBlend"), 1, glm::value_ptr (blendOf (settings)));
    glUniform3fv (glGetUniformLocation (this->m_bright, "uTint"), 1, glm::value_ptr (settings.tint));

    // down: always a whole pixel of the bigger picture to each side
    const auto& levels = this->m_levels;
    this->pass (
	this->m_bright, scene.getTextureID (0), levels[0].framebuffer, levels[0].size, 1.0f / glm::vec2 (screen),
	strengthOf (settings)
    );
    for (int i = 1; i < count; i++) {
	this->pass (
	    this->m_copy, levels[i - 1].texture, levels[i].framebuffer, levels[i].size,
	    1.0f / glm::vec2 (levels[i - 1].size), 1.0f
	);
    }

    // and up again: half a pixel of the smaller one, and the two smallest are smoother
    glEnable (GL_BLEND);
    for (int i = count - 1; i > 0; i--) {
	this->pass (
	    i >= count - 2 ? this->m_smooth : this->m_copy, levels[i].texture, levels[i - 1].framebuffer,
	    levels[i - 1].size, 0.5f / glm::vec2 (levels[i].size), settings.scatter
	);
    }

    glColorMask (true, true, true, false);
    this->pass (this->m_copy, levels[0].texture, scene.getFramebuffer (), full, 1.0f / glm::vec2 (screen), 1.0f);

    // the screen can't show more, and it must not count when the picture is made smaller
    glBlendEquation (GL_MIN);
    glUseProgram (this->m_white);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
    glBlendEquation (GL_FUNC_ADD);
    this->end ();
}

void Glow::drawPlain (
    const float strength, const float threshold, const glm::vec3& tint, const CFBO& scene, const glm::ivec2& screen
) {
    const glm::ivec2 full (scene.getRealWidth (), scene.getRealHeight ());
    const glm::ivec2 quarter = glm::max (screen / 4, glm::ivec2 (1));
    const glm::ivec2 eighth = glm::max (screen / 8, glm::ivec2 (1));
    const glm::vec2 pixel = 1.0f / glm::vec2 (screen);

    this->begin ();
    this->resize ({ quarter, eighth, eighth }, GL_RGBA8);

    glUseProgram (this->m_plainBright);
    glUniform1f (glGetUniformLocation (this->m_plainBright, "uThreshold"), threshold);
    glUniform3fv (glGetUniformLocation (this->m_plainBright, "uTint"), 1, glm::value_ptr (tint));

    const auto& levels = this->m_levels;
    this->pass (this->m_plainBright, scene.getTextureID (0), levels[0].framebuffer, quarter, pixel, strength);
    this->pass (this->m_plainBlur, levels[0].texture, levels[1].framebuffer, eighth, { pixel.x * 8.0f, 0.0f }, 1.0f);
    this->pass (this->m_plainBlur, levels[1].texture, levels[2].framebuffer, eighth, { 0.0f, pixel.y * 8.0f }, 1.0f);

    glEnable (GL_BLEND);
    glColorMask (true, true, true, false);
    this->pass (this->m_copy, levels[2].texture, scene.getFramebuffer (), full, glm::vec2 (0.0f), 1.0f);
    this->end ();
}
