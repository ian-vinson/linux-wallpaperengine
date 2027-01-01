#include "CPass.h"
#include <ranges>
#include <sstream>
#include <utility>

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Data/Model/Effect.h"
#include "WallpaperEngine/Data/Model/Material.h"

#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include "WallpaperEngine/Render/Shaders/HlslTranslator.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"
#include "WallpaperEngine/Render/Shadows.h"

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;

using namespace WallpaperEngine::Render::Shaders::Variables;
using namespace WallpaperEngine::Render::Objects::Effects;

extern float g_Time;
extern float g_TimeLast;
extern float g_Daytime;

const TextureMap DEFAULT_BINDS = {};
const glm::mat3 CPass::UNCHANGED_NORMALS = glm::mat3 (1.0f);
const ImageEffectPassOverride DEFAULT_OVERRIDE = {};

namespace {
std::string textureSizeLabel (const std::shared_ptr<const TextureProvider>& texture) {
    if (texture == nullptr) {
	return "<null>";
    }

    return std::to_string (texture->getRealWidth ()) + "x" + std::to_string (texture->getRealHeight ());
}
}

CPass::CPass (
    CRenderable& renderable, std::shared_ptr<const FBOProvider> fboProvider, const MaterialPass& pass,
    std::optional<std::reference_wrapper<const ImageEffectPassOverride>> override,
    std::optional<std::reference_wrapper<const TextureMap>> binds,
    std::optional<std::reference_wrapper<std::string>> target, const int effect, const int material
) :
    Helpers::ContextAware (renderable), m_effect (effect), m_material (material), m_renderable (renderable),
    m_fboProvider (std::move (fboProvider)), m_pass (pass),
    m_binds (binds.has_value () ? binds.value ().get () : DEFAULT_BINDS),
    m_override (override.has_value () ? override.value ().get () : DEFAULT_OVERRIDE), m_target (target),
    m_blendingmode (pass.blending), m_depthtest (pass.depthtest), m_depthwrite (pass.depthwrite), m_vao (GL_NONE) {
    this->setupShaders ();
    glGenVertexArrays (1, &m_vao);
}

CPass::~CPass () {
    this->adjustTextureUsageCounts (false);

    glDeleteVertexArrays (1, &m_vao);
    this->m_vao = GL_NONE;

    // destroy shader programs
    if (!glIsProgram (this->m_programID)) {
	return; // program already invalid or deleted
    }

    GLint shaderCount = 0;
    glGetProgramiv (this->m_programID, GL_ATTACHED_SHADERS, &shaderCount);

    if (shaderCount > 0) {
	std::vector<GLuint> attachedShaders (shaderCount);
	glGetAttachedShaders (this->m_programID, shaderCount, nullptr, attachedShaders.data ());

	for (GLuint s : attachedShaders) {
	    if (glIsShader (s)) {
		glDeleteShader (s);
	    }
	}
    }

    glDeleteProgram (this->m_programID);
    this->m_programID = 0;
}

std::shared_ptr<const TextureProvider> CPass::resolveTexture (
    std::shared_ptr<const TextureProvider> expected, int index, std::shared_ptr<const TextureProvider> previous
) {
    if (expected == nullptr) {
	if (const auto it = this->m_fbos.find (index); it != this->m_fbos.end ()) {
	    expected = it->second;
	}
    }

    // first check in the binds and replace it if necessary
    const auto it = this->m_binds.find (index);

    if (it == this->m_binds.end ()) {
	return expected;
    }

    // a bind named "previous" is just another way of telling it to use whatever texture there was already
    if (it->second == "previous") {
	return this->m_previousInput ?: (previous ?: expected);
    }

    // the bind actually has a name, search the FBO in the effect and return it
    return this->resolveFBO (it->second);
}

std::shared_ptr<const CFBO> CPass::resolveFBO (const std::string& name) const {
    auto fbo = this->m_fboProvider->find (name);

    if (fbo == nullptr) {
	sLog.exception ("Tried to resolve and FBO without any luck: ", name);
    }

    return fbo;
}

const CFBO& CPass::findDrawTo () const {
    const auto& scene = this->m_renderable.getScene ();
    const auto picture = scene.getPicture ();
    return picture != nullptr && this->m_drawTo == scene.getFBO () ? *picture : *this->m_drawTo;
}

void CPass::setupRenderFramebuffer () const {
    const CFBO& drawTo = this->findDrawTo ();
    // measured: what's drawn into a composition layer covers it as much as it can be seen
    const GLenum cover = &drawTo == this->m_drawTo.get () ? GL_SRC_ALPHA : GL_ONE;

    // set the framebuffer we're drawing to
    glBindFramebuffer (GL_FRAMEBUFFER, drawTo.getFramebuffer ());

    // set proper viewport based on what we're drawing to
    glViewport (0, 0, drawTo.getRealWidth (), drawTo.getRealHeight ());

    // set texture blending
    switch (this->getBlendingMode ()) {
	case BlendingMode_Translucent:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, cover, GL_ONE_MINUS_SRC_ALPHA);
	    break;
	case BlendingMode_Additive:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE, cover, GL_ONE);
	    break;
	case BlendingMode_Multiply:
	    glEnable (GL_BLEND);
	    glBlendFunc (GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
	    break;
	case BlendingMode_Screen:
	    glEnable (GL_BLEND);
	    glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_COLOR);
	    break;
	case BlendingMode_AlphaToCoverage:
	    // the shader leaves out what can't be seen. With samples it's as many of them as it can be seen
	    if (drawTo.hasSamples ()) {
		glEnable (GL_SAMPLE_ALPHA_TO_COVERAGE);
	    }
	case BlendingMode_Normal:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	    break;
	default:
	    glDisable (GL_BLEND);
	    break;
    }

    switch (this->m_depthtest) {
	case DepthtestMode_Enabled:
	    glEnable (GL_DEPTH_TEST);
	    glDepthFunc (GL_LEQUAL);
	    break;
	case DepthtestMode_Disabled:
	default:
	    glDisable (GL_DEPTH_TEST);
	    break;
    }

    switch (this->m_pass.cullmode) {
	case CullingMode_Normal:
	    glEnable (GL_CULL_FACE);
	    break;

	case CullingMode_Disable:
	default:
	    glDisable (GL_CULL_FACE);
	    break;
    }

    switch (this->m_depthwrite) {
	case DepthwriteMode_Enabled:
	    // measured: what can be seen through never hides anything, even if its material wants to
	    glDepthMask (
		this->getBlendingMode () == BlendingMode_Normal
		|| this->getBlendingMode () == BlendingMode_AlphaToCoverage
	    );
	    break;

	case DepthwriteMode_Disabled:
	default:
	    glDepthMask (false);
	    break;
    }
}

void CPass::setupRenderTexture () {
    // use the shader we have registered
    glUseProgram (this->m_programID);

    auto texture0 = this->resolveTexture0 ();
    const auto animation = this->resolveTextureAnimationState (texture0);

    this->bindTextureUnit (0, texture0, animation.currentTexture);
    this->bindTextureOverrides (animation.currentTexture, texture0);

    if (texture0 != nullptr) {
	this->m_texture0Resolution = *texture0->getResolution ();
    }

    // used in animations when one of the frames is vertical instead of horizontal
    // rotation with translation = origin and end of the image to display
    if (this->g_Texture0Rotation != -1) {
	glUniform4f (
	    this->g_Texture0Rotation, animation.rotation.x, animation.rotation.y, animation.rotation.z,
	    animation.rotation.w
	);
    }
    // this actually picks the origin point of the image from the atlast
    if (this->g_Texture0Translation != -1) {
	glUniform2f (this->g_Texture0Translation, animation.translation.x, animation.translation.y);
    }
}

std::shared_ptr<const TextureProvider> CPass::resolveTexture0 () {
    auto texture0 = this->resolveTexture (this->m_input, 0, this->m_input);
    const auto it = this->m_textures.find (0);

    if (it == this->m_textures.end ()) {
	return texture0;
    }

    auto& chain = it->second;

    do {
	texture0 = chain->texture;

	if (texture0 == nullptr) {
	    if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
		return this->m_previousInput;
	    }

	    if (this->m_input != nullptr && this->m_input->isReady ()) {
		return this->m_input;
	    }
	} else if (texture0->isReady ()) {
	    return texture0;
	}

	chain = chain->next;
    } while (chain != nullptr);

    // got to the end of the chain, use previous input or current input if available
    if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
	return this->m_previousInput;
    }

    // last resort, doesn't matter if the input is ready or not
    return this->m_input;
}

CPass::TextureAnimationState
CPass::resolveTextureAnimationState (const std::shared_ptr<const TextureProvider>& texture) const {
    TextureAnimationState state;

    if (texture == nullptr || !texture->isAnimated ()) {
	return state;
    }

    double currentRenderTime
	= fmod (this->m_renderable.getAnimationElapsedTime (), this->m_renderable.getAnimationTime ());

    for (const auto& frameCur : texture->getFrames ()) {
	currentRenderTime -= frameCur->frametime;

	if (currentRenderTime > 0.0f) {
	    continue;
	}

	state.currentTexture = frameCur->frameNumber;
	state.translation.x = frameCur->x / texture->getTextureWidth (state.currentTexture);
	state.translation.y = frameCur->y / texture->getTextureHeight (state.currentTexture);

	state.rotation.x = frameCur->width1 / static_cast<float> (texture->getTextureWidth (state.currentTexture));
	state.rotation.y = frameCur->width2 / static_cast<float> (texture->getTextureWidth (state.currentTexture));
	state.rotation.z = frameCur->height2 / static_cast<float> (texture->getTextureHeight (state.currentTexture));
	state.rotation.w = frameCur->height1 / static_cast<float> (texture->getTextureHeight (state.currentTexture));
	break;
    }

    return state;
}

void CPass::bindTextureUnit (int index, const std::shared_ptr<const TextureProvider>& texture, uint32_t frame) const {
    if (texture == nullptr) {
	return;
    }

    glActiveTexture (GL_TEXTURE0 + index);
    glBindTexture (GL_TEXTURE_2D, texture->getTextureID (frame));
}

void CPass::bindTextureOverrides (uint32_t currentTexture, std::shared_ptr<const TextureProvider>& texture0) const {
    for (auto [index, chain] : this->m_textures) {
	// find the expected texture
	auto expectedTexture = chain->texture;

	do {
	    if (expectedTexture == nullptr) {
		if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
		    expectedTexture = this->m_previousInput;
		    break;
		}

		if (this->m_input != nullptr && this->m_input->isReady ()) {
		    expectedTexture = this->m_input;
		    break;
		}
	    } else if (expectedTexture->isReady ()) {
		break;
	    }

	    chain = chain->next;
	    expectedTexture = chain == nullptr ? nullptr : chain->texture;
	} while (chain != nullptr);

	if (expectedTexture == nullptr && this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
	    expectedTexture = this->m_previousInput;
	}

	if (expectedTexture == nullptr) {
	    expectedTexture = this->m_input;
	}

	// shaders name textures that only some of their variants read, and getting the scene's picture can take a while
	if (index == 0 || !this->m_unreadTextures.contains (index)) {
	    this->bindTextureUnit (index, expectedTexture, index == 0 ? currentTexture : 0);
	}

	if (index == 0) {
	    texture0 = expectedTexture;
	}
    }
}

void CPass::setupRenderReferenceUniforms () {
    // add reference uniforms
    for (const auto& value : this->m_referenceUniforms | std::views::values) {
	switch (value->type) {
	    case Double:
		glUniform1d (value->id, *static_cast<const double*> (*value->value));
		break;
	    case Float:
		glUniform1f (value->id, *static_cast<const float*> (*value->value));
		break;
	    case Integer:
		glUniform1i (value->id, *static_cast<const int*> (*value->value));
		break;
	    case Vector4:
		glUniform4fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec4*> (*value->value)));
		break;
	    case Vector3:
		glUniform3fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec3*> (*value->value)));
		break;
	    case Vector2:
		glUniform2fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec2*> (*value->value)));
		break;
	    case Matrix4:
		glUniformMatrix4fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4*> (*value->value))
		);
		break;
	    case Matrix3:
		glUniformMatrix3fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat3*> (*value->value))
		);
		break;
	    case Matrix4x3:
		glUniformMatrix4x3fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4x3*> (*value->value))
		);
		break;
	}
    }
}

void CPass::setupRenderUniforms () {
    // add uniforms
    for (const auto& value : this->m_uniforms | std::views::values) {
	switch (value->type) {
	    case Double:
		glUniform1dv (value->id, value->count, static_cast<const double*> (value->value));
		break;
	    case Float:
		glUniform1fv (value->id, value->count, static_cast<const float*> (value->value));
		break;
	    case Integer:
		glUniform1iv (value->id, value->count, static_cast<const int*> (value->value));
		break;
	    // TODO: THESE MIGHT NEED SPECIAL TREATMENT? IDK ONLY SUPPORT 1 FOR NOW
	    case Vector4:
		glUniform4fv (value->id, value->count, glm::value_ptr (*static_cast<const glm::vec4*> (value->value)));
		break;
	    case Vector3:
		glUniform3fv (value->id, value->count, glm::value_ptr (*static_cast<const glm::vec3*> (value->value)));
		break;
	    case Vector2:
		glUniform2fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec2*> (value->value)));
		break;
	    case Matrix4:
		glUniformMatrix4fv (
		    value->id, value->count, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4*> (value->value))
		);
		break;
	    case Matrix3:
		glUniformMatrix3fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat3*> (value->value))
		);
		break;
	    case Matrix4x3:
		glUniformMatrix4x3fv (
		    value->id, value->count, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4x3*> (value->value))
		);
		break;
	}
    }
}

void CPass::setupRenderableUniforms () const {
    const auto& layer = this->m_renderable;
    const bool always = this->m_layerColors == LayerColors::Always;
    const bool used = this->m_layerColors != LayerColors::Never;
    const auto isWanted = [&] (const GLint location, const char* name) {
	return location != -1
	    && (always || (!this->m_uniforms.contains (name) && !this->m_referenceUniforms.contains (name)));
    };

    // measured: the brightness of an image only counts if more than white is kept
    const bool bright = layer.is<CImage> () && layer.getScene ().getScreenFormat () == TextureFormat_RGBA16161616f;
    const float brightness = bright ? layer.getBrightness () : 1.0f;

    if (isWanted (this->g_AlphaLocation, "g_Alpha")) {
	glUniform1f (this->g_AlphaLocation, used ? layer.getAlpha () : 1.0f);
    }

    if (isWanted (this->g_ColorLocation, "g_Color")) {
	glUniform3fv (
	    this->g_ColorLocation, 1, glm::value_ptr (used ? layer.getColor () * brightness : glm::vec3 (1.0f))
	);
    }

    if (isWanted (this->g_Color4Location, "g_Color4")) {
	glUniform4fv (
	    this->g_Color4Location, 1,
	    glm::value_ptr (used ? layer.getColor4 () * glm::vec4 (glm::vec3 (brightness), 1.0f) : glm::vec4 (1.0f))
	);
    }

    // measured: image layers don't hand these two on
    if (isWanted (this->g_BrightnessLocation, "g_Brightness")) {
	glUniform1f (this->g_BrightnessLocation, always ? layer.getBrightness () : 1.0f);
    }

    if (isWanted (this->g_UserAlphaLocation, "g_UserAlpha")) {
	glUniform1f (this->g_UserAlphaLocation, always ? layer.getUserAlpha () : 1.0f);
    }
}

void CPass::setupRenderAttributes () const {
    if (this->m_setupAttribsCallback) {
	this->m_setupAttribsCallback ();
	return;
    }

    for (const auto& cur : this->m_attribs) {
	glEnableVertexAttribArray (cur->id);
	glBindBuffer (GL_ARRAY_BUFFER, *cur->value);
	glVertexAttribPointer (cur->id, cur->elements, cur->type, GL_FALSE, 0, nullptr);

#if !NDEBUG
	glObjectLabel (
	    GL_BUFFER, *cur->value, -1,
	    ("Image " + std::to_string (this->m_renderable.getId ()) + " Pass " + this->m_pass.shader + " " + cur->name)
		.c_str ()
	);
#endif /* DEBUG */
    }
}

void CPass::renderGeometry () const {
    if (this->m_drawGeometryCallback) {
	this->m_drawGeometryCallback ();
	return;
    }

    // start actual rendering now
    glBindBuffer (GL_ARRAY_BUFFER, this->a_Position);
    glDrawArrays (GL_TRIANGLES, 0, 6);
}

void CPass::cleanupRenderSetup () {
    glDisable (GL_SAMPLE_ALPHA_TO_COVERAGE);
    if (this->m_cleanupAttribsCallback) {
	this->m_cleanupAttribsCallback ();
    } else {
	// disable vertex attribs array
	for (const auto& cur : this->m_attribs) {
	    glDisableVertexAttribArray (cur->id);
	}
    }

    // unbind all the used textures
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, 0);

    // continue on the map from the second texture
    for (const auto& index : this->m_textures | std::views::keys) {
	glActiveTexture (GL_TEXTURE0 + index);
	glBindTexture (GL_TEXTURE_2D, 0);
    }
}

void CPass::render () {
    // RECURRING HAZARD, read this before wiring a new pass to read "_rt_FullFrameBuffer": any
    // pass with no explicit target becomes the object's final pass (see CImage::setupPasses'
    // shouldRenderFinalPass()) and writes directly into the scene's own FBO, which
    // "_rt_FullFrameBuffer" IS (CWallpaper::setupFramebuffers()). A pass that both reads that
    // texture (explicitly via its material's "textures", or implicitly via a shader's hidden
    // default, or via a "previous" bind that resolves to it) and writes into it in the same draw
    // call hits an undefined GL read/write feedback hazard. Confirmed independently three times
    // so far: CParticle's REFRACT combo, CImage's colorBlendMode pass, and CImage's composelayer-
    // style base "copy" passes (materials/util/composelayer.json's own
    // `"textures": ["_rt_FullFrameBuffer"]`, live on TechnoBeat's audio-bar overlay objects --
    // rendered as solid black instead of showing the scene through them). The fix each time is
    // the same "shadow FBO" pattern: register a same-named "_rt_FullFrameBuffer" CFBO in that
    // pass's own (child) FBOProvider so resolveFBO() finds the safe local snapshot before it
    // ever reaches the real one up the parent chain, blit the scene's real content into it right
    // before the pass renders, and force its alpha fully opaque rather than copied (a pass that's
    // the first writer to the scene FBO this frame reads back alpha=0, not-yet-finalized, which
    // silently no-ops any blend mode using alpha as its GL_BLEND source factor). See
    // CImage.h's m_colorBlendShadowFBO and m_fullFrameBufferShadows for the two current instances.
    // set the VAO for now
    glBindVertexArray (this->m_vao);

    const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
    if (debug.passLog) {
	sLog.out (
	    "Render pass object=", this->m_renderable.getId (), " shader=", this->m_pass.shader,
	    " target=", this->m_target.has_value () ? this->m_target.value ().get () : std::string ("<screen/local>"),
	    " drawTo=", this->m_drawTo ? this->m_drawTo->getName () : std::string ("<null>"),
	    " drawSize=", textureSizeLabel (this->m_drawTo), " inputSize=", textureSizeLabel (this->m_input)
	);
	for (const auto* uniformName : { "g_TintColor", "g_CompositeColor", "g_BlendAlpha", "g_CompositeAlpha" }) {
	    const auto uniform = this->m_uniforms.find (uniformName);
	    if (uniform == this->m_uniforms.end ()) {
		continue;
	    }

	    switch (uniform->second->type) {
		case Vector3:
		    {
			const auto* v = static_cast<const glm::vec3*> (uniform->second->value);
			sLog.out ("  uniform ", uniformName, "=", v->x, " ", v->y, " ", v->z);
			break;
		    }
		case Float:
		    {
			const auto* v = static_cast<const float*> (uniform->second->value);
			sLog.out ("  uniform ", uniformName, "=", *v);
			break;
		    }
		default:
		    break;
	    }
	}
    }

    if (this->m_drawTo == nullptr) {
	sLog.error ("Skipping render pass for object ", this->m_renderable.getId (), ": no destination FBO set");
	return;
    }

    if (this->m_input == nullptr) {
	sLog.error ("Skipping render pass for object ", this->m_renderable.getId (), ": no input texture set");
	return;
    }

    this->m_frametime = g_Time - g_TimeLast;
    this->m_pointerState.z = this->m_renderable.getScene ().isCursorLeftDown () ? 1.0f : 0.0f;

    this->setupRenderFramebuffer ();
    this->setupRenderTexture ();
    this->setupRenderUniforms ();
    this->setupRenderReferenceUniforms ();
    this->setupRenderableUniforms ();
    this->setupRenderAttributes ();
    this->renderGeometry ();
    this->findDrawTo ().markChanged ();
    this->cleanupRenderSetup ();
}

std::shared_ptr<const FBOProvider> CPass::getFBOProvider () const { return this->m_fboProvider; }

const CRenderable& CPass::getRenderable () const { return this->m_renderable; }

void CPass::setDestination (std::shared_ptr<const CFBO> drawTo) { this->m_drawTo = std::move (drawTo); }

void CPass::setInput (std::shared_ptr<const TextureProvider> input) { this->m_input = std::move (input); }

void CPass::setPreviousInput (std::shared_ptr<const TextureProvider> input) {
    this->m_previousInput = std::move (input);
}

void CPass::setModelViewProjectionMatrix (const glm::mat4* projection) {
    this->m_modelViewProjectionMatrix = projection;
    this->m_effectModelViewProjectionMatrix = projection;
}

void CPass::setModelViewProjectionMatrixInverse (const glm::mat4* projection) {
    this->m_modelViewProjectionMatrixInverse = projection;
    this->m_effectModelViewProjectionMatrixInverse = projection;
}

void CPass::setModelMatrix (const glm::mat4* model) {
    this->m_modelMatrix = model;
    this->m_effectModelMatrix = model;
}

void CPass::setNormalModelMatrix (const glm::mat3* model) { this->m_normalModelMatrix = model; }

void CPass::setEffectMatrices (
    const glm::mat4* model, const glm::mat4* modelViewProjection, const glm::mat4* modelViewProjectionInverse
) {
    this->m_effectModelMatrix = model;
    this->m_effectModelViewProjectionMatrix = modelViewProjection;
    this->m_effectModelViewProjectionMatrixInverse = modelViewProjectionInverse;
}

void CPass::setViewProjectionMatrix (const glm::mat4* viewProjection) { this->m_viewProjectionMatrix = viewProjection; }

void CPass::setBlendingMode (BlendingMode blendingmode) { this->m_blendingmode = blendingmode; }

void CPass::setDepthModes (const DepthtestMode test, const DepthwriteMode write) {
    this->m_depthtest = test;
    this->m_depthwrite = write;
}

BlendingMode CPass::getBlendingMode () const { return this->m_blendingmode; }

void CPass::setTexCoord (GLuint texcoord) { this->a_TexCoord = texcoord; }

void CPass::setPosition (GLuint position) { this->a_Position = position; }

const MaterialPass& CPass::getPass () const { return this->m_pass; }

std::optional<std::reference_wrapper<std::string>> CPass::getTarget () const { return this->m_target; }

Render::Shaders::Shader* CPass::getShader () const { return this->m_shader.get (); }

GLuint CPass::getProgramID () const { return this->m_programID; }

void CPass::setGeometryCallback (
    GeometryCallback setupAttribs, GeometryCallback drawGeometry, GeometryCallback cleanupAttribs
) {
    this->m_setupAttribsCallback = std::move (setupAttribs);
    this->m_drawGeometryCallback = std::move (drawGeometry);
    this->m_cleanupAttribsCallback = std::move (cleanupAttribs);
}

GLuint CPass::compileShader (const char* shader, GLuint type) {
    // reserve shaders in OpenGL
    const GLuint shaderID = glCreateShader (type);

    glShaderSource (shaderID, 1, &shader, nullptr);
    glCompileShader (shaderID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (shaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (shaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (shaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	std::stringstream buffer;
	buffer << logBuffer << std::endl << "Compiled source code:" << std::endl << shader;
	// free the buffer
	delete[] logBuffer;

	if (result == GL_FALSE) {
	    glDeleteShader (shaderID);
	    // shader compilation failed completely, throw an exception
	    sLog.exception (buffer.str ());
	} else {
	    // some warning was emitted, log the error and keep chuging along
	    sLog.error (buffer.str ());
	}
    }

    return shaderID;
}

void CPass::addUserTextures (const TextureMap& usertextures) {
    const auto& project = this->m_renderable.getScene ().getScene ().project;

    for (const auto& [index, name] : usertextures) {
	try {
	    const auto it = this->m_textures.find (index);
	    const auto next = it != this->m_textures.end () ? it->second : nullptr;
	    const auto option = project.properties.find (name);
	    std::shared_ptr<const TextureProvider> texture;

	    if (option == project.properties.end ()) {
		texture = name.find ("_rt_") == 0 || name.find ("_alias_") == 0
		    ? this->resolveFBO (name)
		    : this->getContext ().resolveUserTexture (name, this->m_renderable.getAssetLocator ());
	    } else {
		// the name is the one of an option, and that has the file somebody chose
		if (const auto file = option->second->toString (); !file.empty ()) {
		    try {
			texture = this->getContext ().resolveFile (file, this->m_renderable.getAssetLocator ());
		    } catch (std::runtime_error& ex) {
			sLog.error ("Cannot use the file chosen for ", name, ": ", ex.what ());
		    }
		}

		if (texture == nullptr) {
		    if (next != nullptr) {
			// nothing chosen, so it's the author's picture
			continue;
		    }

		    texture = this->getContext ().resolveUserTexture (name, this->m_renderable.getAssetLocator ());
		}
	    }

	    this->m_textures[index]
		= std::make_shared<TextureChainEntry> (TextureChainEntry { .texture = texture, .next = next });
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve user texture ", name, ": ", ex.what ());
	}
    }
}

void CPass::setupShaders () {
    // ensure the constants are defined
    const auto texture0 = this->m_renderable.getTexture ();

    // copy the combos from the pass
    this->m_combos.insert (this->m_pass.combos.begin (), this->m_pass.combos.end ());
    // flat scenes are looked at straight from the front everywhere, lit layers would shine in the wrong places
    // otherwise
    this->m_combos.emplace ("SCENE_ORTHO", this->m_renderable.getScene ().getCamera ().isOrthogonal () ? 1 : 0);

    // measured: only there if more than white is kept, what shaders make brighter depends on it
    if (this->m_renderable.getScene ().getScreenFormat () == TextureFormat_RGBA16161616f) {
	this->m_combos.emplace ("HDR", 1);
    }

    const auto& sceneData = this->m_renderable.getScene ().getScene ();
    if (sceneData.fogDistance.enabled->value->getBool ()) {
	this->m_combos.emplace ("SCENE_FOG_DIST", 1);
    }
    if (sceneData.fogHeight.enabled->value->getBool ()) {
	this->m_combos.emplace ("SCENE_FOG_HEIGHT", 1);
    }

    // some have to prepare their color for how it's blended
    switch (this->m_pass.blending) {
	case BlendingMode_Additive:
	    this->m_combos.emplace ("NATIVEBLENDPREP", 1);
	    break;
	case BlendingMode_AlphaToCoverage:
	    this->m_combos.emplace ("NATIVEBLENDPREP", 2);
	    break;
	case BlendingMode_Multiply:
	case BlendingMode_Screen:
	    this->m_combos.emplace ("NATIVEBLENDPREP", 3);
	    break;
	default:
	    break;
    }

    // TODO: THE VALUES ARE THE SAME AS THE ENUMERATION, SO MAYBE IT HAS TO BE SPECIFIED FOR THE TEXTURE 0 OF ALL
    // ELEMENTS?
    if (texture0 != nullptr) {
	if (texture0->getFormat () == TextureFormat_RG88) {
	    this->m_combos.insert_or_assign ("TEX0FORMAT", 8);
	} else if (texture0->getFormat () == TextureFormat_R8) {
	    this->m_combos.insert_or_assign ("TEX0FORMAT", 9);
	}
    }

    // TODO: REVIEW THE SHADER TEXTURES HERE, THE ONES PASSED ON TO THE SHADER SHOULD NOT BE IN THE LIST
    // TODO: USED TO BUILD THE TEXTURES LATER
    // use the combos copied from the pass so it includes the texture format
    const std::string& shaderName
	= this->m_override.shaderOverride.has_value () ? this->m_override.shaderOverride.value () : this->m_pass.shader;

    TextureMap passTextures = this->m_pass.textures;
    for (const auto& [index, texture] : this->m_pass.usertextures) {
	passTextures.insert_or_assign (index, texture);
    }

    this->m_shader = std::make_unique<Render::Shaders::Shader> (
	this->m_renderable.getAssetLocator (), shaderName, this->m_combos, this->m_override.combos, passTextures,
	this->m_override.textures, this->m_override.constants
    );

    const std::string vertexSource = this->m_shader->getVertex ().getSource ();
    const std::string fragmentSource = this->m_shader->getFragment ().getSource ();
    Shaders::PreparedShaders::Key key = {
	.file = shaderName,
	.vertex = vertexSource,
	.fragment = fragmentSource,
	.combos = this->m_combos,
	.overrideCombos = this->m_override.combos,
    };

    this->m_prepared = Shaders::PreparedShaders::get ().find (key, [&] {
	return Shaders::GLSLContext::get ().toGlsl (
	    this->m_shader->vertex (), this->m_shader->fragment (), vertexSource, fragmentSource
	);
    });

    // compile the shaders
    const auto compile = [] (const std::string& vertexCode, const std::string& fragmentCode) {
	const GLuint first = compileShader (vertexCode.c_str (), GL_VERTEX_SHADER);
	try {
	    return std::pair { first, compileShader (fragmentCode.c_str (), GL_FRAGMENT_SHADER) };
	} catch (const std::exception&) {
	    glDeleteShader (first);
	    throw;
	}
    };

    std::pair<GLuint, GLuint> shaders;
    try {
	shaders = compile (this->m_prepared->first, this->m_prepared->second);
    } catch (const std::exception&) {
	// drivers don't accept everything glslang does, for example a number with decimals as an index
	key.alternative = true;
	const auto other = Shaders::PreparedShaders::get ().find (key, [&] {
	    return Shaders::HlslTranslator::translate (vertexSource, fragmentSource);
	});
	if (other->first.empty () || other->second.empty () || other->second == this->m_prepared->second) {
	    throw;
	}
	shaders = compile (other->first, other->second);
	this->m_prepared = other;
    }
    const auto [vertexShaderID, fragmentShaderID] = shaders;
    // create the final program
    this->m_programID = glCreateProgram ();
    // link the shaders together
    glAttachShader (this->m_programID, vertexShaderID);
    glAttachShader (this->m_programID, fragmentShaderID);
    glLinkProgram (this->m_programID);
    // check that the shader was properly linked
    GLint result = GL_FALSE;
    int infoLogLength = 0;

    glGetProgramiv (this->m_programID, GL_LINK_STATUS, &result);
    glGetProgramiv (this->m_programID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetProgramInfoLog (this->m_programID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	if (result == GL_FALSE) {
	    // shader compilation failed completely, throw an exception
	    sLog.exception (message);
	} else {
	    // some warning was emitted, log the error and keep chuging along
	    sLog.error (message);
	}
    }

#if !NDEBUG
    glObjectLabel (GL_PROGRAM, this->m_programID, -1, shaderName.c_str ());
    glObjectLabel (GL_SHADER, vertexShaderID, -1, (shaderName + ".vert").c_str ());
    glObjectLabel (GL_SHADER, fragmentShaderID, -1, (shaderName + ".frag").c_str ());
#endif /* DEBUG */

    // after being liked shaders can be dettached and deleted
    glDetachShader (this->m_programID, vertexShaderID);
    glDetachShader (this->m_programID, fragmentShaderID);

    glDeleteShader (vertexShaderID);
    glDeleteShader (fragmentShaderID);

    // first setup the default values, these will be overwritten by future values
    this->setupShaderVariables ();
    // setup uniforms
    this->setupUniforms ();
    // setup attributes too
    this->setupAttributes ();
    // get information from the program, like uniforms, etc
    // support three textures for now
    this->g_Texture0Rotation = glGetUniformLocation (this->m_programID, "g_Texture0Rotation");
    this->g_Texture0Translation = glGetUniformLocation (this->m_programID, "g_Texture0Translation");
    this->g_AlphaLocation = glGetUniformLocation (this->m_programID, "g_Alpha");
    this->g_ColorLocation = glGetUniformLocation (this->m_programID, "g_Color");
    this->g_Color4Location = glGetUniformLocation (this->m_programID, "g_Color4");
    this->g_BrightnessLocation = glGetUniformLocation (this->m_programID, "g_Brightness");
    this->g_UserAlphaLocation = glGetUniformLocation (this->m_programID, "g_UserAlpha");
}

void CPass::setupAttributes () {
    this->addAttribute ("a_TexCoord", GL_FLOAT, 2, &this->a_TexCoord);
    this->addAttribute ("a_Position", GL_FLOAT, 3, &this->a_Position);
}

void CPass::setupTextureUniforms () {
    // first set default textures extracted from the shader
    // vertex shader doesn't seem to have texture info
    // but for now just set first vertex's textures
    // and then try with fragment's and override any existing
    for (const auto& [index, textureName] : this->m_shader->getVertex ().getTextures ()) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName, this->m_renderable.getAssetLocator ());

	    // create chain entry
	    this->m_textures[index] = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = nullptr,
	    });
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for fragment shader ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_shader->getFragment ().getTextures ()) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName, this->m_renderable.getAssetLocator ());

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for fragment shader ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_pass.textures) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName, this->m_renderable.getAssetLocator ());

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for pass ", ex.what ());
	}
    }

    this->addUserTextures (this->m_pass.usertextures);

    // The editor stores the name the layer's buffer happened to have when the effect was added. It always means the
    // picture from before this effect, like a "previous" bind, and which of the two buffers that is can differ here.
    const std::string ownBuffer = "_rt_imageLayerComposite_" + std::to_string (this->m_renderable.getId ()) + "_";

    // override any texture
    for (const auto& [index, textureName] : this->m_override.textures) {
	try {
	    auto texture = textureName.starts_with (ownBuffer) ? nullptr
		: textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName, this->m_renderable.getAssetLocator ());

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for override ", ex.what ());
	}
    }

    this->addUserTextures (this->m_override.usertextures);

    // binds are set last as they're the most important to be set
    for (const auto& [index, bind] : this->m_binds) {
	const auto texture = bind == "previous" ? nullptr : this->resolveFBO (bind);
	const auto it = this->m_textures.find (index);
	const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
	    .texture = texture,
	    .next = it != this->m_textures.end () ? it->second : nullptr,
	});

	this->m_textures[index] = chain;
    }

    for (const auto& index : this->m_textures | std::views::keys) {
	if (glGetUniformLocation (this->m_programID, ("g_Texture" + std::to_string (index)).c_str ()) == -1) {
	    this->m_unreadTextures.insert (index);
	}
    }

    // resolve the main texture
    std::shared_ptr<const TextureProvider> texture = this->resolveTexture (this->m_renderable.getTexture (), 0);
    // register all the texture uniforms with correct values
    this->addUniform ("g_Texture0", 0);
    this->addUniform ("g_Texture1", 1);
    this->addUniform ("g_Texture2", 2);
    this->addUniform ("g_Texture3", 3);
    this->addUniform ("g_Texture4", 4);
    this->addUniform ("g_Texture5", 5);
    this->addUniform ("g_Texture6", 6);
    this->addUniform ("g_Texture7", 7);
    this->addUniform ("g_TextureReductionScale", 1.0f);
    // resolveTexture() can legitimately return nullptr (no bind, no FBO for this index, and
    // the renderable itself has no texture) -- setupRenderTexture() already guards the same
    // call pattern this same way (see resolveTexture0() above); this call site didn't, which
    // was a real, reproducible null-pointer crash for at least one particle material (#39).
    if (texture != nullptr) {
	this->m_texture0Resolution = *texture->getResolution ();
    }
    this->addUniform ("g_Texture0Resolution", &this->m_texture0Resolution);

    for (const auto& [textureIndex, expectedTexture] : this->m_textures) {
	std::ostringstream namestream;

	namestream << "g_Texture" << textureIndex << "Resolution";

	texture = this->resolveTexture (expectedTexture->texture, textureIndex, texture);
	if (texture != nullptr) {
	    this->addUniform (namestream.str (), texture->getResolution ());
	}
    }

    this->addUniform ("g_Texture0Resolution", &this->m_texture0Resolution);

    this->adjustTextureUsageCounts (true);
}

void CPass::adjustTextureUsageCounts (const bool increment) const {
    for (const auto& chain : this->m_textures | std::views::values) {
	for (auto cur = chain; cur != nullptr; cur = cur->next) {
	    if (cur->texture == nullptr) {
		continue;
	    }

	    if (increment) {
		cur->texture->incrementUsageCount ();
	    } else {
		cur->texture->decrementUsageCount ();
	    }
	}
    }
}

void CPass::setupUniforms () {
    this->setupTextureUniforms ();

    const auto& renderable = this->m_renderable;
    const auto& scene = this->m_renderable.getScene ();
    const auto& sceneData = this->m_renderable.getScene ().getScene ();
    const auto& recorder = this->m_renderable.getScene ().getAudioContext ().getRecorder ();

    // lighting variables
    this->addUniform ("g_LightAmbientColor", &sceneData.colors.ambient->value->getVec3 ());
    this->addUniform ("g_LightSkylightColor", &sceneData.colors.skylight->value->getVec3 ());
    const auto& lights = scene.getLights ();
    this->addUniform ("g_LightsV1Count", &lights.count);
    this->addUniform ("g_LightsV1", lights.data.data (), static_cast<int> (lights.data.size ()));
    this->addUniform ("g_Shadows", Shadows::TextureUnit);
    this->addUniform (
	"g_ShadowProjections", lights.shadowProjections.data (), static_cast<int> (lights.shadowProjections.size ())
    );
    this->addUniform (
	"g_LightsPosition", lights.legacyPositions.data (), static_cast<int> (lights.legacyPositions.size ())
    );
    this->addUniform (
	"g_LightsColorPremultiplied", lights.legacyColors.data (), static_cast<int> (lights.legacyColors.size ())
    );
    this->addUniform ("g_EyePosition", &scene.getCamera ().getEye ());
    this->addUniform ("g_FogDistanceParams", &scene.getFog ().distanceParams);
    this->addUniform ("g_FogDistanceColor", &sceneData.fogDistance.color->value->getVec3 ());
    this->addUniform ("g_FogHeightParams", &scene.getFog ().heightParams);
    this->addUniform ("g_FogHeightColor", &sceneData.fogHeight.color->value->getVec3 ());
    // measured: 1 for the frame before, which has all its smaller versions
    this->addUniform ("g_Texture3MipMapInfo", 1.0f);
    // g_Brightness/g_UserAlpha/g_Alpha/g_Color/g_Color4 are intentionally NOT bound here via
    // addUniform(name, value) -- that overload heap-copies a one-time snapshot and never
    // refreshes it, silently freezing anything meant to change at runtime (a script, or a
    // Timeline Animation). setupRenderableUniforms() (called every frame from render(), same as
    // position matrices already are) reads these live from the renderable instead.
    if (!this->m_uniforms.contains ("g_CompositeColor")) {
	this->addUniform ("g_CompositeColor", renderable.getCompositeColor ());
    }
    // add some external variables
    this->addUniform ("g_Time", &g_Time);
    this->addUniform ("g_Daytime", &g_Daytime);
    // add model-view-projection matrix
    this->addUniform ("g_ModelViewProjectionMatrixInverse", &this->m_modelViewProjectionMatrixInverse);
    this->addUniform ("g_ModelViewProjectionMatrix", &this->m_modelViewProjectionMatrix);
    this->addUniform ("g_EffectModelViewProjectionMatrix", &this->m_effectModelViewProjectionMatrix);
    this->addUniform ("g_EffectModelViewProjectionMatrixInverse", &this->m_effectModelViewProjectionMatrixInverse);
    this->addUniform ("g_ModelMatrix", &this->m_modelMatrix);
    this->addUniform ("g_EffectModelMatrix", &this->m_effectModelMatrix);
    this->addUniform ("g_NormalModelMatrix", &this->m_normalModelMatrix);
    this->addUniform ("g_ViewProjectionMatrix", &this->m_viewProjectionMatrix);
    this->addUniform ("g_PointerPosition", scene.getMousePosition ());
    this->addUniform ("g_PointerPositionLast", scene.getMousePositionLast ());
    this->addUniform ("g_ParallaxPosition", scene.getParallaxPosition ());
    this->addUniform ("g_PointerState", &this->m_pointerState);
    this->addUniform ("g_Frametime", &this->m_frametime);
    this->addUniform (
	"g_Screen",
	glm::vec3 (
	    scene.getWidth (), scene.getHeight (),
	    static_cast<float> (scene.getWidth ()) / static_cast<float> (scene.getHeight ())
	)
    );

    if (renderable.is<CImage> ()) {
	const auto& matrices = renderable.as<CImage> ()->getEffectMatrices ();
	this->addUniform ("g_LayerModelMatrix", &matrices.layer);
	this->addUniform ("g_EffectTextureProjectionMatrix", &matrices.texture);
	this->addUniform ("g_EffectTextureProjectionMatrixInverse", &matrices.textureInverse);
    } else {
	this->addUniform ("g_LayerModelMatrix", glm::mat4 (1.0));
	this->addUniform ("g_EffectTextureProjectionMatrix", glm::mat4 (1.0));
	this->addUniform ("g_EffectTextureProjectionMatrixInverse", glm::mat4 (1.0));
    }
    this->addUniform ("g_TexelSize", glm::vec2 (1.0 / scene.getWidth (), 1.0 / scene.getHeight ()));
    this->addUniform ("g_TexelSizeHalf", glm::vec2 (0.5 / scene.getWidth (), 0.5 / scene.getHeight ()));
    this->addUniform ("g_AudioSpectrum16Left", recorder.bands.left16.data (), 16);
    this->addUniform ("g_AudioSpectrum16Right", recorder.bands.right16.data (), 16);
    this->addUniform ("g_AudioSpectrum32Left", recorder.bands.left32.data (), 32);
    this->addUniform ("g_AudioSpectrum32Right", recorder.bands.right32.data (), 32);
    this->addUniform ("g_AudioSpectrum64Left", recorder.bands.left64.data (), 64);
    this->addUniform ("g_AudioSpectrum64Right", recorder.bands.right64.data (), 64);
}

void CPass::addAttribute (const std::string& name, GLint type, GLint elements, const GLuint* value) {
    const GLint id = glGetAttribLocation (this->m_programID, name.c_str ());

    if (id == -1) {
	return;
    }

    this->m_attribs.push_back (std::make_unique<AttribEntry> (id, name, type, elements, value));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T value) {
    GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // build a copy of the value and allocate it somewhere
    auto newValue = std::make_shared<const T> (value);
    const void* pointer = newValue.get ();

    // uniform found, add it to the list
    this->m_uniforms.insert_or_assign (
	name, std::make_unique<UniformEntry> (id, name, type, pointer, 1, std::move (newValue))
    );
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T* value, int count) {
    // this version is used to reference to system variables so things like g_Time works fine
    GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // uniform found, add it to the list
    this->m_uniforms.insert_or_assign (name, std::make_unique<UniformEntry> (id, name, type, value, count));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T** value) {
    // this version is used to reference to system variables so things like g_Time works fine
    const GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // this replaces the uniform that's already registered, if any
    this->m_uniforms.erase (name);

    // uniform found, add it to the list
    this->m_referenceUniforms.insert_or_assign (
	name, std::make_unique<ReferenceUniformEntry> (id, name, type, reinterpret_cast<const void**> (value))
    );
}

void CPass::setupShaderVariables () {
    for (const auto& cur : this->m_shader->getVertex ().getParameters ()) {
	if (!this->m_uniforms.contains (cur->getName ())) {
	    this->addUniform (cur.get ());
	}
    }

    for (const auto& cur : this->m_shader->getFragment ().getParameters ()) {
	if (!this->m_uniforms.contains (cur->getName ())) {
	    this->addUniform (cur.get ());
	}
    }

    // apply material pass constants (e.g. constantshadervalues from the material JSON)
    for (const auto& [name, value] : this->m_pass.constants) {
	const auto [vertex, fragment] = this->m_shader->findParameter (name);

	if (vertex == nullptr && fragment == nullptr) {
	    continue;
	}

	for (const auto* variable : { vertex, fragment }) {
	    if (variable != nullptr) {
		this->addUniform (variable, value->value.get ());
	    }
	}

	if (!this->m_override.constants.contains (name)) {
	    this->registerScriptedConstant (name, *value->value);
	}
    }

    // apply override constants (highest priority, overrides both defaults and pass constants)
    for (const auto& [name, value] : this->m_override.constants) {
	const auto [vertex, fragment] = this->m_shader->findParameter (name);

	if (vertex == nullptr && fragment == nullptr) {
	    continue;
	}

	for (const auto* variable : { vertex, fragment }) {
	    if (variable != nullptr) {
		this->addUniform (variable, value->value.get ());
	    }
	}
	this->registerScriptedConstant (name, *value->value);
    }
}

void CPass::registerScriptedConstant (const std::string& name, DynamicValue& value) const {
    auto& scene = this->m_renderable.getScene ();

    if (auto* object = dynamic_cast<Scripting::ScriptableObject*> (&this->m_renderable); object != nullptr) {
	scene.queueAnimation (
	    value, object->getScriptLayer (), name, { .effect = this->m_effect, .material = this->m_material }
	);
	scene.getScriptEngine ().queueScript (
	    name, value,
	    { .object = &object->getScriptLayer (), .effect = this->m_effect, .material = this->m_material },
	    Scripting::ValueKind::Any
	);
    }
}

// define some basic methods for the template
void CPass::addUniform (ShaderVariable* value) {
    // no need to re-implement this, call the version that takes a CDynamicValue as second parameter
    // and that handles casting and everything
    this->addUniform (value, value);
}

void CPass::addUniform (const ShaderVariable* value, const DynamicValue* setting) {
    if (value->is<ShaderVariableFloat> ()) {
	this->addUniform (value->getName (), &setting->getFloat ());
    } else if (value->is<ShaderVariableInteger> ()) {
	this->addUniform (value->getName (), &setting->getInt ());
    } else if (value->is<ShaderVariableVector2> ()) {
	this->addUniform (value->getName (), &setting->getVec2 ());
    } else if (value->is<ShaderVariableVector3> ()) {
	this->addUniform (value->getName (), &setting->getVec3 ());
    } else if (value->is<ShaderVariableVector4> ()) {
	this->addUniform (value->getName (), &setting->getVec4 ());
    } else {
	sLog.error ("Cannot convert setting dynamic value  to ", value->getName (), ". Using default value");
    }
}

void CPass::addUniform (const std::string& name, int value) { this->addUniform (name, UniformType::Integer, value); }

void CPass::addUniform (const std::string& name, const int* value, int count) {
    this->addUniform (name, UniformType::Integer, value, count);
}

void CPass::addUniform (const std::string& name, const int** value) {
    this->addUniform (name, UniformType::Integer, value);
}

void CPass::addUniform (const std::string& name, double value) { this->addUniform (name, UniformType::Double, value); }

void CPass::addUniform (const std::string& name, const double* value, int count) {
    this->addUniform (name, UniformType::Double, value, count);
}

void CPass::addUniform (const std::string& name, const double** value) {
    this->addUniform (name, UniformType::Double, value);
}

void CPass::addUniform (const std::string& name, float value) { this->addUniform (name, UniformType::Float, value); }

void CPass::addUniform (const std::string& name, const float* value, int count) {
    this->addUniform (name, UniformType::Float, value, count);
}

void CPass::addUniform (const std::string& name, const float** value) {
    this->addUniform (name, UniformType::Float, value);
}

void CPass::addUniform (const std::string& name, glm::vec2 value) {
    this->addUniform (name, UniformType::Vector2, value);
}

void CPass::addUniform (const std::string& name, const glm::vec2* value) {
    this->addUniform (name, UniformType::Vector2, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::vec2** value) {
    this->addUniform (name, UniformType::Vector2, value, 1);
}

void CPass::addUniform (const std::string& name, glm::vec3 value) {
    this->addUniform (name, UniformType::Vector3, value);
}

void CPass::addUniform (const std::string& name, const glm::vec3* value, int count) {
    this->addUniform (name, UniformType::Vector3, value, count);
}

void CPass::addUniform (const std::string& name, const glm::vec3** value) {
    this->addUniform (name, UniformType::Vector3, value);
}

void CPass::addUniform (const std::string& name, const glm::vec4 value) {
    this->addUniform (name, UniformType::Vector4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4x3* value, int count) {
    this->addUniform (name, UniformType::Matrix4x3, value, count);
}

void CPass::addUniform (const std::string& name, const glm::vec4* value, int count) {
    this->addUniform (name, UniformType::Vector4, value, count);
}

void CPass::addUniform (const std::string& name, const glm::vec4** value) {
    this->addUniform (name, UniformType::Vector4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat3& value) {
    this->addUniform (name, UniformType::Matrix3, value);
}

void CPass::addUniform (const std::string& name, const glm::mat3* value) {
    this->addUniform (name, UniformType::Matrix3, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::mat3** value) {
    this->addUniform (name, UniformType::Matrix3, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4 value) {
    this->addUniform (name, UniformType::Matrix4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4* value, const int count) {
    this->addUniform (name, UniformType::Matrix4, value, count);
}

void CPass::addUniform (const std::string& name, const glm::mat4** value) {
    this->addUniform (name, UniformType::Matrix4, value);
}
