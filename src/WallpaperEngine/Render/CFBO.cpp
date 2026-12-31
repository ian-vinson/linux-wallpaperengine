#include "CFBO.h"

#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <utility>

using namespace WallpaperEngine::Render;

namespace {
GLint internalFormat (const TextureFormat format) {
    switch (format) {
	case TextureFormat_R8:
	    return GL_R8;
	case TextureFormat_RG88:
	    return GL_RG8;
	case TextureFormat_R16f:
	    return GL_R16F;
	case TextureFormat_RG1616f:
	    return GL_RG16F;
	case TextureFormat_RGB161616f:
	case TextureFormat_RGBA16161616f:
	    return GL_RGBA16F;
	default:
	    return GL_RGBA8;
    }
}
} // namespace

namespace {
/** Layers can be smaller than a pixel or bigger than the graphics card allows, that must not end the whole scene */
uint32_t possibleSize (const uint32_t size) {
    static const auto most = [] {
	GLint value = 0;
	glGetIntegerv (GL_MAX_TEXTURE_SIZE, &value);
	return static_cast<uint32_t> (std::max (value, 1024));
    }();

    return std::clamp (size, 1u, most);
}
} // namespace

CFBO::CFBO (
    std::string name, const TextureFormat format, const uint32_t flags, const float scale, uint32_t realWidth,
    uint32_t realHeight, uint32_t textureWidth, uint32_t textureHeight, const glm::vec4& clearColor
) : m_scale (scale), m_name (std::move (name)), m_format (format), m_flags (flags), m_clearColor (clearColor) {
    for (auto* size : { &realWidth, &realHeight, &textureWidth, &textureHeight }) {
	*size = possibleSize (*size);
    }

    // Unlike resize(), this used to leave its own new FBO/texture permanently bound with
    // nothing restoring whatever was bound before -- across many CFBOs built back-to-back
    // during one wallpaper's construction that self-corrects (each ctor rebinds immediately),
    // but it means construction always finishes with some wallpaper's FBO/texture dangling
    // bound into whatever runs next in the process. Save/restore to match resize()'s pattern.
    GLint previousFramebuffer = 0;
    GLint previousTexture = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv (GL_TEXTURE_BINDING_2D, &previousTexture);

    // create an empty texture that'll be free'd so the FBO is transparent
    constexpr GLenum drawBuffers[1] = { GL_COLOR_ATTACHMENT0 };
    // create the main framebuffer
    glGenFramebuffers (1, &this->m_framebuffer);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    // create the main texture
    glGenTextures (1, &this->m_texture);
    // bind the new texture to set settings on it
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    // give OpenGL an empty image
    glTexImage2D (
	GL_TEXTURE_2D, 0, internalFormat (this->m_format), textureWidth, textureHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE,
	nullptr
    );
    // label stuff for debugging
#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_texture, -1, this->m_name.c_str ());
#endif /* DEBUG */
    // set filtering parameters, otherwise the texture is not rendered
    if (flags & TextureFlags_ClampUVs) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else if (flags & TextureFlags_ClampUVsBorder) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    } else {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }

    if (flags & TextureFlags_NoInterpolation) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    } else {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }

    glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);

    // set the texture as the colour attachmend #0
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_texture, 0);
    // finally set the list of draw buffers
    glDrawBuffers (1, drawBuffers);

    // ensure first framebuffer is okay
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	sLog.exception ("Framebuffers are not properly set");
    }

    // Layer framebuffers must start transparent. The scene clear color is often opaque,
    // and using it here makes empty layer areas render as solid rectangles.
    GLfloat previousClearColor[4] = {};
    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
    glClearColor (this->m_clearColor.r, this->m_clearColor.g, this->m_clearColor.b, this->m_clearColor.a);
    glClear (GL_COLOR_BUFFER_BIT);
    glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);

    glBindFramebuffer (GL_FRAMEBUFFER, previousFramebuffer);
    glBindTexture (GL_TEXTURE_2D, previousTexture);

    this->m_resolution = { textureWidth, textureHeight, realWidth, realHeight };

    // create the textureframe entries
    const auto frame = std::make_shared<Frame> ();

    frame->frameNumber = 0;
    frame->frametime = 0;
    frame->height1 = textureHeight;
    frame->height2 = realHeight;
    frame->width1 = textureWidth;
    frame->width2 = realWidth;
    frame->x = 0;
    frame->y = 0;

    this->m_frames.push_back (frame);
}

CFBO::~CFBO () {
    this->deleteSamples ();
    // free opengl texture and framebuffer
    glDeleteTextures (1, &this->m_texture);
    glDeleteFramebuffers (1, &this->m_framebuffer);
    glDeleteTextures (1, &this->m_depthbuffer);
}

void CFBO::copyWithMipmaps (const CFBO& other) {
    this->resize (other.getRealWidth (), other.getRealHeight (), other.getTextureWidth (0), other.getTextureHeight (0));

    GLint previousTexture = 0;
    GLint previousRead = 0;
    glGetIntegerv (GL_TEXTURE_BINDING_2D, &previousTexture);
    glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &previousRead);

    glBindFramebuffer (GL_READ_FRAMEBUFFER, other.m_framebuffer);
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glCopyTexSubImage2D (
	GL_TEXTURE_2D, 0, 0, 0, 0, 0, static_cast<GLsizei> (this->m_resolution.x),
	static_cast<GLsizei> (this->m_resolution.y)
    );
    glGenerateMipmap (GL_TEXTURE_2D);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);

    glBindFramebuffer (GL_READ_FRAMEBUFFER, previousRead);
    glBindTexture (GL_TEXTURE_2D, previousTexture);
}

void CFBO::swap (CFBO& other) {
    std::swap (this->m_framebuffer, other.m_framebuffer);
    std::swap (this->m_texture, other.m_texture);
    std::swap (this->m_depthbuffer, other.m_depthbuffer);
    std::swap (this->m_resolution, other.m_resolution);
    std::swap (this->m_format, other.m_format);
    std::swap (this->m_flags, other.m_flags);
    std::swap (this->m_frames, other.m_frames);
}

void CFBO::addDepthbuffer () {
    GLint previousFramebuffer = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previousFramebuffer);

    GLint previousTexture = 0;
    glGetIntegerv (GL_TEXTURE_BINDING_2D, &previousTexture);

    if (this->m_depthbuffer == GL_NONE) {
	glGenTextures (1, &this->m_depthbuffer);
    }
    glBindTexture (GL_TEXTURE_2D, this->m_depthbuffer);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, static_cast<GLsizei> (this->m_resolution.x),
	static_cast<GLsizei> (this->m_resolution.y), 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr
    );
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture (GL_TEXTURE_2D, previousTexture);

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, this->m_depthbuffer, 0);
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	sLog.exception ("Framebuffers are not properly set");
    }
    glBindFramebuffer (GL_FRAMEBUFFER, previousFramebuffer);
}

void CFBO::beginSamples (const int samples) {
    if (samples <= 1) {
	return;
    }

    const glm::ivec3 wanted
	= { static_cast<int> (this->m_resolution.x), static_cast<int> (this->m_resolution.y), samples };
    if (this->m_samplesSize != wanted) {
	GLint previousFramebuffer = 0;
	GLint previousRenderbuffer = 0;
	glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
	glGetIntegerv (GL_RENDERBUFFER_BINDING, &previousRenderbuffer);

	this->deleteSamples ();
	this->m_samplesSize = wanted;
	glGenFramebuffers (1, &this->m_samplesFramebuffer);
	glGenRenderbuffers (2, this->m_samplesBuffers);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_samplesFramebuffer);

	const auto attach = [&] (const GLuint buffer, const GLint format, const GLenum attachment) {
	    glBindRenderbuffer (GL_RENDERBUFFER, buffer);
	    glRenderbufferStorageMultisample (GL_RENDERBUFFER, samples, format, wanted.x, wanted.y);
	    glFramebufferRenderbuffer (GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, buffer);
	};
	attach (this->m_samplesBuffers[0], internalFormat (this->m_format), GL_COLOR_ATTACHMENT0);
	attach (this->m_samplesBuffers[1], GL_DEPTH_COMPONENT24, GL_DEPTH_ATTACHMENT);
	const bool complete = glCheckFramebufferStatus (GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

	glBindRenderbuffer (GL_RENDERBUFFER, previousRenderbuffer);
	glBindFramebuffer (GL_FRAMEBUFFER, previousFramebuffer);

	if (!complete) {
	    // the size stays, so this isn't tried again for every frame
	    this->deleteSamples ();
	    this->m_samplesSize = wanted;
	    sLog.error ("Cannot draw with ", samples, " samples, edges won't be smooth");
	}
    }
    this->m_drawingSamples = this->m_samplesFramebuffer != GL_NONE;
}

void CFBO::endSamples () {
    if (this->m_drawingSamples) {
	this->resolve (GL_COLOR_BUFFER_BIT);
	this->m_drawingSamples = false;
    }
}

bool CFBO::hasSamples () const { return this->m_drawingSamples; }

void CFBO::markChanged () const { this->m_changed = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT; }

void CFBO::resolve (const GLbitfield what) const {
    if ((this->m_changed & what) == 0) {
	return;
    }
    this->m_changed &= ~what;

    GLint previousRead = 0;
    GLint previousDraw = 0;
    glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    const GLboolean scissor = glIsEnabled (GL_SCISSOR_TEST);

    const int width = this->m_samplesSize.x;
    const int height = this->m_samplesSize.y;
    glDisable (GL_SCISSOR_TEST);
    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_samplesFramebuffer);
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_framebuffer);
    glBlitFramebuffer (0, 0, width, height, 0, 0, width, height, what, GL_NEAREST);

    if (scissor) {
	glEnable (GL_SCISSOR_TEST);
    }
    glBindFramebuffer (GL_READ_FRAMEBUFFER, previousRead);
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, previousDraw);
}

void CFBO::deleteSamples () {
    glDeleteFramebuffers (1, &this->m_samplesFramebuffer);
    glDeleteRenderbuffers (2, this->m_samplesBuffers);
    this->m_samplesFramebuffer = GL_NONE;
    this->m_samplesBuffers[0] = this->m_samplesBuffers[1] = GL_NONE;
    this->m_samplesSize = {};
}

const std::string& CFBO::getName () const { return this->m_name; }

const float& CFBO::getScale () const { return this->m_scale; }

TextureFormat CFBO::getFormat () const { return this->m_format; }

uint32_t CFBO::getFlags () const { return this->m_flags; }

GLuint CFBO::getFramebuffer () const {
    // whoever asks for it is going to draw into it
    this->markChanged ();
    return this->m_drawingSamples ? this->m_samplesFramebuffer : this->m_framebuffer;
}

GLuint CFBO::getDepthbuffer () const {
    if (this->m_drawingSamples && this->m_depthbuffer != GL_NONE) {
	this->resolve (GL_DEPTH_BUFFER_BIT);
    }
    return this->m_depthbuffer;
}

GLuint CFBO::getTextureID (uint32_t imageIndex) const {
    if (this->m_drawingSamples) {
	this->resolve (GL_COLOR_BUFFER_BIT);
    }
    return this->m_texture;
}

uint32_t CFBO::getTextureWidth (uint32_t imageIndex) const { return this->m_resolution.x; }

uint32_t CFBO::getTextureHeight (uint32_t imageIndex) const { return this->m_resolution.y; }

uint32_t CFBO::getRealWidth () const { return this->m_resolution.z; }

uint32_t CFBO::getRealHeight () const { return this->m_resolution.w; }

const std::vector<FrameSharedPtr>& CFBO::getFrames () const { return this->m_frames; }

const glm::vec4* CFBO::getResolution () const { return &this->m_resolution; }

bool CFBO::isAnimated () const { return false; }

uint32_t CFBO::getSpritesheetCols () const {
    return 0; // FBOs don't have spritesheets
}

uint32_t CFBO::getSpritesheetRows () const {
    return 0; // FBOs don't have spritesheets
}

uint32_t CFBO::getSpritesheetFrames () const {
    return 0; // FBOs don't have spritesheets
}

float CFBO::getSpritesheetDuration () const {
    return 0.0f; // FBOs don't have spritesheets
}

void CFBO::resize (uint32_t realWidth, uint32_t realHeight, uint32_t textureWidth, uint32_t textureHeight) {
    for (auto* size : { &realWidth, &realHeight, &textureWidth, &textureHeight }) {
	*size = possibleSize (*size);
    }

    if (this->m_resolution.x == static_cast<float> (textureWidth)
	&& this->m_resolution.y == static_cast<float> (textureHeight)
	&& this->m_resolution.z == static_cast<float> (realWidth)
	&& this->m_resolution.w == static_cast<float> (realHeight)) {
	return;
    }

    // reallocate the existing texture's storage; the texture/framebuffer IDs stay the same, so
    // anyone already holding a shared_ptr<const CFBO> to this object sees the new size/contents
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexImage2D (
	GL_TEXTURE_2D, 0, internalFormat (this->m_format), textureWidth, textureHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE,
	nullptr
    );

    GLint previousFramebuffer = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);

    // Layer framebuffers must start transparent, same as on construction.
    GLfloat previousClearColor[4] = {};
    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
    glClearColor (this->m_clearColor.r, this->m_clearColor.g, this->m_clearColor.b, this->m_clearColor.a);
    glClear (GL_COLOR_BUFFER_BIT);
    glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);

    glBindFramebuffer (GL_FRAMEBUFFER, previousFramebuffer);

    this->m_resolution = { textureWidth, textureHeight, realWidth, realHeight };

    auto& frame = this->m_frames.front ();
    frame->height1 = textureHeight;
    frame->height2 = realHeight;
    frame->width1 = textureWidth;
    frame->width2 = realWidth;

    if (this->m_depthbuffer != GL_NONE) {
	this->addDepthbuffer ();
    }
}

void CFBO::incrementUsageCount () const { }
void CFBO::decrementUsageCount () const { }
void CFBO::update () const { }
// FBOs are always ready
bool CFBO::isReady () const { return true; }