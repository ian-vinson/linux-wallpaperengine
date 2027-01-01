#pragma once

#include <functional>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <set>
#include <utility>

#include "../../TextureProvider.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/Shaders/PreparedShaders.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"

namespace WallpaperEngine::Render::Objects {
class CRenderable;
}

namespace WallpaperEngine::Render::Objects::Effects {
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Shaders::Variables;
using namespace WallpaperEngine::Data::Model;

class CPass final : public Helpers::ContextAware {
public:
    CPass (
	CRenderable& renderable, std::shared_ptr<const FBOProvider> fboProvider, const MaterialPass& pass,
	std::optional<std::reference_wrapper<const ImageEffectPassOverride>> override,
	std::optional<std::reference_wrapper<const TextureMap>> binds,
	std::optional<std::reference_wrapper<std::string>> target, int effect = -1, int material = 0
    );
    ~CPass ();

    void render ();

    void setDestination (std::shared_ptr<const CFBO> drawTo);
    void setInput (std::shared_ptr<const TextureProvider> input);
    void setPreviousInput (std::shared_ptr<const TextureProvider> input);
    void setTexCoord (GLuint texcoord);
    void setPosition (GLuint position);
    void setModelViewProjectionMatrix (const glm::mat4* projection);
    void setModelViewProjectionMatrixInverse (const glm::mat4* projection);
    void setModelMatrix (const glm::mat4* model);
    /** What turns the normals of the model like the model itself */
    void setNormalModelMatrix (const glm::mat3* model);
    /**
     * The g_Effect* matrices, which place the whole layer in the scene in every pass. The same as the others by
     * default, so this has to come after them
     */
    void setEffectMatrices (
	const glm::mat4* model, const glm::mat4* modelViewProjection, const glm::mat4* modelViewProjectionInverse
    );
    void setViewProjectionMatrix (const glm::mat4* viewProjection);
    /** When shaders get the color and alpha of the layer. Many have a setting of their own with the same name */
    enum class LayerColors { Always, UnlessSet, Never };
    void setLayerColors (const LayerColors colors) { this->m_layerColors = colors; }
    void setBlendingMode (BlendingMode blendingmode);
    [[nodiscard]] BlendingMode getBlendingMode () const;
    void setDepthModes (DepthtestMode test, DepthwriteMode write);
    [[nodiscard]] std::shared_ptr<const CFBO> resolveFBO (const std::string& name) const;
    // Whatever texture unit 0 will actually be bound to at render time -- resolved from this
    // pass's own material (including "_rt_"/"_alias_" FBO references) during construction, with
    // the same input/previous-input fallback chain resolveTexture0() always used. Exposed so a
    // renderable with no "previous pass" (unlike CImage/CParticle's multi-pass effect chains) can
    // still give this pass a real setInput() -- CPass::render() otherwise unconditionally skips
    // the draw call when no input is set, regardless of whether m_textures[0] is already valid.
    [[nodiscard]] std::shared_ptr<const TextureProvider> resolveTexture0 ();

    [[nodiscard]] std::shared_ptr<const FBOProvider> getFBOProvider () const;
    [[nodiscard]] const CRenderable& getRenderable () const;
    [[nodiscard]] const MaterialPass& getPass () const;
    [[nodiscard]] std::optional<std::reference_wrapper<std::string>> getTarget () const;
    [[nodiscard]] Render::Shaders::Shader* getShader () const;
    [[nodiscard]] GLuint getProgramID () const;

    // Custom geometry rendering support (for particles, etc.)
    using GeometryCallback = std::function<void ()>;
    void
    setGeometryCallback (GeometryCallback setupAttribs, GeometryCallback drawGeometry, GeometryCallback cleanupAttribs);

    // Public uniform setters for external callers (pointer-based, updated per-frame)
    void addUniform (const std::string& name, const float* value, int count = 1);
    void addUniform (const std::string& name, const glm::vec3* value, int count = 1);
    void addUniform (const std::string& name, const glm::vec4* value, int count = 1);
    void addUniform (const std::string& name, const glm::mat4x3* value, int count);
    void addUniform (const std::string& name, const glm::mat4* value, int count = 1);

private:
    struct TextureChainEntry {
	std::shared_ptr<const TextureProvider> texture;
	std::shared_ptr<TextureChainEntry> next;
    };

    enum UniformType {
	Float = 0,
	Matrix3 = 1,
	Matrix4 = 2,
	Integer = 3,
	Vector2 = 4,
	Vector3 = 5,
	Vector4 = 6,
	Double = 7,
	Matrix4x3 = 8
    };

    class UniformEntry {
    public:
	UniformEntry (
	    const GLint id, std::string name, UniformType type, const void* value, int count,
	    std::shared_ptr<const void> owned = nullptr
	) : id (id), name (std::move (name)), type (type), value (value), count (count), owned (std::move (owned)) { }

	const GLint id;
	std::string name;
	UniformType type;
	const void* value;
	int count;
	/** Keeps the value alive when it's a copy made for this uniform */
	std::shared_ptr<const void> owned;
    };

    class ReferenceUniformEntry {
    public:
	ReferenceUniformEntry (const GLint id, std::string name, UniformType type, const void** value) :
	    id (id), name (std::move (name)), type (type), value (value) { }

	const GLint id;
	std::string name;
	UniformType type;
	const void** value;
    };

    class AttribEntry {
    public:
	AttribEntry (const GLint id, std::string name, GLint type, GLint elements, const GLuint* value) :
	    id (id), name (std::move (name)), type (type), elements (elements), value (value) { }

	const GLint id;
	std::string name;
	GLint type;
	GLint elements;
	const GLuint* value;
    };

    struct TextureAnimationState {
	uint32_t currentTexture = 0;
	glm::vec2 translation = { 0.0f, 0.0f };
	glm::vec4 rotation = { 0.0f, 0.0f, 0.0f, 0.0f };
    };

    static GLuint compileShader (const char* shader, GLuint type);
    void setupShaders ();
    /** Pictures the user can choose, and the media player's cover */
    void addUserTextures (const TextureMap& usertextures);
    void setupShaderVariables ();
    // constantshadervalues scripts (e.g. day/night blend multipliers) are parsed into a
    // DynamicValue's script source but otherwise inert unless handed to ScriptEngine — this wires
    // one up the same way ScriptableObject::registerProperty() does for object properties.
    void registerScriptedConstant (const std::string& name, DynamicValue& value) const;
    /** Which effect of the layer and which of its materials this is, for scripts. -1 if it isn't part of an effect */
    int m_effect;
    int m_material;
    void setupUniforms ();
    void setupTextureUniforms ();
    // Video-backed textures only start decoding once something calls incrementUsageCount() on
    // them (CImage does this once for its own m_texture) — textures resolved here purely as
    // effect/material inputs (e.g. day/night blend textures) are never anyone's main texture, so
    // without this they'd sit forever at whatever GLPlayer's one-time construction-time clear
    // produced. Walks every texture referenced anywhere in m_textures (including chain fallbacks)
    // so all of them are kept alive/decoding for this pass's lifetime; called once from
    // setupTextureUniforms() and symmetrically undone in ~CPass().
    void adjustTextureUsageCounts (bool increment) const;
    void setupAttributes ();
    void addAttribute (const std::string& name, GLint type, GLint elements, const GLuint* value);
    void addUniform (ShaderVariable* value);
    void addUniform (const ShaderVariable* value, const DynamicValue* setting);
    void addUniform (const std::string& name, int value);
    void addUniform (const std::string& name, double value);
    void addUniform (const std::string& name, float value);
    void addUniform (const std::string& name, glm::vec2 value);
    void addUniform (const std::string& name, glm::vec3 value);
    void addUniform (const std::string& name, glm::vec4 value);
    void addUniform (const std::string& name, const glm::mat3& value);
    void addUniform (const std::string& name, glm::mat4 value);
    void addUniform (const std::string& name, const int* value, int count = 1);
    void addUniform (const std::string& name, const double* value, int count = 1);
    void addUniform (const std::string& name, const glm::vec2* value);
    void addUniform (const std::string& name, const glm::mat3* value);
    void addUniform (const std::string& name, const int** value);
    void addUniform (const std::string& name, const double** value);
    void addUniform (const std::string& name, const float** value);
    void addUniform (const std::string& name, const glm::vec2** value);
    void addUniform (const std::string& name, const glm::vec3** value);
    void addUniform (const std::string& name, const glm::vec4** value);
    void addUniform (const std::string& name, const glm::mat3** value);
    void addUniform (const std::string& name, const glm::mat4** value);
    template <typename T> void addUniform (const std::string& name, UniformType type, T value);
    template <typename T> void addUniform (const std::string& name, UniformType type, T* value, int count = 1);
    template <typename T> void addUniform (const std::string& name, UniformType type, T** value);

    void setupRenderFramebuffer () const;
    void setupRenderTexture ();
    [[nodiscard]] TextureAnimationState
    resolveTextureAnimationState (const std::shared_ptr<const TextureProvider>& texture) const;
    void bindTextureUnit (int index, const std::shared_ptr<const TextureProvider>& texture, uint32_t frame) const;
    void bindTextureOverrides (uint32_t currentTexture, std::shared_ptr<const TextureProvider>& texture0) const;
    void setupRenderUniforms ();
    void setupRenderReferenceUniforms ();
    /**
     * Refreshes g_Alpha/g_Color/g_Color4/g_Brightness/g_UserAlpha from the renderable's live
     * DynamicValue every frame. These can't go through the generic addUniform(name, value)
     * by-value overload (a one-time heap-copied snapshot, taken once at setupUniforms() and never
     * refreshed -- fine for genuinely static values, but silently freezes anything meant to
     * change at runtime, whether script- or Timeline-Animation-driven) the way position matrices
     * and constantshadervalues already correctly do via their pointer-taking overloads.
     */
    void setupRenderableUniforms () const;
    void setupRenderAttributes () const;
    void renderGeometry () const;
    void cleanupRenderSetup ();

    std::shared_ptr<const TextureProvider> resolveTexture (
	std::shared_ptr<const TextureProvider> expected, int index,
	std::shared_ptr<const TextureProvider> previous = nullptr
    );

    CRenderable& m_renderable;
    std::shared_ptr<const FBOProvider> m_fboProvider;
    const MaterialPass& m_pass;
    const TextureMap& m_binds;
    const ImageEffectPassOverride& m_override;
    std::optional<std::reference_wrapper<std::string>> m_target;
    std::map<int, std::shared_ptr<const CFBO>> m_fbos = {};
    std::map<std::string, int> m_combos = {};
    std::vector<std::unique_ptr<AttribEntry>> m_attribs = {};
    std::map<std::string, std::unique_ptr<UniformEntry>> m_uniforms = {};
    std::map<std::string, std::unique_ptr<ReferenceUniformEntry>> m_referenceUniforms = {};
    BlendingMode m_blendingmode = BlendingMode_Normal;
    DepthtestMode m_depthtest = DepthtestMode_Disabled;
    DepthwriteMode m_depthwrite = DepthwriteMode_Disabled;
    const glm::mat4* m_modelViewProjectionMatrix;
    const glm::mat4* m_modelViewProjectionMatrixInverse;
    const glm::mat4* m_modelMatrix;
    const glm::mat3* m_normalModelMatrix = &UNCHANGED_NORMALS;
    static const glm::mat3 UNCHANGED_NORMALS;
    const glm::mat4* m_viewProjectionMatrix;
    const glm::mat4* m_effectModelMatrix = nullptr;
    const glm::mat4* m_effectModelViewProjectionMatrix = nullptr;
    const glm::mat4* m_effectModelViewProjectionMatrixInverse = nullptr;
    float m_frametime = 0.0f;
    /** z is 1 while the left button is held */
    glm::vec4 m_pointerState = {};

    /**
     * Contains the final map of textures to be used
     */
    std::map<int, std::shared_ptr<TextureChainEntry>> m_textures = {};
    /** The ones of these the shader doesn't read */
    std::set<int> m_unreadTextures = {};

    std::unique_ptr<Render::Shaders::Shader> m_shader = nullptr;
    /** What OpenGL got, held for other passes with the same shader */
    std::shared_ptr<const Render::Shaders::PreparedShaders::Result> m_prepared = nullptr;

    std::shared_ptr<const CFBO> m_drawTo = nullptr;
    /** The same, except for what's meant for the scene but belongs to a composition layer */
    [[nodiscard]] const CFBO& findDrawTo () const;
    std::shared_ptr<const TextureProvider> m_input = nullptr;
    std::shared_ptr<const TextureProvider> m_previousInput = nullptr;
    glm::vec4 m_texture0Resolution = {};

    GLuint m_programID;

    // shader variables used temporary
    GLint g_Texture0Rotation;
    GLint g_Texture0Translation;
    LayerColors m_layerColors = LayerColors::Always;
    GLint g_AlphaLocation;
    GLint g_ColorLocation;
    GLint g_Color4Location;
    GLint g_BrightnessLocation;
    GLint g_UserAlphaLocation;
    GLuint a_TexCoord;
    GLuint a_Position;
    GLuint m_vao;

    // Custom geometry callbacks (for particles, etc.)
    GeometryCallback m_setupAttribsCallback;
    GeometryCallback m_drawGeometryCallback;
    GeometryCallback m_cleanupAttribsCallback;
};
} // namespace WallpaperEngine::Render::Objects::Effects
