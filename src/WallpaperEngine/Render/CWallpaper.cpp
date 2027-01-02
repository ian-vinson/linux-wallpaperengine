#include "CWallpaper.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Render/Wallpapers/CVideo.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"

#include <algorithm>

using namespace WallpaperEngine::Render;

extern float g_Time;
extern float g_TimeLast;

CWallpaper::CWallpaper (
    const Wallpaper& wallpaperData, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX,
    const float& offsetY, const float& contrast, const float& saturation, const glm::vec3& borderColour
) :
    ContextAware (context), FBOProvider (nullptr), m_wallpaperData (wallpaperData), m_audioContext (audioContext),
    m_state (scalingMode, clampMode, offsetX, offsetY), m_ownScaling (scalingMode), m_contrast (contrast),
    m_saturation (saturation), m_borderColour (borderColour) {
    // generate the VAO to stop opengl from complaining
    glGenVertexArrays (1, &this->m_vaoBuffer);
    glBindVertexArray (this->m_vaoBuffer);

    this->setupShaders ();

    constexpr GLfloat texCoords[] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f };

    // inverted positions so the final texture is rendered properly
    constexpr GLfloat position[] = { -1.0f, 1.0f,  0.0f, 1.0,  1.0f, 0.0f, -1.0f, -1.0f, 0.0f,
				     -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f,  -1.0f, 0.0f };

    glGenBuffers (1, &this->m_texCoordBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texCoords), texCoords, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_positionBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_positionBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (position), position, GL_STATIC_DRAW);
}

CWallpaper::~CWallpaper () {
    // destroy shader programs
    GLuint attachedShaders[2];
    GLsizei attachedCount = 0;

    // destroy shaders (we only attach 2 to each program)
    glGetAttachedShaders (this->m_shader, 2, &attachedCount, attachedShaders);

    for (auto i = 0; i < attachedCount; i++) {
	glDeleteShader (attachedShaders[i]);
    }

    glDeleteProgram (this->m_shader);

    // destroy used buffers
    glDeleteBuffers (1, &this->m_texCoordBuffer);
    glDeleteBuffers (1, &this->m_positionBuffer);
    glDeleteVertexArrays (1, &this->m_vaoBuffer);
}

const AssetLocator& CWallpaper::getAssetLocator () const { return *this->m_wallpaperData.project.assetLocator; }

const Wallpaper& CWallpaper::getWallpaperData () const { return this->m_wallpaperData; }

GLuint CWallpaper::getWallpaperFramebuffer () const { return this->m_sceneFBO->getFramebuffer (); }

GLuint CWallpaper::getWallpaperTexture () const { return this->m_sceneFBO->getTextureID (0); }

void CWallpaper::setupShaders () {
    // reserve shaders in OpenGL
    const GLuint vertexShaderID = glCreateShader (GL_VERTEX_SHADER);

    // give shader's source code to OpenGL to be compiled
    const char* sourcePointer = "#version 330\n"
				"precision highp float;\n"
				"in vec3 a_Position;\n"
				"in vec2 a_TexCoord;\n"
				"out vec2 v_TexCoord;\n"
				"void main () {\n"
				"gl_Position = vec4 (a_Position, 1.0);\n"
				"v_TexCoord = a_TexCoord;\n"
				"}";

    glShaderSource (vertexShaderID, 1, &sourcePointer, nullptr);
    glCompileShader (vertexShaderID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (vertexShaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (vertexShaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (vertexShaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // reserve shaders in OpenGL
    const GLuint fragmentShaderID = glCreateShader (GL_FRAGMENT_SHADER);

    // give shader's source code to OpenGL to be compiled
    //
    // final compositing post-processing (contrast/saturation/border-colour), ported from
    // NeXx42/linux-wallpaperengine-fork's postprocess.frag. Runs as the last step for every
    // wallpaper type (CScene/CVideo/CWeb all render into m_sceneFBO first via renderFrame(),
    // then this shader composites that texture to the destination framebuffer) -- universal by
    // construction, no separate pass needed. The alpha-test fallback is what makes border-colour
    // show up specifically in the letterboxed/empty area when using clamp/border scaling mode.
    sourcePointer = "#version 330\n"
		    "precision highp float;\n"
		    "uniform sampler2D g_Texture0;\n"
		    "uniform float u_Saturation;\n"
		    "uniform float u_Contrast;\n"
		    "uniform vec3 u_BorderColour;\n"
		    "uniform float u_Brightness;\n"
		    "uniform mat3 u_Hue;\n"
		    "in vec2 v_TexCoord;\n"
		    "out vec4 out_FragColor;\n"
		    "void main () {\n"
		    "if (v_TexCoord.x < 0.0 || v_TexCoord.x > 1.0 || v_TexCoord.y < 0.0 || v_TexCoord.y > 1.0) {\n"
		    "out_FragColor = vec4 (u_BorderColour, 1.0);\n"
		    "return;\n"
		    "}\n"
		    "vec4 tex = texture (g_Texture0, v_TexCoord);\n"
		    "vec3 color = tex.rgb;\n"
		    "color = u_Hue * color;\n"
		    "float lum = dot (color, vec3 (0.2126, 0.7152, 0.0722));\n"
		    "color = mix (vec3 (lum), color, u_Saturation);\n"
		    "color = (color - 0.5) * u_Contrast + 0.5;\n"
		    "color *= u_Brightness;\n"
		    "out_FragColor = vec4 (color, 1.0);\n"
		    "}";

    glShaderSource (fragmentShaderID, 1, &sourcePointer, nullptr);
    glCompileShader (fragmentShaderID);

    result = GL_FALSE;
    infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (fragmentShaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (fragmentShaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (fragmentShaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // create the final program
    this->m_shader = glCreateProgram ();
    // link the shaders together
    glAttachShader (this->m_shader, vertexShaderID);
    glAttachShader (this->m_shader, fragmentShaderID);
    glLinkProgram (this->m_shader);
    // check that the shader was properly linked
    result = GL_FALSE;
    infoLogLength = 0;

    glGetProgramiv (this->m_shader, GL_LINK_STATUS, &result);
    glGetProgramiv (this->m_shader, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetProgramInfoLog (this->m_shader, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // after being liked shaders can be dettached and deleted
    glDetachShader (this->m_shader, vertexShaderID);
    glDetachShader (this->m_shader, fragmentShaderID);

    glDeleteShader (vertexShaderID);
    glDeleteShader (fragmentShaderID);

    // get textures
    this->g_Texture0 = glGetUniformLocation (this->m_shader, "g_Texture0");
    this->a_Position = glGetAttribLocation (this->m_shader, "a_Position");
    this->a_TexCoord = glGetAttribLocation (this->m_shader, "a_TexCoord");
    this->u_Saturation = glGetUniformLocation (this->m_shader, "u_Saturation");
    this->u_Contrast = glGetUniformLocation (this->m_shader, "u_Contrast");
    this->u_BorderColour = glGetUniformLocation (this->m_shader, "u_BorderColour");

    this->u_Brightness = glGetUniformLocation (this->m_shader, "u_Brightness");
    this->u_Hue = glGetUniformLocation (this->m_shader, "u_Hue");
}

void CWallpaper::setDestinationFramebuffer (GLuint framebuffer) { this->m_destFramebuffer = framebuffer; }

void CWallpaper::setSpanInfo (const SpanInfo& spanInfo) { this->m_spanInfo = spanInfo; }

const CWallpaper::SpanInfo* CWallpaper::getSpanInfo () const {
    return this->m_spanInfo.has_value () ? &this->m_spanInfo.value () : nullptr;
}

void CWallpaper::updateUVs (const glm::ivec4& viewport, const bool vflip) {
    // update UVs if something has changed, otherwise use old values
    if (this->m_state.hasChanged (viewport, vflip, this->getWidth (), this->getHeight ())) {
	// Update wallpaper state
	this->m_state.updateState (viewport, vflip, this->getWidth (), this->getHeight ());
    }
}

glm::ivec2 CWallpaper::getSizeOnScreen () const {
    const auto uvs = this->m_state.getTextureUVs ();
    const glm::vec2 part
	= glm::abs (glm::vec2 (uvs.uend - uvs.ustart, uvs.vend - uvs.vstart)) * this->m_display.placement.zoom;
    const glm::vec2 viewport (this->m_state.getViewportWidth (), this->m_state.getViewportHeight ());

    if (part.x <= 0.0f || part.y <= 0.0f || viewport.x < 1.0f || viewport.y < 1.0f) {
	return { this->getWidth (), this->getHeight () };
    }
    return glm::clamp (glm::round (viewport / part), glm::vec2 (1.0f), glm::vec2 (16384.0f));
}

void CWallpaper::resetGLState () {
    // multiple CWallpaper instances share one EGL context, so a previous wallpaper's
    // effect chain can leave textures bound on units this wallpaper doesn't expect
    for (GLuint unit = 0; unit < 8; unit++) {
	glActiveTexture (GL_TEXTURE0 + unit);
	glBindTexture (GL_TEXTURE_2D, 0);
    }
    glActiveTexture (GL_TEXTURE0);
    glUseProgram (0);
}

bool CWallpaper::isWaitingForPicture () const {
    return this->m_firstDrawn.has_value () && !this->hasPicture ()
	&& std::chrono::steady_clock::now () - *this->m_firstDrawn < LONGEST_WAIT_FOR_PICTURE;
}

void CWallpaper::render (
    const glm::ivec4& viewport, const bool vflip, const glm::ivec2& globalPosition, const glm::ivec2& logicalSize
) {
    // clear stale GL bindings left by the previous wallpaper before this one's chain runs
    resetGLState ();

    // Get current frame counter from the driver to avoid redundant scene renders
    const uint32_t currentFrame = this->getContext ().getDriver ().getFrameCounter ();
    const bool needsSceneRender = (currentFrame != this->m_lastRenderedFrame);
    const glm::ivec4 sceneViewport = this->m_spanInfo.has_value ()
	? glm::ivec4 { 0, 0, this->m_spanInfo->totalBounds.z, this->m_spanInfo->totalBounds.w }
	: viewport;

#if !NDEBUG
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Rendering scene");
#endif /* !NDEBUG */
    if (needsSceneRender) {
	// some effects depend on how big the picture is on the screen
	this->updateUVs (this->m_spanInfo.has_value () ? this->m_spanInfo->totalBounds : viewport, vflip);
	this->renderOwnFrame (sceneViewport);
	this->m_lastRenderedFrame = currentFrame;

	if (!this->m_firstDrawn.has_value ()) {
	    this->m_firstDrawn = std::chrono::steady_clock::now ();
	}
    }
#if !NDEBUG
    glPopDebugGroup ();
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Rendering scene to output");
#endif /* !NDEBUG */

    float ustart, uend, vstart, vend;

    if (this->m_spanInfo.has_value ()) {
	// Span mode: treat bounding box as virtual viewport, scale wallpaper using
	// the normal scaling rules (fill/fit/stretch/default), then slice per monitor.
	const auto& span = this->m_spanInfo.value ();
	const float spanW = static_cast<float> (span.totalBounds.z);
	const float spanH = static_cast<float> (span.totalBounds.w);
	const float spanX = static_cast<float> (span.totalBounds.x);
	const float spanY = static_cast<float> (span.totalBounds.y);

	// Compute base UVs for the wallpaper scaled to the bounding box
	this->updateUVs (span.totalBounds, vflip);
	auto [baseUstart, baseUend, baseVstart, baseVend] = this->m_state.getTextureUVs ();

	// This viewport's relative position within the bounding box [0..1]
	// Use logicalSize (same coordinate space as globalPosition and totalBounds)
	const float relLeft = (static_cast<float> (globalPosition.x) - spanX) / spanW;
	const float relRight = (static_cast<float> (globalPosition.x + logicalSize.x) - spanX) / spanW;
	const float relTop = (static_cast<float> (globalPosition.y) - spanY) / spanH;
	const float relBottom = (static_cast<float> (globalPosition.y + logicalSize.y) - spanY) / spanH;

	// Interpolate within the base UVs to get this viewport's slice
	const float baseURange = baseUend - baseUstart;
	const float baseVRange = baseVend - baseVstart;

	ustart = baseUstart + relLeft * baseURange;
	uend = baseUstart + relRight * baseURange;
	vstart = baseVstart + relTop * baseVRange;
	vend = baseVstart + relBottom * baseVRange;

	// Log span debug info only on first few frames
	if (this->m_lastRenderedFrame < 5) {
	    sLog.debug (
		"SPAN DEBUG: viewport=", viewport.z, "x", viewport.w, " globalPos=(", globalPosition.x, ",",
		globalPosition.y, ")", " span=(", span.totalBounds.x, ",", span.totalBounds.y, ",", span.totalBounds.z,
		",", span.totalBounds.w, ")", " rel=[", relLeft, ",", relRight, "]x[", relTop, ",", relBottom, "]",
		" baseUV=[", baseUstart, ",", baseUend, "]x[", baseVstart, ",", baseVend, "]", " finalUV=[", ustart,
		",", uend, "]x[", vstart, ",", vend, "]"
	    );
	}
    } else {
	// Normal mode: compute UVs based on viewport dimensions and wallpaper resolution
	updateUVs (viewport, vflip);
	auto uvs = this->m_state.getTextureUVs ();
	ustart = uvs.ustart;
	uend = uvs.uend;
	vstart = uvs.vstart;
	vend = uvs.vend;
    }

    const std::array<GLfloat, 12> texCoords = {
	ustart, vstart, uend, vstart, ustart, vend, ustart, vend, uend, vstart, uend, vend,
    };

    glViewport (viewport.x, viewport.y, viewport.z, viewport.w);

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_destFramebuffer);
    this->drawWithColours (this->getWallpaperTexture (), texCoords);

#if !NDEBUG
    glPopDebugGroup ();
#endif /* !NDEBUG */
}

void CWallpaper::drawWithColours (const GLuint texture, const std::array<GLfloat, 12>& texCoords) const {
    glBindVertexArray (this->m_vaoBuffer);

    glDisable (GL_BLEND);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    // do not use any shader
    glUseProgram (this->m_shader);
    // activate scene texture
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, texture);
    // set uniforms and attribs
    glEnableVertexAttribArray (this->a_TexCoord);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texCoords), texCoords.data (), GL_STATIC_DRAW);
    glVertexAttribPointer (this->a_TexCoord, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    glEnableVertexAttribArray (this->a_Position);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_positionBuffer);
    glVertexAttribPointer (this->a_Position, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

    glUniform1i (this->g_Texture0, 0);

    const auto border = this->m_display.borderColour.value_or (this->m_borderColour);
    // exactly 1 on the diagonal, so nothing changes by rounding
    const auto hue = this->m_display.hue == 0.0f ? glm::mat3 (1.0f) : this->m_display.hueMatrix ();

    glUniform1f (this->u_Saturation, this->m_saturation * this->m_display.saturation);
    glUniform1f (this->u_Contrast, this->m_contrast * this->m_display.contrast);
    glUniform1f (this->u_Brightness, this->m_display.brightness);
    glUniformMatrix3fv (this->u_Hue, 1, GL_FALSE, &hue[0][0]);
    glUniform3f (this->u_BorderColour, border.r, border.g, border.b);
    // write the framebuffer as is to the screen
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glDrawArrays (GL_TRIANGLES, 0, 6);
}

void CWallpaper::setPause (bool newState) { }

void CWallpaper::setVolume (double volume) { }

void CWallpaper::setMasterVolume (const double volume) {
    this->m_masterVolume = volume;
    this->setVolume (volume * this->m_display.volume);
}

void CWallpaper::setDisplay (const DisplaySettings& display) {
    this->m_display = display;
    // its picture always fits, until the screen has another size. Then it's shown a little longer, without bars
    this->m_state.setTextureUVsStrategy (
	this->isMadeForScreen () ? WallpaperState::TextureUVsScaling::ZoomFillUVs
				 : display.scaling.value_or (this->m_ownScaling)
    );
    this->m_state.setPlacement (display.placement);
    this->setVolume (this->m_masterVolume * display.volume);
    this->displayChanged ();
}

bool CWallpaper::reactsToMouse () const {
    return this->getDisplay ().mouse && this->getContext ().getApp ().getContext ().settings.mouse.enabled;
}

const DisplaySettings& CWallpaper::getDisplay () const { return this->m_display; }

void CWallpaper::displayChanged () { }

void CWallpaper::renderOwnFrame (const glm::ivec4& viewport) {
    // everything that moves reads these two, even shaders have their address. So they are this wallpaper's while it
    // renders. At normal speed that changes nothing at all
    const float time = g_Time;
    const float timeLast = g_TimeLast;

    g_TimeLast = static_cast<float> (timeLast + this->m_timeAhead);
    this->m_timeAhead += static_cast<double> (time - timeLast) * (this->m_display.speed - 1.0);
    g_Time = static_cast<float> (time + this->m_timeAhead);

    if (this->m_display.audioResponse) {
	this->renderFrame (viewport);
    } else {
	// these are shared between all wallpapers in the same way
	auto& recorder = this->getAudioContext ().getRecorder ();
	const auto sound = recorder.bands;

	recorder.bands = {};
	this->renderFrame (viewport);
	recorder.bands = sound;
    }

    g_Time = time;
    g_TimeLast = timeLast;
}

void CWallpaper::setupFramebuffers () {
    const uint32_t width = this->getWidth ();
    const uint32_t height = this->getHeight ();
    const uint32_t clamp = this->m_state.getClampingMode ();

    // create framebuffer for the scene
    this->m_sceneFBO = this->create (
	"_rt_FullFrameBuffer", TextureFormat_ARGB8888, clamp, 1.0, { width, height }, { width, height }
    );

    // measured: this always has the whole frame before, no matter when it's used
    this->m_previousFrame = this->create (
	"_rt_MipMappedFrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { 1, 1 }, { 1, 1 }
    );
}

void CWallpaper::keepPreviousFrame () const {
    // one is ours and one is in the list, anything more belongs to a shader
    // measured: without reflections it stays black
    if (this->getContext ().getApp ().getContext ().settings.render.quality.reflections
	&& this->m_previousFrame.use_count () > 2) {
	this->m_previousFrame->copyWithMipmaps (*this->m_sceneFBO);
    }
}

AudioContext& CWallpaper::getAudioContext () const { return this->m_audioContext; }

const WallpaperState& CWallpaper::getState () const { return this->m_state; }

void CWallpaper::setScalingMode (WallpaperState::TextureUVsScaling mode) {
    this->m_ownScaling = mode;
    this->m_state.setTextureUVsStrategy (mode);
}

std::shared_ptr<const CFBO> CWallpaper::findFBO (const std::string& name) const {
    const auto fbo = this->find (name);

    if (fbo == nullptr) {
	sLog.exception ("Cannot find FBO ", name);
    }

    return fbo;
}

std::shared_ptr<const CFBO> CWallpaper::getFBO () const { return this->m_sceneFBO; }

std::unique_ptr<CWallpaper> CWallpaper::fromWallpaper (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    WebBrowser::WebBrowserContext* browserContext, const glm::ivec2& screenSize,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX,
    const float& offsetY, const float& contrast, const float& saturation, const glm::vec3& borderColour
) {
    if (wallpaper.is<Scene> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CScene> (
	    wallpaper, context, audioContext, screenSize, scalingMode, clampMode, offsetX, offsetY, contrast,
	    saturation, borderColour
	);
    }

    if (wallpaper.is<Video> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CVideo> (
	    wallpaper, context, audioContext, scalingMode, clampMode, offsetX, offsetY, contrast, saturation,
	    borderColour
	);
    }

    if (wallpaper.is<Web> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CWeb> (
	    wallpaper, context, audioContext, *browserContext, scalingMode, clampMode, offsetX, offsetY, contrast,
	    saturation, borderColour
	);
    }

    sLog.exception ("Unsupported wallpaper type");
}
