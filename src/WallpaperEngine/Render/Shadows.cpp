#include "Shadows.h"

#include <algorithm>

#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render;

// what the numbers in here mean was measured in the real program, see docs/origin

namespace {
constexpr auto VERTEX = R"(#version 330 core
layout (location = 0) in vec3 aPosition;
layout (location = 1) in vec2 aTexCoord;
layout (location = 2) in uvec4 aBones;
layout (location = 3) in vec4 aBoneWeights;
uniform mat4 uModel;
uniform mat4 uProjection;
uniform float uBias;
uniform bool uHasBones;
uniform samplerBuffer uBones;
out vec2 vTexCoord;

mat4 bone (uint index) {
    int first = int (index) * 4;
    return mat4 (
        texelFetch (uBones, first), texelFetch (uBones, first + 1), texelFetch (uBones, first + 2),
        texelFetch (uBones, first + 3)
    );
}
void main () {
    vec4 place = vec4 (aPosition, 1.0);
    if (uHasBones) {
        vec4 moved = vec4 (0.0);
        for (int i = 0; i < 4; i++) {
            moved += bone (aBones[i]) * place * aBoneWeights[i];
        }
        place = vec4 (moved.xyz, 1.0);
    }
    vTexCoord = aTexCoord;
    gl_Position = uProjection * uModel * place;
    // what this moves can't be left to glPolygonOffset, its units aren't the same everywhere
    gl_Position.z = (gl_Position.z - uBias) * 2.0 - 1.0;
}
)";

constexpr auto FRAGMENT = R"(#version 330 core
uniform sampler2D uCutout;
uniform bool uHasCutout;
in vec2 vTexCoord;
void main () {
    if (uHasCutout && texture (uCutout, vTexCoord).a < 0.5) {
        discard;
    }
}
)";

/** The squares are a little larger than they have to be */
constexpr float SCALE = 0.9983f;
/** Things only hide what's this much further away, and twice what the depth changes from one point to the next */
constexpr float BIAS = 0.0005f;
constexpr float SLOPE_BIAS = 2.0f;

glm::vec3 axis (const glm::mat4& world, const int index) {
    const glm::vec3 direction = world[index];
    const float length = glm::length (direction);
    return length > 0.0f ? direction / length : direction;
}
} // namespace

Shadows::Shadows () : m_program (glCreateProgram ()) {
    for (const auto& [type, source] :
	 { std::pair { GL_VERTEX_SHADER, VERTEX }, std::pair { GL_FRAGMENT_SHADER, FRAGMENT } }) {
	const GLuint shader = glCreateShader (type);
	glShaderSource (shader, 1, &source, nullptr);
	glCompileShader (shader);
	glAttachShader (this->m_program, shader);
	glDeleteShader (shader);
    }
    glLinkProgram (this->m_program);

    GLint linked = GL_FALSE;
    glGetProgramiv (this->m_program, GL_LINK_STATUS, &linked);
    if (linked == GL_FALSE) {
	char log[1024] = {};
	glGetProgramInfoLog (this->m_program, sizeof (log), nullptr, log);
	sLog.error ("Cannot build the shader for shadows: ", log);
    }

    glGenFramebuffers (1, &this->m_framebuffer);
    glGenTextures (1, &this->m_squares);
    glGenBuffers (1, &this->m_bones);
    glGenTextures (1, &this->m_bonesTexture);
}

Shadows::~Shadows () {
    glDeleteProgram (this->m_program);
    glDeleteFramebuffers (1, &this->m_framebuffer);
    glDeleteTextures (1, &this->m_squares);
    glDeleteTextures (1, &this->m_bonesTexture);
    glDeleteBuffers (1, &this->m_bones);
}

std::array<glm::mat4, Lights::Cascades> Shadows::project (const LightState& light, const glm::mat4& view) {
    const glm::mat4 camera = glm::inverse (view);
    const glm::vec3 eye = camera[3];
    const glm::vec3 forward = -axis (camera, 2);
    const glm::vec3 across = axis (light.world, 2);
    const glm::vec3 up = axis (light.world, 1);
    const glm::vec3 toLight = -axis (light.world, 0);

    std::array<glm::mat4, Lights::Cascades> result = {};
    for (int i = 0; i < Lights::Cascades; i++) {
	// each begins at the camera and is as long as it's wide
	const float width = std::max (light.cascadeDistances[i], 1e-3f);
	const float range = std::max (width * 1.5f, light.cascadeDistances.y * 4.0f);
	const glm::vec3 middle = eye + forward * width * 0.5f;
	// only moves by whole points, or the edges would crawl along with the camera
	const glm::vec2 points
	    = glm::vec2 (glm::dot (middle, across), glm::dot (middle, up)) / width * static_cast<float> (Size);
	const glm::vec2 offset = glm::trunc (points) * 2.0f / static_cast<float> (Size);

	const glm::vec3 x = across * (2.0f / width) * SCALE;
	const glm::vec3 y = up * (2.0f / width) * SCALE;
	const glm::vec3 z = toLight / range;

	result[i] = glm::transpose (
	    glm::mat4 (
		glm::vec4 (x, -offset.x * SCALE), glm::vec4 (y, -offset.y * SCALE),
		glm::vec4 (z, 0.5f - glm::dot (eye, z)), glm::vec4 (0.0f, 0.0f, 0.0f, 1.0f)
	    )
	);
    }
    return result;
}

void Shadows::begin (const int squares) {
    glActiveTexture (GL_TEXTURE0 + TextureUnit);
    glBindTexture (GL_TEXTURE_2D_ARRAY, this->m_squares);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);

    if (this->m_count != squares) {
	this->m_count = squares;
	glTexImage3D (
	    GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, Size, Size, squares, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
	    nullptr
	);
	// shaders get how much of the four closest points is lit
	glTexParameteri (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
	glTexParameteri (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
	glTexParameteri (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glDrawBuffer (GL_NONE);
	glReadBuffer (GL_NONE);
    }
    glActiveTexture (GL_TEXTURE0);

    glViewport (0, 0, Size, Size);
    glDisable (GL_BLEND);
    glDisable (GL_CULL_FACE);
    glEnable (GL_DEPTH_TEST);
    glDepthFunc (GL_GEQUAL);
    glDepthMask (true);
    glEnable (GL_POLYGON_OFFSET_FILL);
    glPolygonOffset (-SLOPE_BIAS, 0.0f);

    glUseProgram (this->m_program);
    glUniform1i (glGetUniformLocation (this->m_program, "uCutout"), 0);
    glUniform1i (glGetUniformLocation (this->m_program, "uBones"), 1);
    glUniform1f (glGetUniformLocation (this->m_program, "uBias"), BIAS);
}

void Shadows::aim (const glm::mat4& projection, const int square) {
    this->m_projection = projection;
    glFramebufferTextureLayer (GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, this->m_squares, 0, square);
    glClearDepth (0.0);
    glClear (GL_DEPTH_BUFFER_BIT);
    glClearDepth (1.0);
}

void Shadows::use (const glm::mat4& model, const GLuint cutout, const std::vector<glm::mat4x3>& bones) {
    const auto place = [this] (const char* name) { return glGetUniformLocation (this->m_program, name); };

    glUniformMatrix4fv (place ("uModel"), 1, GL_FALSE, glm::value_ptr (model));
    glUniformMatrix4fv (place ("uProjection"), 1, GL_FALSE, glm::value_ptr (this->m_projection));
    glUniform1i (place ("uHasCutout"), cutout != GL_NONE);
    glUniform1i (place ("uHasBones"), !bones.empty ());
    glBindTexture (GL_TEXTURE_2D, cutout);

    if (!bones.empty ()) {
	const std::vector<glm::mat4> whole (bones.begin (), bones.end ());
	glBindBuffer (GL_TEXTURE_BUFFER, this->m_bones);
	glBufferData (
	    GL_TEXTURE_BUFFER, static_cast<GLsizeiptr> (whole.size () * sizeof (glm::mat4)), whole.data (),
	    GL_STREAM_DRAW
	);
	glBindBuffer (GL_TEXTURE_BUFFER, GL_NONE);
	glActiveTexture (GL_TEXTURE1);
	glBindTexture (GL_TEXTURE_BUFFER, this->m_bonesTexture);
	glTexBuffer (GL_TEXTURE_BUFFER, GL_RGBA32F, this->m_bones);
	glActiveTexture (GL_TEXTURE0);
    }
}

void Shadows::end () {
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_BUFFER, GL_NONE);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, GL_NONE);
    glDisable (GL_POLYGON_OFFSET_FILL);
    glDisable (GL_DEPTH_TEST);
    glDepthFunc (GL_LEQUAL);
    glUseProgram (0);
}
