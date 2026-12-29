#pragma once

#include "WallpaperEngine/Render/Backdrop.h"
#include "CRenderable.h"
#include "WallpaperEngine/Data/Parsers/PuppetParser.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include "WallpaperEngine/Render/Shaders/Shader.h"

#include "../TextureProvider.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <glm/vec3.hpp>
#include <vector>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Scripting;
namespace WallpaperEngine::Render::Objects::Effects {
class CMaterial;
class CPass;
} // namespace WallpaperEngine::Render::Objects::Effects
namespace WallpaperEngine::Data::Model {
class DynamicValue;
}

namespace WallpaperEngine::Render::Objects {
class CImage final : public CRenderable, public ScriptableObject {
    friend CObject;

public:
    CImage (Wallpapers::CScene& scene, const Image& image);
    /**
     * The picture of another layer, which has a size that can change
     *
     * @param middle Where the middle of the picture is, seen from the origin of the layer (y up)
     */
    CImage (
	Wallpapers::CScene& scene, const Image& image, ScriptableObject& layer,
	std::shared_ptr<const TextureProvider> texture, const glm::vec2& middle
    );
    ~CImage () override;

    void setup () override;
    void render () override;

    [[nodiscard]] const Image& getImage () const;
    [[nodiscard]] glm::vec2 getSize () const;
    [[nodiscard]] std::optional<glm::vec2> findSize () override;
    [[nodiscard]] ScriptableObject& getScriptLayer () override { return this->m_layer != nullptr ? *this->m_layer : *this; }
    /** Whether the picture starts as a copy of what is behind the layer */
    [[nodiscard]] bool hasBackdrop () const { return this->m_backdrop != nullptr; }
    /** What is between that copy and the picture */
    void setBackColor (const glm::vec4& color) { this->m_backColor = color; }
    void setMiddle (const glm::vec2& middle) { this->m_middle = middle; }

    /** For scripts, by the index of the animation layer. The animation is nullptr if the puppet doesn't have it */
    [[nodiscard]] const Data::Parsers::PuppetAnimation* findAnimation (size_t layer) const;
    void playAnimationLayer (size_t layer);
    void pauseAnimationLayer (size_t layer);
    [[nodiscard]] bool isAnimationLayerPlaying (size_t layer) const;
    [[nodiscard]] float getAnimationLayerFrame (size_t layer) const;
    void setAnimationLayerFrame (size_t layer, float frame);
    /** Lets the visible ones go on, called once per frame. @return The events they passed */
    std::vector<Data::Model::AnimationEvent> advanceAnimationLayers (float seconds);
    /** How often it came to its end since it started */
    [[nodiscard]] int getAnimationLayerEnds (size_t layer) const;
    [[nodiscard]] const Data::Parsers::PuppetModel& getPuppet () const { return this->m_puppet; }
    /** Where the bones are now, seen from the middle of the layer (y up) */
    [[nodiscard]] std::vector<glm::mat4> getBones () const { return this->m_puppet.boneTransforms (this->getPuppetPlayback ()); }
    [[nodiscard]] std::optional<glm::mat4> attachmentMatrix (const std::string& name) const override;
    /** What shaders of effects can know about the place of the layer */
    struct EffectMatrices {
	/** From the layer to the scene, both with y up */
	glm::mat4 layer = glm::mat4 (1.0f);
	/** From the picture to the screen, both go from -1 to 1 with y up */
	glm::mat4 texture = glm::mat4 (1.0f);
	glm::mat4 textureInverse = glm::mat4 (1.0f);
	/** The same places for the corners of passes that draw into the layer, which go from -1 to 1 */
	glm::mat4 pass = glm::mat4 (1.0f);
	glm::mat4 passProjection = glm::mat4 (1.0f);
	glm::mat4 passProjectionInverse = glm::mat4 (1.0f);
    };
    [[nodiscard]] const EffectMatrices& getEffectMatrices () const { return this->m_effectMatrices; }
    void setUsedByOthers () { this->m_usedByOthers = true; }

    [[nodiscard]] GLuint getSceneSpacePosition () const;
    [[nodiscard]] GLuint getCopySpacePosition () const;
    [[nodiscard]] GLuint getPassSpacePosition () const;
    [[nodiscard]] GLuint getTexCoordCopy () const;
    [[nodiscard]] GLuint getTexCoordPass () const;

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] glm::vec4 getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

    /**
     * Performs a ping-pong on the available framebuffers to be able to continue rendering things to them
     *
     * @param drawTo The framebuffer to use
     * @param asInput The last texture used as output (if needed)
     */
    void pinpongFramebuffer (std::shared_ptr<const CFBO>* drawTo, std::shared_ptr<const TextureProvider>* asInput);

protected:
    CImage (
	Wallpapers::CScene& scene, const Image& image, ScriptableObject* layer,
	std::shared_ptr<const TextureProvider> texture, const glm::vec2& middle
    );
    /** An effect of this layer, built when it's shown for the first time */
    struct EffectPasses {
        const ImageEffect& effect;
        int index;
        bool built = false;
        /** Whether it was visible when the passes were arranged */
        bool shown = false;
        std::vector<Effects::CPass*> passes = {};
    };

    /** Puts together what's drawn: the layer and the effects that are visible now */
    void arrangePasses ();
    void setupPasses ();
    void buildBasePasses ();
    void buildEffect (EffectPasses& built);
    void buildTintPass (const glm::vec3& tint);
    void buildPuppetPass ();
    void buildColorBlendPass ();

/** Whether this is a layer that stands somewhere in a 3D scene */
    [[nodiscard]] bool isInSpace () const;
    /** Where the corners go. In 3D scenes they only have the size of the layer, its matrix does the rest */
    [[nodiscard]] ResolvedTransform findPlace () const;
        void updateScreenSpacePosition ();

    // ResolvedTransform/resolveTransform()/localTransform() moved to CObject so CText (and any
    // other CObject-derived render type) can walk the parent chain the same way CImage does --
    // see CObject.h.

private:
    bool loadPuppetMesh (const glm::vec2& from, const glm::vec2& to);
    [[nodiscard]] std::vector<Data::Parsers::PuppetPlayback> getPuppetPlayback () const;
    void updatePuppetPositionBuffer ();
    void setupPuppetGeometryCallback (Effects::CPass* pass) const;
    ResolvedTransform updateGeometryBuffers ();
    [[nodiscard]] glm::vec2 resolveGeometrySize (float sceneWidth, float sceneHeight, glm::vec3& origin) const;
    void updateScenePosition (
	const glm::vec3& origin, const glm::vec2& size, const glm::vec3& scale, float sceneWidth, float sceneHeight
    );
    void uploadGeometryBuffers (const glm::vec2& size);
    [[nodiscard]] bool isShown () const;
    void setPassEffectMatrices (Effects::CPass* pass) const;
    void aimFinalPass (bool atScene);
    void renderFinalPass (bool shown);
    bool configurePassTarget (
	Effects::CPass* pass, std::shared_ptr<const CFBO>& drawTo,
	const std::shared_ptr<const TextureProvider>& asInput, std::shared_ptr<const TextureProvider>& effectInput,
	bool& inTargetEffectSequence
    );
    [[nodiscard]] const std::string& getAlignment () const;

    struct LayerPlayback {
	/** In seconds of the animation, at its normal speed */
	double position = 0.0;
	bool playing = true;
	/** The first frame shows where it begins, however long loading took */
	bool started = false;
	/** The same place, for the events on the way */
	Data::Model::AnimationPosition passed = {};
    };
    std::vector<LayerPlayback> m_layerPlayback = {};

    GLuint m_sceneSpacePosition;
    GLuint m_copySpacePosition;
    GLuint m_passSpacePosition;
    GLuint m_texcoordCopy;
    GLuint m_texcoordPass;
    GLuint m_puppetSpacePosition = GL_NONE;
    /** For its texture, and for the picture that comes out of its effects */
    GLuint m_puppetTexCoord = GL_NONE;
    GLuint m_puppetTexCoordPass = GL_NONE;
    GLuint m_puppetIndices = GL_NONE;
    bool m_hasPuppetMesh = false;
    Data::Parsers::PuppetModel m_puppet = {};

    glm::mat4 m_modelViewProjectionScreen = {};
    glm::mat4 m_modelViewProjectionPass = {};
    glm::mat4 m_modelViewProjectionCopy = {};
    glm::mat4 m_modelViewProjectionScreenInverse = {};
    glm::mat4 m_modelViewProjectionPassInverse = {};
    glm::mat4 m_modelViewProjectionCopyInverse = {};

    glm::mat4 m_modelMatrix = {};
    glm::mat4 m_modelMatrixPass = glm::mat4 (1.0f);
    glm::mat4 m_viewProjectionMatrix = {};
    /** Takes the scene to the picture of the layer */
    glm::mat4 m_viewProjectionMatrixCopy = glm::mat4 (1.0f);
    glm::mat3 m_normalModelMatrix = glm::mat3 (1.0f);
    /** The same for the pass that draws into the scene */
    glm::mat4 m_modelViewProjectionLayer = {};
    glm::mat4 m_modelViewProjectionLayerInverse = {};
    glm::mat4 m_viewProjectionMatrixLayer = {};

    std::shared_ptr<const CFBO> m_mainFBO = nullptr;
    std::shared_ptr<const CFBO> m_subFBO = nullptr;
    std::shared_ptr<const CFBO> m_currentMainFBO = nullptr;
    std::shared_ptr<const CFBO> m_currentSubFBO = nullptr;

    const Image& m_image;
    /** The layer this is the picture of, nullptr if it's one of its own */
    ScriptableObject* m_layer = nullptr;
    glm::vec2 m_middle = {};
    std::unique_ptr<Backdrop> m_backdrop = nullptr;
    glm::vec4 m_backColor = {};
    static constexpr int BLEND_ADDITIVE = 31;
    /** The framebuffers of the effects, and their descriptions */
    std::vector<std::pair<std::shared_ptr<CFBO>, const FBO*>> m_effectFBOs = {};
    /** Framebuffers of effects that are exchanged after a pass */
    struct Exchange {
	const Effects::CPass* after;
	std::shared_ptr<CFBO> first;
	std::shared_ptr<CFBO> second;
    };
    std::vector<Exchange> m_exchanges = {};

    /** Everything that was built, including the passes of hidden effects */
    std::vector<Effects::CPass*> m_ownedPasses = {};
    std::vector<Effects::CPass*> m_basePasses = {};
    Effects::CPass* m_tintPass = nullptr;
    /** Draws the finished picture of a puppet with its shape */
    Effects::CPass* m_puppetPass = nullptr;
    /** What is drawn at the moment, in this order */
    std::vector<Effects::CPass*> m_passes = {};
    std::vector<MaterialPassUniquePtr> m_virtualPassess = {};

    /**
     * When colorBlendMode > 0, the extra blend pass's shader reads g_Texture4 (hidden default
     * "_rt_FullFrameBuffer") while ALSO rendering into the scene's own FBO (that pass has no
     * explicit target, so it writes straight to getScene().getFBO(), which _rt_FullFrameBuffer
     * IS -- see CWallpaper::setupFramebuffers()). Sampling a texture that's simultaneously bound
     * as the current framebuffer's attachment is a read/write hazard -- undefined by the GL spec
     * -- same class of bug as CParticle's REFRACT combo (see its comment there). Fixed the same
     * way: a "shadow" FBO registered under the same name in this pass's own FBOProvider, so
     * resolveFBO() finds the local snapshot before it ever reaches the real one up the parent
     * chain. Blitted from the scene FBO right before this pass renders each frame; alpha is then
     * forced fully opaque (see CImage::render()) rather than copied, since this pass is the
     * first thing to touch the scene FBO this frame and its real alpha isn't finalized yet --
     * genericimage3.frag's BLENDMODE path uses this shadow's alpha as its own GL_BLEND source
     * factor, so a non-opaque value here silently turns the whole pass into a no-op.
     */
    std::shared_ptr<const CFBO> m_colorBlendShadowFBO = nullptr;
    Effects::CPass* m_colorBlendPass = nullptr;

    /**
     * Same hazard as m_colorBlendShadowFBO above, different trigger: a "copy pass" (the ones
     * built directly off this image's own model->material->passes -- see setup()) whose material
     * explicitly lists "_rt_FullFrameBuffer" as an input texture, e.g. materials/util/
     * composelayer.json's `"textures": ["_rt_FullFrameBuffer"]`. composelayer.json is a
     * passthrough utility material used by "compose layer" objects (confirmed live on
     * TechnoBeat's (2249718613) audio-bar overlay objects -- solid black rectangles instead of
     * showing the scene through them): when such a pass ends up being this object's final,
     * untargeted pass, it writes directly into the scene's own FBO while its own g_Texture0
     * samples that identical buffer -- the same undefined read/write feedback hazard as
     * CParticle's REFRACT combo and the colorBlendMode pass above. One entry per shadowed base
     * pass (an object can have more than one material pass, unlike colorBlendMode's always-one).
     */
    struct FullFrameBufferShadow {
        Effects::CPass* pass;
        std::shared_ptr<const CFBO> shadowFBO;
    };
    std::vector<FullFrameBufferShadow> m_fullFrameBufferShadows;

    std::vector<EffectPasses> m_effects = {};

    EffectMatrices m_effectMatrices = {};
    glm::vec4 m_pos = {};
    glm::vec3 m_sceneCenter = {};
    glm::vec2 m_size = {};

    bool m_initialized = false;
    /** Other layers have the picture of this one as texture, so it's needed even if this one is hidden */
    bool m_usedByOthers = false;
    /** A compose layer without effects isn't drawn, it only has a picture for others */
    bool m_onlyForOthers = false;

    /** The pass that draws the finished layer: into the scene, and into the layer's own FBO if others use it */
    struct FinalPass {
        Effects::CPass* pass = nullptr;
        std::shared_ptr<const CFBO> layerFBO = nullptr;
        GLuint layerPosition = 0;
	const glm::mat4* layerModel = nullptr;
	const glm::mat4* layerViewProjection = nullptr;
        const glm::mat4* layerProjection = nullptr;
        const glm::mat4* layerProjectionInverse = nullptr;
        BlendingMode blending = BlendingMode_Normal;
    } m_finalPass;

    struct {
	struct {
	    MaterialUniquePtr material;
	    ImageEffectPassOverrideUniquePtr override;
	} colorBlending;
	std::vector<MaterialUniquePtr> compatibilityMaterials = {};
	std::vector<ImageEffectPassOverrideUniquePtr> compatibilityOverrides = {};
    } m_materials;
};
} // namespace WallpaperEngine::Render::Objects
