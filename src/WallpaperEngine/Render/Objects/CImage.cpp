#include "CImage.h"

#include "CRenderable.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>
#include <ranges>
#include <sstream>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/rotate_vector.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Data/Parsers/MaterialParser.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Objects::Effects;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Data::Utils;

namespace {
bool isMagentaNeonTint (const glm::vec3& color) { return color.r > 0.55f && color.g < 0.25f && color.b > 0.45f; }

std::optional<glm::vec3> findMagentaCompositeTint (const Image& image, const std::vector<int>& skippedEffectIds) {
    for (const auto& effect : image.effects) {
	if (std::find (skippedEffectIds.begin (), skippedEffectIds.end (), static_cast<int> (effect->id))
	    != skippedEffectIds.end ()) {
	    continue;
	}
	if (!effect->visible->value->getBool ()) {
	    continue;
	}

	for (const auto& passOverride : effect->passOverrides) {
	    const auto compositeCombo = passOverride->combos.find ("COMPOSITE");
	    if (compositeCombo == passOverride->combos.end () || compositeCombo->second != 2) {
		continue;
	    }

	    const auto compositeColor = passOverride->constants.find ("compositecolor");
	    if (compositeColor == passOverride->constants.end () || compositeColor->second == nullptr
		|| compositeColor->second->value == nullptr) {
		continue;
	    }

	    const auto tint = compositeColor->second->value->getVec3 ();
	    if (isMagentaNeonTint (tint)) {
		return tint;
	    }
	}
    }

    return std::nullopt;
}
}

CImage::CImage (Wallpapers::CScene& scene, const Image& image) : CImage (scene, image, nullptr, nullptr, {}) { }

CImage::CImage (
    Wallpapers::CScene& scene, const Image& image, ScriptableObject& layer,
    std::shared_ptr<const TextureProvider> texture, const glm::vec2& middle
) : CImage (scene, image, &layer, std::move (texture), middle) { }

CImage::CImage (
    Wallpapers::CScene& scene, const Image& image, ScriptableObject* layer,
    std::shared_ptr<const TextureProvider> texture, const glm::vec2& middle
) :
    CObject (scene, image), CRenderable (scene, image, *image.model->material), ScriptableObject (scene, image),
    m_sceneSpacePosition (GL_NONE), m_copySpacePosition (GL_NONE), m_passSpacePosition (GL_NONE),
    m_texcoordCopy (GL_NONE), m_texcoordPass (GL_NONE), m_modelViewProjectionScreen (),
    m_modelViewProjectionPass (glm::mat4 (1.0)), m_modelViewProjectionCopy (), m_modelViewProjectionScreenInverse (),
    m_modelViewProjectionPassInverse (glm::inverse (m_modelViewProjectionPass)), m_modelViewProjectionCopyInverse (),
    m_modelMatrix (), m_viewProjectionMatrix (), m_image (image), m_skeleton (image.animationLayers), m_layer (layer), m_middle (middle), m_pos (),
    m_initialized (false) {
    // register any properties in use on this object
    this->registerProperty ("origin", *image.origin->value);
    this->registerProperty ("scale", *image.scale->value);
    this->registerProperty ("angles", *image.angles->value);
    this->registerProperty ("visible", *image.visible->value);
    this->registerProperty ("alpha", *image.alpha->value);
    this->registerProperty ("color", *image.color->value);
    this->registerProperty ("brightness", *image.brightness->value);
    this->registerProperty ("solid", *image.solid->value);
    this->registerProperty ("perspective", *image.perspective->value);
    this->addProperty ("alignment", image.alignment);

    this->registerAnimationLayers (image.animationLayers);

    // get scene width and height to calculate positions
    auto scene_width = static_cast<float> (scene.getWidth ());
    auto scene_height = static_cast<float> (scene.getHeight ());

    const auto transform = this->findPlace ();
    glm::vec3 origin = transform.origin;
    glm::vec2 size = this->getSize ();
    glm::vec3 scale = transform.scale;

    if (this->m_image.isShape && (size.x == 0.0f || size.y == 0.0f)) {
	size = glm::vec2 (scene_height);
    }

    if (texture != nullptr) {
	this->m_texture = std::move (texture);
    } else {
	this->detectTexture ();
    }

    // detect texture (if any)
    if (this->m_texture == nullptr) {
	if (this->m_image.model->solidlayer && size.x == 0.0f && size.y == 0.0f) {
	    size.x = scene_width;
	    size.y = scene_height;
	}
	// if (this->m_image->isSolid ()) // layer receives cursor events:
	// https://docs.wallpaperengine.io/en/scene/scenescript/reference/event/cursor.html same applies to effects
	// TODO: create a dummy texture of correct size, fbo constructors should be enough, but this should be properly
	// handled
	this->m_texture = std::make_shared<CFBO> (
	    "", TextureFormat_ARGB8888, TextureFlags_NoFlags, 1, size.x, size.y, size.x, size.y
	);
    }

    // If the wallpaper doesn't specify a size, fall back to the texture or model dimensions
    if ((size.x == 0.0f || size.y == 0.0f) && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    } else if (
	(size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->width.has_value ()
	&& this->getImage ().model->height.has_value ()
    ) {
	size.x = static_cast<float> (this->getImage ().model->width.value ());
	size.y = static_cast<float> (this->getImage ().model->height.value ());
    }

    // autosize: mesh quad uses the texture's native pixel dimensions
    if (this->getImage ().model->autosize && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    }

    // fullscreen layers should use the whole projection's size
    if (this->getImage ().model->fullscreen) {
	size = { scene_width, scene_height };
	origin = { scene_width / 2, scene_height / 2, 0 };

	// TODO: CHANGE ALIGNMENT TOO?
    }

    this->m_size = size;

    glm::vec2 scaledSize = size * glm::vec2 (scale);

    // calculate the center and shift from there
    this->m_pos.x = origin.x - (scaledSize.x / 2);
    this->m_pos.w = origin.y + (scaledSize.y / 2);
    this->m_pos.z = origin.x + (scaledSize.x / 2);
    this->m_pos.y = origin.y - (scaledSize.y / 2);

    if (this->getAlignment ().find ("top") != std::string::npos) {
	this->m_pos.y -= scaledSize.y / 2;
	this->m_pos.w -= scaledSize.y / 2;
    } else if (this->getAlignment ().find ("bottom") != std::string::npos) {
	this->m_pos.y += scaledSize.y / 2;
	this->m_pos.w += scaledSize.y / 2;
    }

    if (this->getAlignment ().find ("left") != std::string::npos) {
	this->m_pos.x += scaledSize.x / 2;
	this->m_pos.z += scaledSize.x / 2;
    } else if (this->getAlignment ().find ("right") != std::string::npos) {
	this->m_pos.x -= scaledSize.x / 2;
	this->m_pos.z -= scaledSize.x / 2;
    }

    // wallpaper engine
    this->m_pos.x -= scene_width / 2;
    this->m_pos.y = scene_height / 2 - this->m_pos.y;
    this->m_pos.z -= scene_width / 2;
    this->m_pos.w = scene_height / 2 - this->m_pos.w;

    // register both FBOs into the scene
    std::ostringstream nameA, nameB;

    // TODO: determine when _rt_imageLayerComposite and _rt_imageLayerAlbedo is used
    nameA << "_rt_imageLayerComposite_" << this->getImage ().id << "_a";
    nameB << "_rt_imageLayerComposite_" << this->getImage ().id << "_b";

    this->m_currentMainFBO = this->m_mainFBO = scene.create (
	nameA.str (), TextureFormat_ARGB8888, this->m_texture->getFlags (), 1, { size.x, size.y }, { size.x, size.y }
    );
    this->m_currentSubFBO = this->m_subFBO = scene.create (
	nameB.str (), TextureFormat_ARGB8888, this->m_texture->getFlags (), 1, { size.x, size.y }, { size.x, size.y }
    );

    // build a list of vertices, these might need some change later (or maybe invert the camera)
    // measured: shaders get the corners around the middle of the layer, without its scale and with y up
    const glm::vec2 corner = size / 2.0f;
    GLfloat sceneSpacePosition[] = { -corner.x, -corner.y, 0.0f, -corner.x, corner.y, 0.0f,
				     corner.x,	-corner.y, 0.0f, corner.x,  -corner.y, 0.0f,
				     -corner.x, corner.y,  0.0f, corner.x,  corner.y,  0.0f };

    float width = 1.0f;
    float height = 1.0f;

    if (this->getTexture ()->isAnimated ()) {
	// animated images use different coordinates as they're essentially a texture atlas
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }
    // calculate the correct texCoord limits for the texture based on the texture screen size and real size
    else if (
	this->getTexture () != nullptr
	&& (this->getTexture ()->getTextureWidth (0) != this->getTexture ()->getRealWidth ()
	    || this->getTexture ()->getTextureHeight (0) != this->getTexture ()->getRealHeight ())
    ) {
	// Account for padding in non-power-of-two textures: clamp UVs to the real content
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }

    // TODO: RECALCULATE THESE POSITIONS FOR PASSTHROUGH SO THEY TAKE THE RIGHT PART OF THE TEXTURE
    float x = 0.0f;
    float y = 0.0f;

    if (this->getTexture ()->isAnimated ()) {
	// animations should be copied completely
	x = 0.0f;
	y = 0.0f;
	width = 1.0f;
	height = 1.0f;
    }

    GLfloat realWidth = size.x;
    GLfloat realHeight = size.y;
    GLfloat realX = 0.0;
    GLfloat realY = 0.0;

    if (this->getImage ().model->passthrough) {
	// Passthrough shaders fill the destination FBO from texcoords and sample the scene using positions.
	// Keep the destination quad full-screen in local FBO space, but pass scene-space positions through.
	x = 0.0f;
	y = 0.0f;
	width = 1.0f;
	height = 1.0f;
	realX = this->m_pos.x;
	realY = this->m_pos.w;
	realWidth = this->m_pos.z;
	realHeight = this->m_pos.y;

	if (this->getImage ().model->fullscreen) {
	    realX = -1.0;
	    realY = -1.0;
	    realWidth = 1.0;
	    realHeight = 1.0;
	}
    }

    GLfloat texcoordCopy[] = { x, height, x, y, width, height, width, height, x, y, width, y };

    GLfloat copySpacePosition[] = { realX,     realHeight, 0.0f, realX, realY, 0.0f, realWidth, realHeight, 0.0f,
				    realWidth, realHeight, 0.0f, realX, realY, 0.0f, realWidth, realY,      0.0f };

    GLfloat texcoordPass[] = { 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };

    GLfloat passSpacePosition[]
	= { -1.0, 1.0, 0.0f, -1.0, -1.0, 0.0f, 1.0, 1.0, 0.0f, 1.0, 1.0, 0.0f, -1.0, -1.0, 0.0f, 1.0, -1.0, 0.0f };

    // bind vertex list to the openGL buffers
    glGenBuffers (1, &this->m_sceneSpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_sceneSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (sceneSpacePosition), sceneSpacePosition, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_copySpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_copySpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (copySpacePosition), copySpacePosition, GL_STATIC_DRAW);

    // bind pass' vertex list to the openGL buffers
    glGenBuffers (1, &this->m_passSpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_passSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (passSpacePosition), passSpacePosition, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_texcoordCopy);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordCopy);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordCopy), texcoordCopy, GL_STATIC_DRAW);

    this->m_hasPuppetMesh = this->loadPuppetMesh ({ x, y }, { width, height });

    glGenBuffers (1, &this->m_texcoordPass);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordPass);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordPass), texcoordPass, GL_STATIC_DRAW);

    // compute the center of the image in scene space for rotation
    this->m_sceneCenter
	= glm::vec3 ((this->m_pos.x + this->m_pos.z) / 2.0f, (this->m_pos.y + this->m_pos.w) / 2.0f, 0.0f);

    this->m_modelViewProjectionScreen
	= this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt ();

    if (this->getImage ().model->passthrough) {
	this->m_modelViewProjectionCopy = this->m_modelViewProjectionScreen;
    } else {
	this->m_modelViewProjectionCopy = glm::ortho<float> (0.0, size.x, 0.0, size.y);
    }
    this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    this->m_modelMatrix = glm::ortho<float> (0.0, size.x, 0.0, size.y);
    this->m_viewProjectionMatrix = glm::mat4 (1.0);

    // ensure the input texture is marked as used
    // this makes video playback start if it's not already
    this->m_texture->incrementUsageCount ();
}

CImage::~CImage () {
    this->m_texture->decrementUsageCount ();

    // delete passes first as they depend on the image's data
    for (auto* pass : this->m_ownedPasses) {
	delete pass;
    }

    this->m_passes.clear ();

    // free any gl resources
    glDeleteBuffers (1, &this->m_sceneSpacePosition);
    glDeleteBuffers (1, &this->m_copySpacePosition);
    glDeleteBuffers (1, &this->m_passSpacePosition);
    glDeleteBuffers (1, &this->m_texcoordCopy);
    glDeleteBuffers (1, &this->m_texcoordPass);
    if (this->m_puppetSpacePosition != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetSpacePosition);
    }
    if (this->m_puppetTexCoord != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetTexCoord);
    }
    if (this->m_puppetTexCoordPass != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetTexCoordPass);
    }
    if (this->m_puppetIndices != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetIndices);
    }
}

bool CImage::loadPuppetMesh (const glm::vec2& from, const glm::vec2& to) {
    if (!this->getImage ().model->puppet.has_value ()) {
	return false;
    }

    const std::string& filename = *this->getImage ().model->puppet;

    try {
	const auto stream = this->getScene ().getScene ().project.assetLocator->read (filename);
	this->m_skeleton.setModel (
	    PuppetModel::parse ({ std::istreambuf_iterator<char> (*stream), std::istreambuf_iterator<char> () })
	);
    } catch (const std::exception& ex) {
	sLog.error ("Could not load puppet mesh ", filename, ": ", ex.what ());
	return false;
    }

    const auto& puppet = this->m_skeleton.getModel ();

    glGenBuffers (1, &this->m_puppetSpacePosition);

    glGenBuffers (1, &this->m_puppetTexCoord);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetTexCoord);
    glBufferData (
	GL_ARRAY_BUFFER, puppet.texcoords.size () * sizeof (glm::vec2), puppet.texcoords.data (),
	GL_STATIC_DRAW
    );

    // these are for the texture, but the picture that comes out of effects has only the part that's in use
    std::vector<glm::vec2> texcoords = puppet.texcoords;
    for (auto& texcoord : texcoords) {
	texcoord = (texcoord - from) / (to - from);
    }

    glGenBuffers (1, &this->m_puppetTexCoordPass);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetTexCoordPass);
    glBufferData (GL_ARRAY_BUFFER, texcoords.size () * sizeof (glm::vec2), texcoords.data (), GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_puppetIndices);
    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, this->m_puppetIndices);
    glBufferData (
	GL_ELEMENT_ARRAY_BUFFER, puppet.indices.size () * sizeof (GLushort), puppet.indices.data (),
	GL_STATIC_DRAW
    );

    sLog.out (
	"Loaded puppet mesh ", filename, " version=", puppet.version, " blocks=", puppet.meshBlocks,
	" vertices=", puppet.positions.size (), " bones=", puppet.bones.size (),
	" animations=", puppet.animations.size ()
    );

    return true;
}

void CImage::updatePuppetPositionBuffer () {
    // the mesh is centered with y up, the same as the corners of a layer in the scene
    std::vector<glm::vec3> positions;
    positions.reserve (this->m_skeleton.getModel ().positions.size ());
    for (const auto& position : this->m_skeleton.getModel ().pose (this->m_skeleton.getPlaying ())) {
	positions.emplace_back (position, 0.0f);
    }

    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, positions.size () * sizeof (glm::vec3), positions.data (), GL_DYNAMIC_DRAW);
}

void CImage::setupPuppetGeometryCallback (Effects::CPass* pass) const {
    const GLuint texcoords = pass == this->m_passes.front () ? this->m_puppetTexCoord : this->m_puppetTexCoordPass;

    pass->setGeometryCallback (
	[this, pass, texcoords] () {
	    const GLint position = glGetAttribLocation (pass->getProgramID (), "a_Position");
	    const GLint texCoord = glGetAttribLocation (pass->getProgramID (), "a_TexCoord");

	    if (position >= 0) {
		glEnableVertexAttribArray (position);
		glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetSpacePosition);
		glVertexAttribPointer (position, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }

	    if (texCoord >= 0) {
		glEnableVertexAttribArray (texCoord);
		glBindBuffer (GL_ARRAY_BUFFER, texcoords);
		glVertexAttribPointer (texCoord, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }
	},
	[this] () {
	    // The mesh is flat, so culling never removes anything that should be hidden. But a mirrored layer would
	    // vanish as a whole
	    const GLboolean cullWasEnabled = glIsEnabled (GL_CULL_FACE);
	    glDisable (GL_CULL_FACE);
	    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, this->m_puppetIndices);
	    glDrawElements (GL_TRIANGLES, static_cast<GLsizei> (this->m_skeleton.getModel ().indices.size ()), GL_UNSIGNED_SHORT, nullptr);
	    if (cullWasEnabled) {
		glEnable (GL_CULL_FACE);
	    }
	},
	[pass] () {
	    const GLint position = glGetAttribLocation (pass->getProgramID (), "a_Position");
	    const GLint texCoord = glGetAttribLocation (pass->getProgramID (), "a_TexCoord");

	    if (position >= 0) {
		glDisableVertexAttribArray (position);
	    }

	    if (texCoord >= 0) {
		glDisableVertexAttribArray (texCoord);
	    }
	}
    );
}

void CImage::setup () {
    // do not double-init stuff, that's bad!
    if (this->m_initialized) {
	return;
    }

    // some scripts live on a solid layer without any size, there's nothing to see of it
    if (this->m_image.model->solidlayer && this->m_image.isEmpty) {
	return;
    }

    // a compose layer without effects isn't drawn, but other layers can still take its picture: what's behind it
    this->m_holdsLayers = this->m_image.model->passthrough && !this->m_image.model->fullscreen
	&& this->getScene ().getCamera ().isOrthogonal ()
	&& std::ranges::any_of (this->getScene ().getScene ().objects, [this] (const auto& object) {
	       return object->parent == this->getId ();
	   });
    if (this->m_image.model->passthrough && this->m_image.effects.empty () && !this->m_usedByOthers
	&& !this->m_holdsLayers) {
	return;
    }

    const auto& debug = this->getScene ().getContext ().getApp ().getContext ().settings.render.debug;

    if (!debug.baseOnly) {
	for (int index = -1; const auto& cur : this->m_image.effects) {
	    index++;

	    if (std::ranges::find (debug.skipEffects, static_cast<int> (cur->id)) != debug.skipEffects.end ()) {
		continue;
	    }

	    this->m_effects.push_back ({ .effect = *cur, .index = index });
	}
    }

    this->arrangePasses ();

    CRenderable::setup ();

    this->m_initialized = true;
}

void CImage::arrangePasses () {
    const auto& debug = this->getScene ().getContext ().getApp ().getContext ().settings.render.debug;
    const bool isPassthrough = this->m_image.model->passthrough;

    for (auto& cur : this->m_effects) {
	cur.shown = cur.effect.visible->value->getBool ();
    }

    this->m_passes.clear ();
    this->m_finalPass = {};
    this->m_backdrop = nullptr;
    this->m_onlyForOthers
	= isPassthrough && !this->m_holdsLayers && std::ranges::none_of (this->m_effects, &EffectPasses::shown);

    // the scripts of an effect have to run even if nothing is shown yet, they can be the ones that show it
    const auto isNeeded = [] (const EffectPasses& effect) {
	return effect.shown || effect.effect.visible->value->getScriptSource ().has_value ();
    };

    if (this->m_onlyForOthers && !this->m_usedByOthers && std::ranges::none_of (this->m_effects, isNeeded)) {
	return;
    }

    if (this->m_basePasses.empty ()) {
	this->buildBasePasses ();
    }

    this->m_passes = this->m_basePasses;

    // hidden effects are built when somebody shows them for the first time
    for (auto& cur : this->m_effects) {
	if (!cur.built && isNeeded (cur)) {
	    this->buildEffect (cur);
	}

	if (cur.shown) {
	    this->m_passes.insert (this->m_passes.end (), cur.passes.begin (), cur.passes.end ());
	}
    }

    // the same as without effects, but because none of them could be loaded
    if (isPassthrough && !this->m_holdsLayers && this->m_passes.size () == this->m_basePasses.size ()) {
	this->m_onlyForOthers = true;
    }

    if (this->m_onlyForOthers && !this->m_usedByOthers) {
	this->m_passes.clear ();
	return;
    }

    if (const auto tint = findMagentaCompositeTint (this->m_image, debug.skipEffects); !debug.baseOnly && tint) {
	if (this->m_tintPass == nullptr) {
	    this->buildTintPass (*tint);
	}

	this->m_passes.push_back (this->m_tintPass);
    }

    const bool hasEffects = this->m_passes.size () > this->m_basePasses.size ();
    // measured: texts with effects are not added to what's behind them. Modes 8, 11, 13, 30 and 32 work
    const bool isPlain = this->m_layer != nullptr && hasEffects
	&& this->m_image.colorBlendMode->value->getInt () == BLEND_ADDITIVE;

    // extra render pass if there's any blending to be done
    if (!debug.baseOnly && !isPlain && this->m_image.colorBlendMode->value->getInt () > 0) {
	if (this->m_colorBlendPass == nullptr) {
	    this->buildColorBlendPass ();
	}

	this->m_passes.push_back (this->m_colorBlendPass);
    }

    // measured: effects get the picture of a puppet as it is in its file, only what comes out of them is deformed
    if (this->m_hasPuppetMesh && this->m_passes.size () > 1 && this->m_passes.back () != this->m_colorBlendPass) {
	if (this->m_puppetPass == nullptr) {
	    this->buildPuppetPass ();
	}

	this->m_passes.push_back (this->m_puppetPass);
    }

    // the layers inside need a picture to be drawn into, so there has to be something after it
    if (this->m_holdsLayers && this->m_passes.size () == 1) {
	if (this->m_plainPass == nullptr) {
	    this->m_plainPass = this->buildPassthrough ();
	}

	this->m_passes.push_back (this->m_plainPass);
    }

    for (auto* pass : this->m_passes) {
	pass->setBlendingMode (pass->getPass ().blending);
	pass->setLayerColors (
	    pass == this->m_colorBlendPass || pass == this->m_puppetPass
		    || (this->m_holdsLayers && pass == this->m_passes.front ())
		? CPass::LayerColors::Never
		: CPass::LayerColors::UnlessSet
	);
    }

    // if there's more than one pass the blendmode has to be moved from the beginning to the end
    if (this->m_passes.size () > 1) {
	const auto first = this->m_passes.begin ();
	const auto last = this->m_passes.rbegin ();

	(*last)->setBlendingMode ((*first)->getBlendingMode ());
	(*first)->setBlendingMode (BlendingMode_Normal);
    }

    // measured: others get the same picture of a text as its effects
    if (this->m_layer != nullptr && (hasEffects || this->m_usedByOthers)) {
	this->m_backdrop = std::make_unique<Backdrop> ();
	this->m_passes.front ()->setBlendingMode (BlendingMode_Translucent);
    }

    this->setupPasses ();
}

void CImage::buildBasePasses () {
    // copy pass to the composite layer
    for (const auto& cur : this->getImage ().model->material->passes) {
	const auto passFBOProvider = std::make_shared<FBOProvider> (this);

	// See m_fullFrameBufferShadows' declaration: a pass whose material explicitly reads
	// "_rt_FullFrameBuffer" needs a shadow snapshot registered under that same name in ITS
	// OWN FBOProvider, in case it ends up being this object's final, untargeted pass (which
	// writes directly into that same buffer). MUST happen before the CPass below is
	// constructed: CPass's constructor resolves and caches its texture bindings immediately
	// (setupShaders() -> setupTextureUniforms()), so registering the shadow afterward is too
	// late -- it would already have resolved and cached the real, unshadowed FBO.
	const bool readsFullFrameBuffer = std::ranges::any_of (
	    cur->textures | std::views::values, [] (const std::string& tex) { return tex == "_rt_FullFrameBuffer"; }
	);

	std::shared_ptr<const CFBO> shadowFBO;
	if (readsFullFrameBuffer) {
	    const auto sceneFBO = this->getScene ().getFBO ();
	    const auto sceneW = static_cast<float> (sceneFBO->getRealWidth ());
	    const auto sceneH = static_cast<float> (sceneFBO->getRealHeight ());

	    shadowFBO = passFBOProvider->create (
		"_rt_FullFrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, { sceneW, sceneH },
		{ sceneW, sceneH }
	    );
	}

	auto* newPass = new CPass (*this, passFBOProvider, *cur, std::nullopt, std::nullopt, std::nullopt);
	this->m_ownedPasses.push_back (newPass);
	this->m_basePasses.push_back (newPass);

	if (shadowFBO) {
	    this->m_fullFrameBufferShadows.push_back ({ newPass, shadowFBO });
	}
    }
}

void CImage::buildEffect (EffectPasses& built) {
    const auto* cur = &built.effect;
    const int index = built.index;
    std::vector<CPass*> passes;
    const auto add = [&] (CPass* pass) {
	this->m_ownedPasses.push_back (pass);
	passes.push_back (pass);
    };

    built.built = true;

    // one bad effect must not take the whole layer with it. All of its passes are left out then, the last one of an
    // incomplete effect would draw into one of its own framebuffers and the layer would be gone
    try {
	const auto fboProvider = std::make_shared<FBOProvider> (this);

	// create all the fbos for this effect
	for (const auto& fbo : cur->effect->fbos) {
	    this->m_effectFBOs.emplace_back (
		fboProvider->create (*fbo, this->m_texture->getFlags (), this->getSize ()), fbo.get ()
	    );
	}

	// TODO: MAKE USE OF ZIP OPERATOR IN BOOST? WAY OVERKILL JUST FOR THIS...

	auto curEffect = cur->effect->passes.begin ();
	auto endEffect = cur->effect->passes.end ();
	auto curOverride = cur->passOverrides.begin ();
	auto endOverride = cur->passOverrides.end ();

	for (; curEffect != endEffect; ++curEffect) {
	    if (!(*curEffect)->material.has_value ()) {
		if (!(*curEffect)->command.has_value ()) {
		    sLog.error ("Pass without material and command not supported");
		    continue;
		}

		if (!(*curEffect)->source.has_value ()) {
		    sLog.error ("Pass without material and source not supported");
		    continue;
		}

		if (!(*curEffect)->target.has_value ()) {
		    sLog.error ("Pass without material and target not supported");
		    continue;
		}

		if ((*curEffect)->command == Command_Swap) {
		    const auto first = fboProvider->find (*(*curEffect)->source);
		    const auto second = fboProvider->find (*(*curEffect)->target);

		    if (first == nullptr || second == nullptr || passes.empty ()) {
			sLog.error ("Cannot swap ", *(*curEffect)->source, " and ", *(*curEffect)->target);
		    } else {
			this->m_exchanges.push_back ({ .after = passes.back (), .first = first, .second = second });
		    }
		    continue;
		}

		auto virtualPass
		    = std::make_unique<MaterialPass> (MaterialPass { .blending = BlendingMode_Normal,
								     .cullmode = CullingMode_Disable,
								     .depthtest = DepthtestMode_Disabled,
								     .depthwrite = DepthwriteMode_Disabled,
								     .shader = "commands/copy",
								     .textures = { { 0, *(*curEffect)->source } },
								     .combos = {},
								     .constants = {} });

		const auto& config = *this->m_virtualPassess.emplace_back (std::move (virtualPass));

		// build a pass for a copy shader
		add (new CPass (
		    *this, fboProvider, config, std::nullopt, std::nullopt, (*curEffect)->target.value ()
		));
	    } else {
		for (auto& pass : (*curEffect)->material.value ()->passes) {
		    const auto override = curOverride != endOverride
			? **curOverride
			: std::optional<std::reference_wrapper<const ImageEffectPassOverride>> (std::nullopt);
		    const auto target = (*curEffect)->target.has_value ()
			? *(*curEffect)->target
			: std::optional<std::reference_wrapper<std::string>> (std::nullopt);

		    add (
			new CPass (
			    *this, fboProvider, *pass, override, (*curEffect)->binds, target, index,
			    static_cast<int> (std::distance (cur->effect->passes.begin (), curEffect))
			)
		    );
		}

		if (curOverride != endOverride) {
		    ++curOverride;
		}
	    }
	}

	built.passes = std::move (passes);
    } catch (const std::exception& e) {
	sLog.error (
	    "Failed to setup effect ", cur->id, " on object ", this->getId (), ", skipping this effect: ", e.what ()
	);
    }

    if (cur->visible->value->getScriptSource ().has_value ()) {
	this->getScene ().getScriptEngine ().queueScript (
	    "visible", *cur->visible->value, { .object = &this->getScriptLayer (), .effect = index },
	    Scripting::ValueKind::Boolean
	);
    }
}

void CImage::buildTintPass (const glm::vec3& tint) {
    auto tintOverride = std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
	.id = -1,
	.combos = {
	    { "BLENDMODE", 30 },
	},
	.constants = {},
	.textures = {},
    });
    tintOverride->constants.emplace ("color", UserSettingBuilder::fromValue (tint));
    tintOverride->constants.emplace ("alpha", UserSettingBuilder::fromValue (1.0f));

    this->m_materials.compatibilityMaterials.emplace_back (
	MaterialParser::load (this->getScene ().getScene ().project, "materials/effects/tint.json")
    );
    this->m_materials.compatibilityOverrides.emplace_back (std::move (tintOverride));

    this->m_tintPass = new CPass (
	*this, std::make_shared<FBOProvider> (this),
	**this->m_materials.compatibilityMaterials.back ()->passes.begin (),
	*this->m_materials.compatibilityOverrides.back (), std::nullopt, std::nullopt
    );
    this->m_ownedPasses.push_back (this->m_tintPass);
}

CPass* CImage::buildPassthrough () {
    this->m_materials.compatibilityMaterials.emplace_back (
	MaterialParser::load (this->getScene ().getScene ().project, "materials/util/effectpassthrough.json")
    );
    this->m_materials.compatibilityOverrides.emplace_back (std::make_unique<ImageEffectPassOverride> ());

    auto* pass = new CPass (
	*this, std::make_shared<FBOProvider> (this),
	**this->m_materials.compatibilityMaterials.back ()->passes.begin (),
	*this->m_materials.compatibilityOverrides.back (), std::nullopt, std::nullopt
    );
    this->m_ownedPasses.push_back (pass);
    return pass;
}

void CImage::buildPuppetPass () { this->m_puppetPass = this->buildPassthrough (); }

void CImage::buildColorBlendPass () {
    this->m_materials.colorBlending.material
	= MaterialParser::load (this->getScene ().getScene ().project, "materials/util/effectpassthrough.json");
    this->m_materials.colorBlending.override = std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
	.id = -1,
	.combos = {
	    {"BLENDMODE", this->m_image.colorBlendMode->value->getInt()},
	},
	.constants = {},
	.textures = {},
    });

    // This pass has no explicit target, so it's the object's final pass and renders straight
    // to getScene().getFBO() -- which IS "_rt_FullFrameBuffer" (see CWallpaper::setupFramebuffers()).
    // Its shader (genericimage3, BLENDMODE combo) reads g_Texture4, whose hidden default is also
    // "_rt_FullFrameBuffer" -- sampling the same texture this draw call is writing to, a read/write
    // hazard undefined by the GL spec. Same bug class as CParticle's REFRACT combo; same fix: shadow
    // the reserved name with a local snapshot FBO so resolveFBO() finds it before the real one.
    const auto colorBlendFBOProvider = std::make_shared<FBOProvider> (this);
    const auto sceneFBO = this->getScene ().getFBO ();
    const auto sceneW = static_cast<float> (sceneFBO->getRealWidth ());
    const auto sceneH = static_cast<float> (sceneFBO->getRealHeight ());

    this->m_colorBlendShadowFBO = colorBlendFBOProvider->create (
	"_rt_FullFrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, { sceneW, sceneH },
	{ sceneW, sceneH }
    );

    this->m_colorBlendPass = new CPass (
	*this, colorBlendFBOProvider, **this->m_materials.colorBlending.material->passes.begin (),
	*this->m_materials.colorBlending.override, std::nullopt, std::nullopt
    );
    this->m_ownedPasses.push_back (this->m_colorBlendPass);
}

void CImage::setupPasses () {
    // do a pass on everything and setup proper inputs and values
    this->m_currentMainFBO = this->m_mainFBO;
    this->m_currentSubFBO = this->m_subFBO;
    std::shared_ptr<const CFBO> drawTo = this->m_currentMainFBO;
    std::shared_ptr<const TextureProvider> asInput = this->getTexture ();
    GLuint texcoord = this->getTexCoordCopy ();

    auto cur = this->m_passes.begin ();
    auto end = this->m_passes.end ();
    bool first = true;
    bool inTargetEffectSequence = false;
    std::shared_ptr<const TextureProvider> effectInput = nullptr;

    for (; cur != end; ++cur) {
	// TODO: PROPERLY CHECK EFFECT'S VISIBILITY AND TAKE IT INTO ACCOUNT
	// TODO: THIS REQUIRES ON-THE-FLY EVALUATION OF EFFECTS VISIBILITY TO FIGURE OUT
	// TODO: WHICH ONE IS THE LAST + A FEW OTHER THINGS
	Effects::CPass* pass = *cur;
	std::shared_ptr<const CFBO> prevDrawTo = drawTo;
	bool writesToTarget = false;
	const bool isFirstPass = first;
	GLuint spacePosition = isFirstPass ? this->getCopySpacePosition () : this->getPassSpacePosition ();
	const glm::mat4* projection
	    = (isFirstPass) ? &this->m_modelViewProjectionCopy : &this->m_modelViewProjectionPass;
	const glm::mat4* inverseProjection
	    = (isFirstPass) ? &this->m_modelViewProjectionCopyInverse : &this->m_modelViewProjectionPassInverse;
	first = false;

	// the same pass can have been the last one before an effect was shown
	pass->setGeometryCallback (nullptr, nullptr, nullptr);

	// lights shine on the layer where it is in the scene, also while it's drawn into its own picture
	const glm::mat4* model = isFirstPass ? &this->m_modelMatrix : &this->m_modelMatrixPass;
	const glm::mat4* viewProjection = isFirstPass ? &this->m_viewProjectionMatrixCopy : &this->m_viewProjectionMatrix;
	pass->setModelMatrix (model);
	pass->setNormalModelMatrix (&this->m_normalModelMatrix);
	pass->setViewProjectionMatrix (viewProjection);

	writesToTarget = this->configurePassTarget (pass, drawTo, asInput, effectInput, inTargetEffectSequence);
	// determine if it's the last element in the list as this is a screen-copy-like process
	// TODO: PROPERLY CHECK IF THIS IS ALL THAT'S NEEDED
	if (!writesToTarget && std::next (cur) == end) {
	    // TODO: PROPERLY CHECK EFFECT'S VISIBILITY AND TAKE IT INTO ACCOUNT
	    // where it ends up is decided in every frame, see aimFinalPass
	    this->m_finalPass = {
		.pass = pass,
		.layerFBO = drawTo,
		.layerPosition = spacePosition,
		.layerModel = model,
		.layerViewProjection = viewProjection,
		.layerProjection = projection,
		.layerProjectionInverse = inverseProjection,
		// the parts of a puppet cover each other
		.blending = this->m_hasPuppetMesh ? BlendingMode_Translucent : pass->getBlendingMode (),
	    };
	}

	pass->setDestination (drawTo);
	pass->setInput (asInput);
	pass->setPreviousInput (inTargetEffectSequence ? effectInput : nullptr);
	pass->setPosition (spacePosition);
	pass->setTexCoord (texcoord);
	pass->setModelViewProjectionMatrix (projection);
	pass->setModelViewProjectionMatrixInverse (inverseProjection);

	if (!isFirstPass) {
	    this->setPassEffectMatrices (pass);
	}

	texcoord = this->getTexCoordPass ();

	if (writesToTarget) {
	    asInput = drawTo;
	    drawTo = prevDrawTo;
	} else {
	    drawTo = prevDrawTo;
	    this->pinpongFramebuffer (&drawTo, &asInput);
	    inTargetEffectSequence = false;
	    effectInput = nullptr;
	}
    }
}

bool CImage::isShown () const {
    return this->getImage ().visible->value->getBool () && this->ancestorsVisible (this->getImage ());
}

void CImage::setPassEffectMatrices (Effects::CPass* pass) const {
    pass->setEffectMatrices (
	&this->m_effectMatrices.pass, &this->m_effectMatrices.passProjection,
	&this->m_effectMatrices.passProjectionInverse
    );
}

void CImage::aimFinalPass (bool atScene) {
    const auto& final = this->m_finalPass;

    if (atScene) {
	final.pass->setDestination (this->getScene ().getFBO ());
	final.pass->setPosition (this->getSceneSpacePosition ());
	final.pass->setModelViewProjectionMatrix (&this->m_modelViewProjectionLayer);
	final.pass->setModelViewProjectionMatrixInverse (&this->m_modelViewProjectionLayerInverse);
	// lit layers use these two instead of the combined one
	final.pass->setModelMatrix (&this->m_effectMatrices.layer);
	final.pass->setViewProjectionMatrix (&this->m_viewProjectionMatrixLayer);
	final.pass->setBlendingMode (final.blending);
	// effects don't know about the scene, but what is in front of the layer has to stay there
	if (const auto& passes = this->getImage ().model->material->passes; this->isInSpace () && !passes.empty ()) {
	    final.pass->setDepthModes (passes.front ()->depthtest, passes.front ()->depthwrite);
	}
    } else {
	final.pass->setDestination (final.layerFBO);
	final.pass->setPosition (final.layerPosition);
	final.pass->setModelViewProjectionMatrix (final.layerProjection);
	final.pass->setModelViewProjectionMatrixInverse (final.layerProjectionInverse);
	final.pass->setModelMatrix (final.layerModel);
	final.pass->setViewProjectionMatrix (final.layerViewProjection);
	if (final.layerPosition == this->m_passSpacePosition) {
	    this->setPassEffectMatrices (final.pass);
	}
	// the picture of the last frame is still in there, except when what's behind the text was just put there
	const bool ontoBackdrop = this->m_backdrop != nullptr && this->m_passes.size () == 1;
	final.pass->setBlendingMode (ontoBackdrop ? BlendingMode_Translucent : BlendingMode_Normal);
	final.pass->setDepthModes (final.pass->getPass ().depthtest, final.pass->getPass ().depthwrite);
    }

    // others get the picture of a puppet without its shape
    if (this->m_hasPuppetMesh && atScene) {
	this->setupPuppetGeometryCallback (final.pass);
    } else if (this->m_hasPuppetMesh) {
	final.pass->setGeometryCallback (nullptr, nullptr, nullptr);
    }
}

bool CImage::canHoldLayers () const {
    return this->m_initialized && this->getImage ().model->passthrough && !this->getImage ().model->fullscreen;
}

void CImage::renderInside (CPass& background) {
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_mainFBO->getFramebuffer ());
    glDepthMask (true);
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (this->getImage ().copyBackground) {
	background.render ();
    }

    // without any width or height there's no way to tell where anything is in it
    if (const glm::mat4& place = this->m_effectMatrices.passProjection; std::abs (glm::determinant (place)) > 1e-12f) {
	this->getScene ().drawInside (*this, this->m_mainFBO, glm::inverse (place));
	glColorMask (true, true, true, true);
    }
    this->m_mainFBO->markChanged ();
}

void CImage::renderFinalPass (bool shown) {
    if (this->m_usedByOthers) {
	this->aimFinalPass (false);
	this->m_finalPass.pass->render ();

	// the others only ever read the first one
	if (this->m_finalPass.layerFBO == this->m_subFBO) {
	    const auto width = static_cast<GLint> (this->m_mainFBO->getRealWidth ());
	    const auto height = static_cast<GLint> (this->m_mainFBO->getRealHeight ());

	    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_subFBO->getFramebuffer ());
	    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_mainFBO->getFramebuffer ());
	    glBlitFramebuffer (0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}
    }

    const auto& debug = this->getScene ().getContext ().getApp ().getContext ().settings.render.debug;

    if (shown && !this->m_onlyForOthers && !(debug.noSolidFinal && this->getImage ().model->solidlayer)) {
	this->aimFinalPass (true);
	// only the scene is never see-through
	glColorMask (true, true, true, this->getScene ().getPicture () != nullptr);
	this->m_finalPass.pass->render ();
    }
}

bool CImage::configurePassTarget (
    Effects::CPass* pass, std::shared_ptr<const CFBO>& drawTo, const std::shared_ptr<const TextureProvider>& asInput,
    std::shared_ptr<const TextureProvider>& effectInput, bool& inTargetEffectSequence
) {
    if (!pass->getTarget ().has_value ()) {
	return false;
    }

    const std::string target = pass->getTarget ().value ();
    std::shared_ptr<const CFBO> resolved = pass->getFBOProvider ()->find (target);
    if (resolved == nullptr) {
	resolved = this->getScene ().findFBO (target);
    }
    if (resolved == nullptr) {
	sLog.error (
	    "Pass target FBO '", target, "' could not be resolved for object ", pass->getRenderable ().getId (),
	    " shader=", pass->getPass ().shader
	);
	return false;
    }

    if (!inTargetEffectSequence) {
	effectInput = asInput;
	inTargetEffectSequence = true;
    }
    drawTo = resolved;
    return true;
}

void CImage::pinpongFramebuffer (std::shared_ptr<const CFBO>* drawTo, std::shared_ptr<const TextureProvider>* asInput) {
    // temporarily store FBOs used
    std::shared_ptr<const CFBO> currentMainFBO = this->m_currentMainFBO;
    std::shared_ptr<const CFBO> currentSubFBO = this->m_currentSubFBO;

    if (drawTo != nullptr) {
	*drawTo = currentSubFBO;
    }
    if (asInput != nullptr) {
	*asInput = currentMainFBO;
    }

    // swap the FBOs
    this->m_currentMainFBO = currentSubFBO;
    this->m_currentSubFBO = currentMainFBO;
}

void CImage::render () {
    // Always advance, regardless of visibility/initialization — matches the old global-clock
    // behavior, which never depended on either.
    this->advanceAnimationTime ();

    // do not try to render something that did not initialize successfully
    if (!this->m_initialized) {
	return;
    }

    const bool shown = this->isShown ();

    if (!shown && !this->m_usedByOthers) {
	return;
    }

    // scripts can move layers into others and out of them
    const bool holdsLayers = this->getScene ().hasInside (*this);

    // settings and scripts can show or hide effects at any time
    if (holdsLayers != this->m_holdsLayers || std::ranges::any_of (this->m_effects, [] (const EffectPasses& cur) {
	    return cur.shown != cur.effect.visible->value->getBool ();
	})) {
	this->m_holdsLayers = holdsLayers;
	try {
	    this->arrangePasses ();
	} catch (const std::exception& e) {
	    sLog.error ("Failed to change the effects of object ", this->getId (), ": ", e.what ());
	    this->m_passes.clear ();
	}
    }

    if (this->m_passes.empty ()) {
	return;
    }

    glColorMask (true, true, true, true);

    // Always update screen transform (handles rotation + parallax dynamically)
    this->updateScreenSpacePosition ();

    if (this->m_hasPuppetMesh) {
	this->updatePuppetPositionBuffer ();
    }

#if !NDEBUG
    std::string str = "Image ";

    if (this->getScene ().getScene ().camera.bloom.enabled->value->getBool () && this->getId () == -1) {
	str += "bloom";
    } else {
	str += this->getImage ().name + " (" + std::to_string (this->getId ()) + ", "
	    + this->getImage ().model->material->filename + ")";
    }

    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */

    if (this->m_backdrop != nullptr) {
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_mainFBO->getFramebuffer ());
	glViewport (
	    0, 0, static_cast<GLsizei> (this->m_mainFBO->getRealWidth ()),
	    static_cast<GLsizei> (this->m_mainFBO->getRealHeight ())
	);
	this->m_backdrop->draw (
	    this->getScene ().getFBO ()->getTextureID (0), { m_pos.x, m_pos.w, m_pos.z, m_pos.y },
	    this->m_modelViewProjectionScreen, this->m_backColor
	);
    }

    auto cur = this->m_passes.begin ();

    for (const auto end = this->m_passes.end (); cur != end; ++cur) {
	// Snapshot the scene's current content into the shadow FBO right before the colorBlend
	// pass reads it -- see m_colorBlendShadowFBO's declaration for why this can't just read
	// the scene FBO directly.
	//
	// This is the object's final pass, so it's the first (and only) thing writing to the
	// scene FBO this frame -- the scene FBO's alpha at this point is still whatever the FBO
	// was left with (commonly 0, transparent) rather than the fully-composited backdrop the
	// shader's design expects. genericimage3.frag's BLENDMODE path uses gl_FragColor.a as the
	// GL_BLEND source-alpha factor for this translucent-blended draw itself, and sets it from
	// this shadow's alpha (`gl_FragColor.a = screen.a`) -- so a 0 alpha here silently makes
	// this whole draw a no-op (dst = dst*(1-0) + src*0 = dst unchanged), regardless of RGB
	// content. Force the shadow's alpha to fully opaque so this compositing pass always has
	// an effect, instead of depending on incidental scene-FBO alpha state at this point.
	if (*cur == this->m_colorBlendPass && this->m_colorBlendShadowFBO) {
	    const auto sceneFBO = this->getScene ().getFBO ();
	    const GLint w = static_cast<GLint> (sceneFBO->getRealWidth ());
	    const GLint h = static_cast<GLint> (sceneFBO->getRealHeight ());

	    glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
	    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_colorBlendShadowFBO->getFramebuffer ());
	    glBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

	    GLfloat previousClearColor[4] = {};
	    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
	    glColorMask (false, false, false, true);
	    glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
	    glClear (GL_COLOR_BUFFER_BIT);
	    glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);
	    glColorMask (true, true, true, true);
	}

	// Same shadow-FBO treatment as the colorBlend pass above, for base "copy" passes whose
	// own material explicitly reads "_rt_FullFrameBuffer" (see m_fullFrameBufferShadows'
	// declaration). Confirmed via isolated testing on TechnoBeat's composelayer-based
	// audio-bar objects that this pass DOES hit the hazard whenever it ends up being the
	// object's only/final pass (e.g. all its effects invisible or absent) -- NOT, it turned
	// out, the cause of TechnoBeat's default-config black rectangle, which traced elsewhere
	// (see KNOWN_ISSUES_v4.txt NEW-38's composelayer note); this remains correct, reachable
	// defensive coverage for any composelayer-style object that does end up final-passing.
	for (const auto& shadow : this->m_fullFrameBufferShadows) {
	    if (shadow.pass != *cur) {
		continue;
	    }

	    const auto sceneFBO = this->getScene ().getFBO ();
	    const GLint w = static_cast<GLint> (sceneFBO->getRealWidth ());
	    const GLint h = static_cast<GLint> (sceneFBO->getRealHeight ());

	    glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
	    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, shadow.shadowFBO->getFramebuffer ());
	    glBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

	    GLfloat previousClearColor[4] = {};
	    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
	    glColorMask (false, false, false, true);
	    glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
	    glClear (GL_COLOR_BUFFER_BIT);
	    glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);
	    glColorMask (true, true, true, true);
	    break;
	}

	const bool startsEmpty = this->canHoldLayers () && !this->getImage ().copyBackground;
	if (cur == this->m_passes.begin () && *cur != this->m_finalPass.pass && (this->m_holdsLayers || startsEmpty)) {
	    this->renderInside (**cur);
	} else if (*cur == this->m_finalPass.pass) {
	    this->renderFinalPass (shown);
	} else {
	    (*cur)->render ();
	}

	for (const auto& [after, first, second] : this->m_exchanges) {
	    if (after == *cur) {
		first->swap (*second);
	    }
	}
    }

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}

const float& CImage::getBrightness () const { return this->m_image.brightness->value->getFloat (); }

const float& CImage::getUserAlpha () const { return this->m_image.alpha->value->getFloat (); }

const float& CImage::getAlpha () const { return this->m_image.alpha->value->getFloat (); }

const glm::vec3& CImage::getColor () const { return this->m_image.color->value->getVec3 (); }

glm::vec4 CImage::getColor4 () const {
    return glm::vec4 (this->m_image.color->value->getVec3 (), this->m_image.alpha->value->getFloat ());
}

const glm::vec3& CImage::getCompositeColor () const { return this->m_image.color->value->getVec3 (); }

glm::vec2 CImage::resolveGeometrySize (float sceneWidth, float sceneHeight, glm::vec3& origin) const {
    if (this->m_layer != nullptr) {
	return { this->m_texture->getRealWidth (), this->m_texture->getRealHeight () };
    }

    glm::vec2 size = this->getSize ();

    if ((size.x == 0.0f || size.y == 0.0f) && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    } else if (
	(size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->width.has_value ()
	&& this->getImage ().model->height.has_value ()
    ) {
	size.x = static_cast<float> (this->getImage ().model->width.value ());
	size.y = static_cast<float> (this->getImage ().model->height.value ());
    }

    if (this->getImage ().model->fullscreen) {
	size = { sceneWidth, sceneHeight };
	origin = { sceneWidth / 2.0f, sceneHeight / 2.0f, 0.0f };
    }

    return size;
}

void CImage::updateScenePosition (
    const glm::vec3& origin, const glm::vec2& size, const glm::vec3& scale, float sceneWidth, float sceneHeight
) {
    const glm::vec2 scaledSize = size * glm::vec2 (scale);
    this->m_pos.x = origin.x - (scaledSize.x / 2.0f);
    this->m_pos.w = origin.y + (scaledSize.y / 2.0f);
    this->m_pos.z = origin.x + (scaledSize.x / 2.0f);
    this->m_pos.y = origin.y - (scaledSize.y / 2.0f);

    if (this->getAlignment ().find ("top") != std::string::npos) {
	this->m_pos.y -= scaledSize.y / 2.0f;
	this->m_pos.w -= scaledSize.y / 2.0f;
    } else if (this->getAlignment ().find ("bottom") != std::string::npos) {
	this->m_pos.y += scaledSize.y / 2.0f;
	this->m_pos.w += scaledSize.y / 2.0f;
    }

    if (this->getAlignment ().find ("left") != std::string::npos) {
	this->m_pos.x += scaledSize.x / 2.0f;
	this->m_pos.z += scaledSize.x / 2.0f;
    } else if (this->getAlignment ().find ("right") != std::string::npos) {
	this->m_pos.x -= scaledSize.x / 2.0f;
	this->m_pos.z -= scaledSize.x / 2.0f;
    }

    const glm::vec2 middle = this->m_middle * glm::vec2 (scale);
    this->m_pos += glm::vec4 (middle.x, middle.y, middle.x, middle.y);

    this->m_pos.x -= sceneWidth / 2.0f;
    this->m_pos.y = sceneHeight / 2.0f - this->m_pos.y;
    this->m_pos.z -= sceneWidth / 2.0f;
    this->m_pos.w = sceneHeight / 2.0f - this->m_pos.w;
}

void CImage::uploadGeometryBuffers (const glm::vec2& size) {
    // measured: shaders get the corners around the middle of the layer, without its scale and with y up
    const glm::vec2 corner = size / 2.0f;
    GLfloat sceneSpacePosition[] = { -corner.x, -corner.y, 0.0f, -corner.x, corner.y, 0.0f,
				     corner.x,	-corner.y, 0.0f, corner.x,  -corner.y, 0.0f,
				     -corner.x, corner.y,  0.0f, corner.x,  corner.y,  0.0f };

    float width = 1.0f;
    float height = 1.0f;
    if (this->getTexture () != nullptr && !this->getTexture ()->isAnimated ()
	&& (this->getTexture ()->getTextureWidth (0) != this->getTexture ()->getRealWidth ()
	    || this->getTexture ()->getTextureHeight (0) != this->getTexture ()->getRealHeight ())) {
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }

    float x = 0.0f;
    float y = 0.0f;
    GLfloat realWidth = size.x;
    GLfloat realHeight = size.y;
    GLfloat realX = 0.0f;
    GLfloat realY = 0.0f;

    if (this->getImage ().model->passthrough) {
	width = 1.0f;
	height = 1.0f;
	realX = this->m_pos.x;
	realY = this->m_pos.w;
	realWidth = this->m_pos.z;
	realHeight = this->m_pos.y;

	if (this->getImage ().model->fullscreen) {
	    realX = -1.0f;
	    realY = -1.0f;
	    realWidth = 1.0f;
	    realHeight = 1.0f;
	}
    }

    GLfloat texcoordCopy[] = { x, height, x, y, width, height, width, height, x, y, width, y };
    GLfloat copySpacePosition[] = { realX,     realHeight, 0.0f, realX, realY, 0.0f, realWidth, realHeight, 0.0f,
				    realWidth, realHeight, 0.0f, realX, realY, 0.0f, realWidth, realY,      0.0f };

    glBindBuffer (GL_ARRAY_BUFFER, this->m_sceneSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (sceneSpacePosition), sceneSpacePosition, GL_DYNAMIC_DRAW);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_copySpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (copySpacePosition), copySpacePosition, GL_DYNAMIC_DRAW);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordCopy);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordCopy), texcoordCopy, GL_DYNAMIC_DRAW);

    this->m_sceneCenter
	= glm::vec3 ((this->m_pos.x + this->m_pos.z) / 2.0f, (this->m_pos.y + this->m_pos.w) / 2.0f, 0.0f);
    this->m_modelViewProjectionCopy = this->getImage ().model->passthrough
	? this->m_modelViewProjectionScreen
	: glm::ortho<float> (0.0, size.x, 0.0, size.y);
    this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    this->m_modelMatrix = glm::ortho<float> (0.0, size.x, 0.0, size.y);
}

CImage::ResolvedTransform CImage::updateGeometryBuffers () {
    auto sceneWidth = static_cast<float> (this->getScene ().getWidth ());
    auto sceneHeight = static_cast<float> (this->getScene ().getHeight ());
    const auto transform = this->findPlace ();
    glm::vec3 origin = transform.origin;
    const glm::vec3 scale = transform.scale;
    const glm::vec2 size = this->resolveGeometrySize (sceneWidth, sceneHeight, origin);
    const glm::vec2 previousSize = this->m_size;
    this->m_size = size;
    if (size != previousSize) {
	// m_mainFBO/m_subFBO were allocated once at construction time; CPass destinations
	// captured them by shared_ptr value at setup(), so they must be resized in place
	// rather than recreated, or already-configured passes would keep rendering into the
	// stale-size FBO.
	const_cast<CFBO&> (*this->m_mainFBO).resize (size.x, size.y, size.x, size.y);
	const_cast<CFBO&> (*this->m_subFBO).resize (size.x, size.y, size.x, size.y);
	for (const auto& [fbo, description] : this->m_effectFBOs) {
	    const auto part = FBOProvider::sizeOf (*description, size);
	    fbo->resize (part.x, part.y, part.x, part.y);
	}
    }

    this->updateScenePosition (origin, size, scale, sceneWidth, sceneHeight);
    this->uploadGeometryBuffers (size);
    return transform;
}

bool CImage::isInSpace () const {
    return !this->getScene ().getCamera ().isOrthogonal () && !this->getImage ().model->fullscreen;
}

CImage::ResolvedTransform CImage::findPlace () const {
    if (!this->isInSpace ()) {
	return this->resolveTransform (this->getImage ());
    }
    const glm::vec2 middle = glm::vec2 (this->getScene ().getWidth (), this->getScene ().getHeight ()) / 2.0f;
    return { .origin = glm::vec3 (middle, 0.0f), .scale = glm::vec3 (1.0f), .angle = 0.0f };
}

void CImage::updateScreenSpacePosition () {
    const ResolvedTransform transform = this->updateGeometryBuffers ();

    // the corners are where they'd be if nothing was turned, so take that away before putting them in their place
    glm::mat4 rotModel = glm::mat4 (1.0f);
    const bool perspective = !this->isInSpace () && this->getImage ().perspective->value->getBool ();
    if (!this->isInSpace () && !this->getImage ().model->fullscreen) {
	const auto divide = [] (const float scale) { return scale != 0.0f ? 1.0f / scale : 1.0f; };
	const glm::vec3 origin (
	    transform.origin.x - this->getScene ().getWidth () / 2.0f,
	    this->getScene ().getHeight () / 2.0f - transform.origin.y, 0.0f
	);
	const glm::mat4 turned = glm::translate (
	    glm::scale (
		this->flatMatrix (this->getImage (), perspective), glm::vec3 (divide (transform.scale.x), divide (transform.scale.y), 1.0f)
	    ),
	    -origin
	);
	// most layers aren't, and they must not be a tiny bit off
	const auto near = [&turned] (const int column, const float most) {
	    return glm::all (glm::lessThan (glm::abs (turned[column] - glm::mat4 (1.0f)[column]), glm::vec4 (most)));
	};
	if (!near (0, 1e-6f) || !near (1, 1e-6f) || !near (3, 1e-2f)) {
	    rotModel = turned;
	}
    }

    // shaders know the layer and the scene with y up, unlike everything here
    const glm::mat4 flip = glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f));

    if (this->isInSpace ()) {
	rotModel = this->worldMatrix (this->getImage ()) * flip;
    } else if (!this->getImage ().model->fullscreen) {
	rotModel = glm::translate (glm::mat4 (1.0f), glm::vec3 (this->parallaxShift (this->getImage ()), 0.0f)) * rotModel;
    }

    glm::mat4 viewProjection;
    if (this->getImage ().model->fullscreen) {
	// these always cover the screen, wherever the camera is
	const glm::vec2 half = glm::vec2 (this->getScene ().getWidth (), this->getScene ().getHeight ()) / 2.0f;
	viewProjection = glm::ortho<float> (-half.x, half.x, -half.y, half.y);
    } else if (perspective) {
	viewProjection = this->getScene ().getCamera ().getPerspectiveView ();
    } else {
	viewProjection
	    = this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt ();
    }
    const glm::mat4 mvp = viewProjection * rotModel;
    this->m_modelViewProjectionScreen = mvp;
    this->m_modelViewProjectionScreenInverse = glm::inverse (mvp);

    const glm::vec3 corner (this->getScene ().getWidth () / 2.0f, this->getScene ().getHeight () / 2.0f, 0.0f);
    const glm::mat4 toCorner = this->isInSpace () ? glm::mat4 (1.0f) : glm::translate (glm::mat4 (1.0f), corner) * flip;
    const glm::vec3 half (glm::max (this->m_size, glm::vec2 (0.001f)) / 2.0f, 1.0f);
    const glm::vec3 scale ((this->m_pos.z - this->m_pos.x) / 2.0f / half.x, (this->m_pos.y - this->m_pos.w) / 2.0f / half.y, 1.0f);
    const glm::mat4 place = rotModel * glm::translate (glm::mat4 (1.0f), this->m_sceneCenter) * flip
	* glm::scale (glm::mat4 (1.0f), scale);

    this->m_modelViewProjectionLayer = viewProjection * place;
    this->m_modelViewProjectionLayerInverse = glm::inverse (this->m_modelViewProjectionLayer);
    this->m_viewProjectionMatrixLayer = viewProjection * glm::inverse (toCorner);
    this->m_effectMatrices.layer = toCorner * place;
    this->m_effectMatrices.texture = flip * this->m_modelViewProjectionLayer * glm::scale (glm::mat4 (1.0f), half);
    this->m_effectMatrices.textureInverse = glm::inverse (this->m_effectMatrices.texture);
    // the rows of the pictures in between start at the top
    const glm::mat4 corners = glm::scale (glm::mat4 (1.0f), half) * flip;
    this->m_effectMatrices.pass = this->m_effectMatrices.layer * corners;
    this->m_effectMatrices.passProjection = this->m_modelViewProjectionLayer * corners;
    this->m_effectMatrices.passProjectionInverse = glm::inverse (this->m_effectMatrices.passProjection);

    // a layer without any width or height can't be seen, but others can use its picture
    if (glm::determinant (this->m_effectMatrices.layer) != 0.0f) {
	// the picture of the layer is as large as the layer, passes in between go from -1 to 1
	this->m_modelMatrix = this->m_effectMatrices.pass * glm::ortho<float> (0.0f, this->m_size.x, 0.0f, this->m_size.y, 1.0f, -1.0f);
	this->m_normalModelMatrix = glm::inverseTranspose (glm::mat3 (this->m_effectMatrices.layer));
    }

    if (this->getImage ().model->passthrough) {
	// what's behind it is always taken from the scene, also when it's inside of another composition layer
	const auto& camera = this->getScene ().getCamera ();
	this->m_modelViewProjectionCopy = &camera.getSceneProjection () == &camera.getProjection ()
	    ? this->m_modelViewProjectionScreen
	    : camera.getSceneProjection () * camera.getLookAt () * rotModel;
	this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    }
    this->m_viewProjectionMatrixCopy = this->m_modelViewProjectionCopy * glm::inverse (this->m_modelMatrix);
}

const Image& CImage::getImage () const { return this->m_image; }

const std::string& CImage::getAlignment () const { return this->findProperty ("alignment")->getString (); }

std::optional<glm::vec2> CImage::findSize () { return this->getSize (); }

glm::vec2 CImage::getSize () const {
    // once resolved, m_size already accounts for authored, autosize and fullscreen sizes
    if (this->m_size.x > 0.0f && this->m_size.y > 0.0f) {
	return this->m_size;
    }

    if (this->getImage ().size.x != 0.0f && this->getImage ().size.y != 0.0f) {
	return this->getImage ().size;
    }

    if (this->m_texture == nullptr) {
	return this->getImage ().size;
    }

    return { this->m_texture->getRealWidth (), this->m_texture->getRealHeight () };
}

GLuint CImage::getSceneSpacePosition () const { return this->m_sceneSpacePosition; }

GLuint CImage::getCopySpacePosition () const { return this->m_copySpacePosition; }

GLuint CImage::getPassSpacePosition () const { return this->m_passSpacePosition; }

GLuint CImage::getTexCoordCopy () const { return this->m_texcoordCopy; }

GLuint CImage::getTexCoordPass () const { return this->m_texcoordPass; }
