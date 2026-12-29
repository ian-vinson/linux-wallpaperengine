#pragma once

#include "CRenderable.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Objects/Skeleton.h"
#include "WallpaperEngine/Render/Shadows.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <vector>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

namespace WallpaperEngine::Render::Objects {

// Renders a 3D model: real mesh geometry with a full 3D transform, viewed through the scene's camera. Each part of it
// has its own CPass with its own material, there is no chain of effects like CImage has. The shader moves the vertices of
// models with bones.
class CModel final : public CRenderable, public Scripting::ScriptableObject {
    friend CObject;

public:
    CModel (Wallpapers::CScene& scene, const Model3D& model);
    ~CModel () override;

    void setup () override;
    void render () override;
    [[nodiscard]] Skeleton* getSkeleton () const override { return &this->m_skeleton; }

    [[nodiscard]] const Model3D& getModel () const;
    /** Draws what nothing can be seen through. Always comes before the other parts, also of the same model */
    void renderOpaque ();
    /** Draws the rest, only after renderOpaque in the same frame */
    void renderTransparent ();
    [[nodiscard]] bool hasTransparentParts () const;
    /** Gets ready for this frame before anything is drawn. Otherwise that happens with renderOpaque */
    void prepare ();
    /** Draws what keeps light away, only after prepare in the same frame */
    void renderShadow (Shadows& shadows) const;

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] glm::vec4 getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

private:
    struct SubMesh {
	GLuint vao = 0;
	/** The same with the places Shadows has for everything */
	GLuint shadowVao = 0;
	GLuint vboPositions = 0;
	GLuint vboNormals = 0;
	GLuint vboTangents = 0;
	GLuint vboUVs = 0;
	GLuint vboBones = 0;
	GLuint vboBoneWeights = 0;
	GLuint ebo = 0;
	GLsizei indexCount = 0;
	Effects::CPass* pass = nullptr;
	bool opaque = true;
	std::shared_ptr<FBOProvider> fboProvider;
	GLint prevVAO = 0;
    };

    void updateModelMatrix ();
    void renderParts (bool opaque);

    bool m_shown = false;
    bool m_prepared = false;

    const Model3D& m_model;
    mutable Skeleton m_skeleton;
    /** What the shader moves the vertices with */
    std::vector<glm::mat4x3> m_bones;
    std::vector<SubMesh> m_subMeshes;

    glm::mat4 m_modelMatrix { 1.0f };
    glm::mat4 m_viewProjectionMatrix { 1.0f };
    glm::mat3 m_normalModelMatrix { 1.0f };
    // CPass::setupUniforms() unconditionally registers g_ModelViewProjectionMatrix/Inverse (and
    // g_EffectModelViewProjectionMatrix) as reference uniforms pointing at CPass's own
    // m_modelViewProjectionMatrix{,Inverse} member pointers, for any shader that declares them --
    // those member pointers are never written unless something calls CPass::
    // setModelViewProjectionMatrix()/setModelViewProjectionMatrixInverse(). CImage always does;
    // CModel's original implementation never did, leaving them uninitialized garbage. That was
    // silently harmless only because CPass::render() always bailed out earlier ("no input texture
    // set") before reaching setupRenderReferenceUniforms() -- once that gate was fixed, any shader
    // actually using these uniforms dereferenced the garbage pointer and crashed the GL driver on
    // the resulting NaN/garbage matrix (confirmed via coredumpctl backtraces on 3 real wallpapers,
    // all landing in CPass::setupRenderReferenceUniforms()). These two members give CPass a real,
    // always-valid combined matrix to point at, refreshed every frame in updateModelMatrix().
    glm::mat4 m_modelViewProjectionMatrix { 1.0f };
    glm::mat4 m_modelViewProjectionMatrixInverse { 1.0f };

    float m_brightness = 1.0f;
    float m_alpha = 1.0f;
    glm::vec3 m_color { 1.0f, 1.0f, 1.0f };
};
}
