#include "Beams.h"

#include <algorithm>
#include <cmath>
#include <string>

#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CFBO.h"

using namespace WallpaperEngine::Render;
using WallpaperEngine::Data::Model::LightType;

// what the numbers in here mean was measured in the real program, see docs/origin

namespace {
constexpr auto VERTEX = R"(#version 330 core
out vec2 vPlace;
void main () {
    vPlace = vec2 (gl_VertexID & 1, gl_VertexID >> 1);
    gl_Position = vec4 (vPlace * 2.0 - 1.0, 0.0, 1.0);
}
)";

// what is behind something in the scene must not shine over its edges
constexpr auto DEPTH = R"(#version 330 core
uniform sampler2D uDepth;
uniform bool uHasDepth;
uniform mat4 uInverse;
in vec2 vPlace;
out vec4 color;

vec3 unproject (vec2 place, float depth) {
    vec4 point = uInverse * vec4 (vec3 (place, depth) * 2.0 - 1.0, 1.0);
    return point.xyz / point.w;
}
float distanceAt (vec2 place) {
    return length (unproject (place, texture (uDepth, place).r) - unproject (place, 0.0));
}
float weight (float target, vec2 place) {
    if (!uHasDepth) {
        return 1.0;
    }
    float delta = (distanceAt (place) - target) / max (target * 0.02, 0.01);
    return 1.0 / (1.0 + delta * delta);
}
)";

constexpr auto LIGHT = R"(
uniform bool uFlat;
uniform int uType;
uniform vec3 uOrigin;
uniform mat3 uAxes;
uniform vec3 uColor;
uniform float uRadius;
uniform float uDensity;
uniform float uExponent;
uniform vec2 uCone;
uniform float uSlope;
uniform int uSamples;

const int SPOT = 2;
const int DIRECTIONAL = 4;

// keeps the part of the ray where base + slope * t isn't negative
void keep (float base, float slope, inout vec2 range) {
    if (abs (slope) < 1e-9) {
        if (base < 0.0) {
            range.y = range.x - 1.0;
        }
    } else if (slope > 0.0) {
        range.x = max (range.x, -base / slope);
    } else {
        range.y = min (range.y, -base / slope);
    }
}

void main () {
    vec3 start = unproject (vPlace, 0.0);
    vec3 ray = normalize (unproject (vPlace, 1.0) - start);
    vec2 range = vec2 (uFlat ? -1e9 : 0.0, 1e9);

    if (uHasDepth) {
        float depth = texture (uDepth, vPlace).r;
        if (depth < 1.0 || !uFlat) {
            range.y = dot (unproject (vPlace, depth) - start, ray);
        }
    }

    color = vec4 (0.0, 0.0, 0.0, 1.0);

    if (uType == DIRECTIONAL) {
        float distance = clamp (range.y - max (range.x, 0.0), 0.0, uRadius);
        color.rgb = uColor * 0.25 * (1.0 - exp (-uDensity * distance * 0.03));
        return;
    }

    vec3 from = start - uOrigin;

    if (uType == SPOT) {
        vec3 base = from * uAxes;
        vec3 slope = ray * uAxes;
        keep (base.x, slope.x, range);
        keep (uRadius - base.x, -slope.x, range);
        keep (base.x * uSlope - base.y, slope.x * uSlope - slope.y, range);
        keep (base.x * uSlope + base.y, slope.x * uSlope + slope.y, range);
        keep (base.x * uSlope - base.z, slope.x * uSlope - slope.z, range);
        keep (base.x * uSlope + base.z, slope.x * uSlope + slope.z, range);
    } else {
        float middle = -dot (from, ray);
        float beside = length (from + ray * middle);
        if (beside >= uRadius) {
            return;
        }
        float half_ = sqrt (uRadius * uRadius - beside * beside);
        range = vec2 (max (range.x, middle - half_), min (range.y, middle + half_));
    }

    if (range.y <= range.x) {
        return;
    }

    float light = 0.0;
    float step_ = (range.y - range.x) / float (uSamples + 1);
    for (int i = 1; i <= uSamples; i++) {
        vec3 delta = from + ray * (range.x + step_ * float (i));
        float here = pow (clamp (1.0 - length (delta) / uRadius, 0.0, 1.0), uExponent);
        if (uType == SPOT) {
            here *= smoothstep (uCone.y, uCone.x, dot (normalize (delta), uAxes[0]));
        }
        light += here;
    }

    float thickness = (range.y - range.x) / uRadius * (uType == SPOT ? 1.0 : 0.5);
    color.rgb = uColor * 0.25 * (1.0 - exp (-uDensity * thickness)) * light / float (uSamples);
}
)";

constexpr auto BLUR = R"(
uniform sampler2D uLight;
uniform vec2 uStep;
void main () {
    float target = uHasDepth ? distanceAt (vPlace) : 0.0;
    vec4 sum = vec4 (0.0);
    for (int i = -1; i <= 1; i++) {
        vec2 place = vPlace + uStep * float (i);
        float part = (i == 0 ? 0.5 : 0.25) * weight (target, place);
        sum += vec4 (texture (uLight, place).rgb, 1.0) * part;
    }
    color = vec4 (sum.rgb / max (sum.a, 1e-5), 1.0);
}
)";

constexpr auto COMBINE = R"(
uniform sampler2D uLight;
void main () {
    vec3 light;
    if (uHasDepth) {
        vec2 size = vec2 (textureSize (uLight, 0));
        vec2 place = vPlace * size - 0.5;
        vec2 part = fract (place);
        float target = distanceAt (vPlace);
        vec4 sum = vec4 (0.0);
        for (int i = 0; i < 4; i++) {
            vec2 corner = vec2 (i & 1, i >> 1);
            vec2 other = clamp ((floor (place) + corner + 0.5) / size, 0.5 / size, 1.0 - 0.5 / size);
            vec2 near = mix (1.0 - part, part, corner);
            sum += vec4 (texture (uLight, other).rgb, 1.0) * near.x * near.y * weight (target, other);
        }
        light = sum.rgb / max (sum.a, 1e-5);
    } else {
        light = texture (uLight, vPlace).rgb;
    }
    float most = max (light.r, max (light.g, light.b));
    color = vec4 (light / max (most, 1e-4), 1.0 - exp (-most));
}
)";

GLuint build (const char* fragmentSource) {
    const std::string whole = std::string (DEPTH) + fragmentSource;
    const GLuint program = glCreateProgram ();

    for (const auto& [type, source] :
	 { std::pair { GL_VERTEX_SHADER, VERTEX }, std::pair { GL_FRAGMENT_SHADER, whole.c_str () } }) {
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
	sLog.error ("Cannot build a shader for the beams of lights: ", log);
    }
    return program;
}
} // namespace

Beams::Beams () : m_light (build (LIGHT)), m_blur (build (BLUR)), m_combine (build (COMBINE)) {
    glGenVertexArrays (1, &this->m_vertices);
    glGenFramebuffers (2, this->m_framebuffers);
    glGenTextures (2, this->m_textures);
}

Beams::~Beams () {
    glDeleteProgram (this->m_light);
    glDeleteProgram (this->m_blur);
    glDeleteProgram (this->m_combine);
    glDeleteVertexArrays (1, &this->m_vertices);
    glDeleteFramebuffers (2, this->m_framebuffers);
    glDeleteTextures (2, this->m_textures);
}

bool Beams::isVisible (const LightState& light) {
    const bool hasBeams
	= light.type == LightType::Point || light.type == LightType::Spot || light.type == LightType::Directional;
    const bool reaches = light.type == LightType::Directional || light.radius > 0.0f;
    return light.castVolumetrics && hasBeams && reaches && light.density > 0.0f
	&& glm::any (glm::greaterThan (light.color, glm::vec3 (0.0f)));
}

void Beams::resize (const glm::ivec2& size) {
    if (this->m_size == size) {
	return;
    }
    this->m_size = size;

    for (int i = 0; i < 2; i++) {
	glBindTexture (GL_TEXTURE_2D, this->m_textures[i]);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA16F, size.x, size.y, 0, GL_RGBA, GL_FLOAT, nullptr);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffers[i]);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_textures[i], 0);
    }
}

void Beams::draw (const LightState& light, const CFBO& scene, const glm::mat4& viewProjection, const bool flat) {
    GLint previousVertices = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previousVertices);

    const glm::ivec2 full (scene.getRealWidth (), scene.getRealHeight ());
    glActiveTexture (GL_TEXTURE0);
    this->resize (glm::max (full / 4, glm::ivec2 (1)));

    const glm::mat4 inverse = glm::inverse (viewProjection);
    const GLuint depth = scene.getDepthbuffer ();
    const auto use = [&] (const GLuint program, const GLuint texture) {
	glUseProgram (program);
	glUniform1i (glGetUniformLocation (program, "uLight"), 0);
	glUniform1i (glGetUniformLocation (program, "uDepth"), 1);
	glUniform1i (glGetUniformLocation (program, "uHasDepth"), depth != GL_NONE);
	glUniformMatrix4fv (glGetUniformLocation (program, "uInverse"), 1, GL_FALSE, glm::value_ptr (inverse));
	glActiveTexture (GL_TEXTURE1);
	glBindTexture (GL_TEXTURE_2D, depth);
	glActiveTexture (GL_TEXTURE0);
	glBindTexture (GL_TEXTURE_2D, texture);
    };
    const auto number = [this] (const char* name) { return glGetUniformLocation (this->m_light, name); };

    glDisable (GL_BLEND);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDepthMask (false);
    glColorMask (true, true, true, true);
    glBindVertexArray (this->m_vertices);
    glViewport (0, 0, this->m_size.x, this->m_size.y);

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffers[0]);
    use (this->m_light, GL_NONE);

    const auto axis = [&light] (const int i) {
	const glm::vec3 direction = light.world[i];
	const float length = glm::length (direction);
	return length > 0.0f ? direction / length : direction;
    };
    const glm::mat3 axes (axis (0), axis (1), axis (2));
    const float outer = std::clamp (light.outerCone, 0.1f, 89.0f);
    const float cosOuter = std::cos (glm::radians (outer));
    const float cosInner = std::max (std::cos (glm::radians (light.innerCone)), cosOuter + 1e-5f);

    glUniform1i (number ("uFlat"), flat);
    glUniform1i (number ("uType"), static_cast<int> (light.type));
    glUniform3fv (number ("uOrigin"), 1, glm::value_ptr (light.world[3]));
    glUniformMatrix3fv (number ("uAxes"), 1, GL_FALSE, glm::value_ptr (axes));
    glUniform3fv (number ("uColor"), 1, glm::value_ptr (light.color * 0.5f));
    glUniform1f (number ("uRadius"), light.type == LightType::Directional ? DirectionalDistance : light.radius);
    glUniform1f (number ("uDensity"), light.density);
    glUniform1f (number ("uExponent"), light.volumetricsExponent);
    glUniform2f (number ("uCone"), cosInner, cosOuter);
    glUniform1f (number ("uSlope"), std::tan (glm::radians (outer)) * 0.99f);
    glUniform1i (number ("uSamples"), light.castShadow ? 48 : 8);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);

    for (int i = 0; i < 2; i++) {
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffers[1 - i]);
	use (this->m_blur, this->m_textures[i]);
	const glm::vec2 step = (i == 0 ? glm::vec2 (1.0f, 0.0f) : glm::vec2 (0.0f, 1.0f)) / glm::vec2 (this->m_size);
	glUniform2fv (glGetUniformLocation (this->m_blur, "uStep"), 1, glm::value_ptr (step));
	glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
    }

    glBindFramebuffer (GL_FRAMEBUFFER, scene.getFramebuffer ());
    glViewport (0, 0, full.x, full.y);
    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask (true, true, true, false);
    use (this->m_combine, this->m_textures[0]);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);

    glColorMask (true, true, true, true);
    glDisable (GL_BLEND);
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, GL_NONE);
    glActiveTexture (GL_TEXTURE0);
    glBindVertexArray (previousVertices);
    glUseProgram (0);
}
