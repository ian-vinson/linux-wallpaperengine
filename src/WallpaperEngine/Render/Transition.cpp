#include "Transition.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <random>
#include <stdexcept>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/RenderContext.h"
#include "WallpaperEngine/Render/Shaders/HlslStage.h"
#include "WallpaperEngine/Render/TextureProvider.h"

namespace WallpaperEngine::Render {
using Shaders::HlslStage;

namespace {
    constexpr size_t EFFECT_BRICKS = 16;
    constexpr size_t EFFECT_GLASS = 23;
    constexpr std::chrono::milliseconds LONGEST { 10000 };
    constexpr size_t GLASS_PIECES = 90;
    constexpr float GLASS_THICKNESS = 0.02f;
    /** How far away the screen is, for things that turn in space. It's 2 high */
    constexpr float CAMERA_DISTANCE = 2.0f;

    GLuint makeTexture (const glm::ivec2& size, const GLint filter) {
	GLuint texture = 0;
	glGenTextures (1, &texture);
	glBindTexture (GL_TEXTURE_2D, texture);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, size.x, size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return texture;
    }

    GLuint makeFramebuffer (const GLuint texture) {
	GLuint framebuffer = 0;
	glGenFramebuffers (1, &framebuffer);
	glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	return framebuffer;
    }

    void attachShader (const GLuint program, const GLenum type, const std::string& source) {
	const GLuint shader = glCreateShader (type);
	const char* text = source.c_str ();
	glShaderSource (shader, 1, &text, nullptr);
	glCompileShader (shader);

	GLint compiled = GL_FALSE;
	glGetShaderiv (shader, GL_COMPILE_STATUS, &compiled);
	if (compiled == GL_FALSE) {
	    std::array<char, 1024> log {};
	    glGetShaderInfoLog (shader, log.size () - 1, nullptr, log.data ());
	    glDeleteShader (shader);
	    throw std::runtime_error (std::string ("Cannot compile the transition: ") + log.data ());
	}

	// it goes together with the program
	glAttachShader (program, shader);
	glDeleteShader (shader);
    }

    void linkProgram (const GLuint program) {
	glLinkProgram (program);

	GLint linked = GL_FALSE;
	glGetProgramiv (program, GL_LINK_STATUS, &linked);
	if (linked == GL_FALSE) {
	    std::array<char, 1024> log {};
	    glGetProgramInfoLog (program, log.size () - 1, nullptr, log.data ());
	    throw std::runtime_error (std::string ("Cannot link the transition: ") + log.data ());
	}
    }

    /** The part of a convex shape that's on the side of the line the normal points away from */
    std::vector<glm::vec2> cut (const std::vector<glm::vec2>& shape, const glm::vec2& point, const glm::vec2& normal) {
	std::vector<glm::vec2> result;
	for (size_t i = 0; i < shape.size (); i++) {
	    const auto& a = shape[i];
	    const auto& b = shape[(i + 1) % shape.size ()];
	    const float distanceA = glm::dot (a - point, normal);
	    const float distanceB = glm::dot (b - point, normal);

	    if (distanceA <= 0.0f) {
		result.push_back (a);
	    }
	    if ((distanceA < 0.0f && distanceB > 0.0f) || (distanceA > 0.0f && distanceB < 0.0f)) {
		result.push_back (glm::mix (a, b, distanceA / (distanceA - distanceB)));
	    }
	}
	return result;
    }
} // namespace

std::optional<Transition::Settings> Transition::Settings::parse (const nlohmann::json& request) {
    const auto name = request.at ("effect").get<std::string> ();
    const auto found = std::ranges::find (NAMES, name);
    if (found == NAMES.end ()) {
	throw std::invalid_argument ("Unknown transition: " + name);
    }

    Settings result { .effect = static_cast<size_t> (found - NAMES.begin ()) };
    if (request.contains ("duration")) {
	const double duration = request["duration"].get<double> ();
	result.duration = std::chrono::milliseconds (
	    std::lround (std::clamp (duration, 0.0, static_cast<double> (LONGEST.count ())))
	);
    }
    return result.duration.count () > 0 ? std::optional (result) : std::nullopt;
}

Transition::Transition (
    const Settings& settings, const glm::ivec2& size, const RenderContext& context, const Assets::AssetLocator& assets,
    const bool upsideDown
) : m_settings (settings), m_size (glm::max (size, glm::ivec2 (1))), m_upsideDown (upsideDown) {
    std::random_device random;
    std::uniform_real_distribution<float> part (0.0f, 1.0f);
    this->m_hash = part (random);
    this->m_hash2 = part (random);

    try {
	this->m_noise = context.resolveTexture ("util/noise", assets);
	this->m_clouds = context.resolveTexture ("util/clouds_256", assets);
	this->setupProgram (assets, upsideDown);
    } catch (const std::exception& e) {
	sLog.error ("Fading instead of the transition ", NAMES[settings.effect], ": ", e.what ());
	glDeleteProgram (this->m_program);
	this->m_settings.effect = 0;
	try {
	    this->setupFade (upsideDown);
	} catch (...) {
	    this->release ();
	    throw;
	}
    }

    this->m_drawn = makeTexture (this->m_size, GL_LINEAR);
    this->m_drawnFramebuffer = makeFramebuffer (this->m_drawn);
    this->m_picture = makeTexture (this->m_size, GL_LINEAR_MIPMAP_LINEAR);
    this->m_pictureFramebuffer = makeFramebuffer (this->m_picture);

    // the noise repeats, whatever it does in wallpapers
    glGenSamplers (1, &this->m_sampler);
    glSamplerParameteri (this->m_sampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glSamplerParameteri (this->m_sampler, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glSamplerParameteri (this->m_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri (this->m_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    this->setupVertices ();
    if (this->m_settings.effect == EFFECT_GLASS) {
	this->setupPieces ();
    }
}

Transition::~Transition () { this->release (); }

void Transition::release () {
    const std::array textures = { this->m_drawn, this->m_picture, this->m_pieces };
    const std::array framebuffers = { this->m_drawnFramebuffer, this->m_pictureFramebuffer, this->m_piecesFramebuffer };

    glDeleteTextures (textures.size (), textures.data ());
    glDeleteFramebuffers (framebuffers.size (), framebuffers.data ());
    glDeleteRenderbuffers (1, &this->m_piecesDepth);
    glDeleteSamplers (1, &this->m_sampler);
    glDeleteBuffers (1, &this->m_vertexBuffer);
    glDeleteVertexArrays (1, &this->m_vertexArray);
    glDeleteProgram (this->m_program);
    glDeleteProgram (this->m_copyProgram);
}

void Transition::setupProgram (const Assets::AssetLocator& assets, const bool upsideDown) {
    const std::string file = "shaders/HLSL/dx11playlisttransition";
    const std::string define = "#define FADEEFFECT " + std::to_string (this->m_settings.effect) + "\n";
    // everything else is one rectangle, which doesn't need a stage of its own
    const bool isMadeOfPoints = this->m_settings.effect == EFFECT_BRICKS;
    // glass is drawn into a picture of its own first
    const bool flip = upsideDown && this->m_settings.effect != EFFECT_GLASS;

    const auto vertex = HlslStage::translate (
	HlslStage::Type_Vertex, define + assets.readString (file + ".vert"), "lwe_in", "lwe_vertex",
	flip && !isMadeOfPoints
    );
    const auto fragment = HlslStage::translate (
	HlslStage::Type_Fragment, define + assets.readString (file + ".frag"),
	isMadeOfPoints ? "lwe_geometry" : "lwe_vertex", "lwe_color"
    );

    this->m_program = glCreateProgram ();
    attachShader (this->m_program, GL_VERTEX_SHADER, vertex.glsl);
    if (isMadeOfPoints) {
	const auto geometry = HlslStage::translate (
	    HlslStage::Type_Geometry, define + assets.readString (file + ".geom"), "lwe_vertex", "lwe_geometry", flip
	);
	attachShader (this->m_program, GL_GEOMETRY_SHADER, geometry.glsl);
    }
    attachShader (this->m_program, GL_FRAGMENT_SHADER, fragment.glsl);
    linkProgram (this->m_program);

    glUseProgram (this->m_program);
    for (const auto& [name, texture] : fragment.samplers) {
	glUniform1i (glGetUniformLocation (this->m_program, name.c_str ()), texture);
    }
    glUseProgram (0);
}

void Transition::setupFade (const bool upsideDown) {
    this->m_program = glCreateProgram ();
    attachShader (
	this->m_program, GL_VERTEX_SHADER,
	std::string (
	    "#version 330\n"
	    "layout (location = 0) in vec3 position;\n"
	    "layout (location = 1) in vec2 texCoord;\n"
	    "out vec2 place;\n"
	    "void main () { place = texCoord; gl_Position = vec4 (position.x, position.y * "
	) + (upsideDown ? "-1.0" : "1.0")
	    + ", 0.0, 1.0); }"
    );
    attachShader (
	this->m_program, GL_FRAGMENT_SHADER,
	"#version 330\n"
	"struct Values { float g_Progress; };\n"
	"uniform Values lwe;\n"
	"uniform sampler2D picture;\n"
	"in vec2 place;\n"
	"out vec4 color;\n"
	"void main () { color = vec4 (texture (picture, place).rgb, 1.0) * (1.0 - lwe.g_Progress); }"
    );
    linkProgram (this->m_program);
}

void Transition::setupVertices () {
    std::vector<Vertex> vertices;
    if (this->m_settings.effect == EFFECT_GLASS) {
	vertices = breakGlass (
	    std::random_device {}(), static_cast<float> (this->m_size.x) / static_cast<float> (this->m_size.y)
	);
    } else if (this->m_settings.effect == EFFECT_BRICKS) {
	// the shader builds the wall from a single point
	vertices.push_back ({});
	this->m_mode = GL_POINTS;
    } else {
	this->m_mode = GL_TRIANGLE_STRIP;
	for (const auto& corner : { glm::vec2 (-1, -1), glm::vec2 (1, -1), glm::vec2 (-1, 1), glm::vec2 (1, 1) }) {
	    vertices.push_back (
		{ .position = glm::vec3 (corner, 0.0f),
		  .texCoord = { corner.x * 0.5f + 0.5f, 0.5f - corner.y * 0.5f },
		  .center = {},
		  .normal = {} }
	    );
	}
    }

    this->m_vertexCount = static_cast<GLsizei> (vertices.size ());
    glGenVertexArrays (1, &this->m_vertexArray);
    glBindVertexArray (this->m_vertexArray);
    glGenBuffers (1, &this->m_vertexBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_vertexBuffer);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (vertices.size () * sizeof (Vertex)), vertices.data (), GL_STATIC_DRAW
    );

    const auto attribute = [] (const GLuint location, const GLint size, const size_t offset) {
	glEnableVertexAttribArray (location);
	glVertexAttribPointer (
	    location, size, GL_FLOAT, GL_FALSE, sizeof (Vertex), reinterpret_cast<const void*> (offset)
	);
    };
    attribute (0, 3, offsetof (Vertex, position));
    attribute (1, 2, offsetof (Vertex, texCoord));
    attribute (2, 3, offsetof (Vertex, center));
    attribute (3, 3, offsetof (Vertex, normal));
}

void Transition::setupPieces () {
    this->m_pieces = makeTexture (this->m_size, GL_LINEAR);
    this->m_piecesFramebuffer = makeFramebuffer (this->m_pieces);
    glGenRenderbuffers (1, &this->m_piecesDepth);
    glBindRenderbuffer (GL_RENDERBUFFER, this->m_piecesDepth);
    glRenderbufferStorage (GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, this->m_size.x, this->m_size.y);
    glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, this->m_piecesDepth);

    // one triangle that is bigger than the screen
    this->m_copyProgram = glCreateProgram ();
    attachShader (
	this->m_copyProgram, GL_VERTEX_SHADER,
	"#version 330\n"
	"uniform bool upsideDown;\n"
	"out vec2 place;\n"
	"void main () {\n"
	"place = vec2 (gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);\n"
	"gl_Position = vec4 (place.x * 2.0 - 1.0, (place.y * 2.0 - 1.0) * (upsideDown ? -1.0 : 1.0), 0.0, 1.0);\n"
	"}"
    );
    attachShader (
	this->m_copyProgram, GL_FRAGMENT_SHADER,
	"#version 330\n"
	"uniform sampler2D picture;\n"
	"in vec2 place;\n"
	"out vec4 color;\n"
	"void main () { color = texture (picture, place); }"
    );
    linkProgram (this->m_copyProgram);
}

std::vector<Transition::Vertex> Transition::breakGlass (const uint32_t seed, const float aspectRatio) {
    std::mt19937 random (seed);
    std::uniform_real_distribution<float> part (0.0f, 1.0f);
    const glm::vec2 stretch (aspectRatio, 1.0f);

    // every piece is what is closest to one of these points
    std::vector<glm::vec2> points;
    while (points.size () < GLASS_PIECES) {
	const float angle = part (random) * 2.0f * std::numbers::pi_v<float>;
	const float distance = std::pow (part (random), 0.9f) * glm::length (stretch);
	const glm::vec2 point = glm::vec2 (std::cos (angle), std::sin (angle)) * distance;
	if (std::abs (point.x) < stretch.x && std::abs (point.y) < stretch.y) {
	    points.push_back (point);
	}
    }

    std::vector<Vertex> result;
    for (const auto& point : points) {
	std::vector<glm::vec2> shape = { -stretch, { stretch.x, -stretch.y }, stretch, { -stretch.x, stretch.y } };
	for (const auto& other : points) {
	    if (other != point) {
		shape = cut (shape, (point + other) * 0.5f, other - point);
	    }
	}
	if (shape.size () < 3) {
	    continue;
	}

	glm::vec2 middle (0.0f);
	for (const auto& corner : shape) {
	    middle += corner / static_cast<float> (shape.size ());
	}

	const glm::vec3 center (middle / stretch, 0.0f);
	const auto add = [&] (const glm::vec2& corner, const float depth, const glm::vec3& normal) {
	    const glm::vec2 place = corner / stretch;
	    result.push_back (
		{ .position = glm::vec3 (place, -depth),
		  .texCoord = { place.x * 0.5f + 0.5f, 0.5f - place.y * 0.5f },
		  .center = center,
		  .normal = normal }
	    );
	};

	for (size_t i = 0; i < shape.size (); i++) {
	    const auto& a = shape[i];
	    const auto& b = shape[(i + 1) % shape.size ()];
	    const glm::vec3 front (0.0f, 0.0f, 1.0f);
	    // corners go around counterclockwise
	    const glm::vec2 edge = b - a;
	    const glm::vec3 side
		= glm::length (edge) > 0.0f ? glm::vec3 (glm::normalize (glm::vec2 (edge.y, -edge.x)), 0.0f) : front;

	    add (middle, 0.0f, front);
	    add (a, 0.0f, front);
	    add (b, 0.0f, front);
	    add (a, 0.0f, side);
	    add (a, GLASS_THICKNESS, side);
	    add (b, GLASS_THICKNESS, side);
	    add (a, 0.0f, side);
	    add (b, GLASS_THICKNESS, side);
	    add (b, 0.0f, side);
	}
    }
    return result;
}

GLuint Transition::getFramebuffer () const { return this->m_drawnFramebuffer; }

void Transition::takePicture () {
    const auto& size = this->m_size;

    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_drawnFramebuffer);
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_pictureFramebuffer);
    glBlitFramebuffer (
	0, 0, size.x, size.y, 0, this->m_upsideDown ? 0 : size.y, size.x, this->m_upsideDown ? size.y : 0,
	GL_COLOR_BUFFER_BIT, GL_NEAREST
    );
    glBindTexture (GL_TEXTURE_2D, this->m_picture);
    glGenerateMipmap (GL_TEXTURE_2D);
}

bool Transition::isOver () const {
    return this->m_start.has_value ()
	&& std::chrono::steady_clock::now () - *this->m_start >= this->m_settings.duration;
}

void Transition::render (const GLuint framebuffer, const glm::ivec4& viewport) {
    const auto now = std::chrono::steady_clock::now ();
    if (!this->m_start.has_value ()) {
	this->m_start = now;
    }
    const float progress = std::min (
	std::chrono::duration<float> (now - *this->m_start) / std::chrono::duration<float> (this->m_settings.duration),
	1.0f
    );

    glDisable (GL_CULL_FACE);
    glDisable (GL_SCISSOR_TEST);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    if (this->m_settings.effect == EFFECT_GLASS) {
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_piecesFramebuffer);
	glViewport (0, 0, this->m_size.x, this->m_size.y);
	glDepthMask (GL_TRUE);
	constexpr std::array<GLfloat, 4> nothing {};
	constexpr GLfloat farthest = 1.0f;
	glClearBufferfv (GL_COLOR, 0, nothing.data ());
	glClearBufferfv (GL_DEPTH, 0, &farthest);
	glEnable (GL_DEPTH_TEST);
	glDepthFunc (GL_LESS);
	glDisable (GL_BLEND);
	this->draw (progress);
    }

    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
    glViewport (viewport.x, viewport.y, viewport.z, viewport.w);
    glDisable (GL_DEPTH_TEST);
    glEnable (GL_BLEND);
    glBlendEquation (GL_FUNC_ADD);
    // the colors are multiplied already. The screen itself stays solid
    glBlendFuncSeparate (GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);

    if (this->m_settings.effect == EFFECT_GLASS) {
	this->drawPieces ();
    } else {
	this->draw (progress);
    }

    glUseProgram (0);
    glBindVertexArray (0);
}

void Transition::draw (const float progress) const {
    glUseProgram (this->m_program);

    const auto set = [this] (const char* name, const float value) {
	glUniform1f (glGetUniformLocation (this->m_program, name), value);
    };
    set ("lwe.g_Progress", progress);
    set ("lwe.g_Hash", this->m_hash);
    set ("lwe.g_Hash2", this->m_hash2);
    set ("lwe.g_AspectRatio", static_cast<float> (this->m_size.x) / static_cast<float> (this->m_size.y));
    set ("lwe.g_Width", static_cast<float> (this->m_size.x));
    set ("lwe.g_Height", static_cast<float> (this->m_size.y));

    // the screen fills the view exactly, whatever its shape is
    glm::mat4 view (0.0f);
    view[0][0] = view[1][1] = CAMERA_DISTANCE;
    view[2][2] = -1.0f;
    view[2][3] = -1.0f;
    view[3][3] = CAMERA_DISTANCE;
    glUniformMatrix4fv (
	glGetUniformLocation (this->m_program, "lwe.g_ViewProjection"), 1, GL_FALSE, glm::value_ptr (view)
    );

    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, this->m_noise ? this->m_noise->getTextureID (0) : 0);
    glBindSampler (1, this->m_sampler);
    glActiveTexture (GL_TEXTURE2);
    glBindTexture (GL_TEXTURE_2D, this->m_clouds ? this->m_clouds->getTextureID (0) : 0);
    glBindSampler (2, this->m_sampler);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->m_picture);

    glBindVertexArray (this->m_vertexArray);
    glDrawArrays (this->m_mode, 0, this->m_vertexCount);

    // wallpapers don't know about these
    glBindSampler (1, 0);
    glBindSampler (2, 0);
}

void Transition::drawPieces () const {
    // the same size as the screen, so it only has to be copied
    glUseProgram (this->m_copyProgram);
    glUniform1i (glGetUniformLocation (this->m_copyProgram, "upsideDown"), this->m_upsideDown ? 1 : 0);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->m_pieces);
    glBindVertexArray (this->m_vertexArray);
    glDrawArrays (GL_TRIANGLES, 0, 3);
}
} // namespace WallpaperEngine::Render
