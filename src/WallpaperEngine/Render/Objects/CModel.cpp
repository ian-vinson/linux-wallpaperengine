#include "CModel.h"

#include <algorithm>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Objects::Effects;
using namespace WallpaperEngine::Scripting;

CModel::CModel (Wallpapers::CScene& scene, const Model3D& model) :
    CObject (scene, model), CRenderable (scene, model, *model.material), ScriptableObject (scene, model),
    m_model (model), m_skeleton (model.animationLayers) {
    this->m_skeleton.setModel (model.skeleton);
    this->m_bones = model.skeleton.skinMatrices ({});
    // register any scriptable properties in use on this object -- own copies mirror CImage's
    // precedent (registerProperty() is last-wins as of #46, so this object's own scale/angles/
    // visible correctly take precedence over the base ScriptableObject ctor's generic ones)
    this->registerProperty ("origin", *model.origin->value);
    this->registerProperty ("scale", *model.scale->value);
    this->registerProperty ("angles", *model.angles->value);
    this->registerProperty ("visible", *model.visible->value);

    this->registerAnimationLayers (model.animationLayers);

    this->updateModelMatrix ();
}

CModel::~CModel () {
    for (auto& sub : this->m_subMeshes) {
	delete sub.pass;
	if (sub.vao != 0) {
	    glDeleteVertexArrays (1, &sub.vao);
	    glDeleteVertexArrays (1, &sub.shadowVao);
	}
	if (sub.vboPositions != 0) {
	    glDeleteBuffers (1, &sub.vboPositions);
	}
	if (sub.vboNormals != 0) {
	    glDeleteBuffers (1, &sub.vboNormals);
	}
	if (sub.vboTangents != 0) {
	    glDeleteBuffers (1, &sub.vboTangents);
	}
	if (sub.vboUVs != 0) {
	    glDeleteBuffers (1, &sub.vboUVs);
	}
	if (sub.vboBones != 0) {
	    glDeleteBuffers (1, &sub.vboBones);
	    glDeleteBuffers (1, &sub.vboBoneWeights);
	}
	if (sub.ebo != 0) {
	    glDeleteBuffers (1, &sub.ebo);
	}
    }
}

const Model3D& CModel::getModel () const { return this->m_model; }

bool CModel::hasTransparentParts () const { return !std::ranges::all_of (this->m_subMeshes, &SubMesh::opaque); }

const float& CModel::getBrightness () const { return this->m_brightness; }
const float& CModel::getUserAlpha () const { return this->m_alpha; }
const float& CModel::getAlpha () const { return this->m_alpha; }
const glm::vec3& CModel::getColor () const { return this->m_color; }
glm::vec4 CModel::getColor4 () const { return { this->m_color, this->m_alpha }; }
const glm::vec3& CModel::getCompositeColor () const { return this->m_color; }

void CModel::updateModelMatrix () {
    const auto& camera = this->getScene ().getCamera ();
    this->m_modelMatrix = this->worldMatrix (this->getModel ());
    if (camera.isOrthogonal ()) {
	const glm::vec2 shift = this->parallaxShift (this->getModel ());
	this->m_modelMatrix
	    = glm::translate (glm::mat4 (1.0f), glm::vec3 (shift.x, -shift.y, 0.0f)) * this->m_modelMatrix;
    }
    this->m_normalModelMatrix = glm::inverseTranspose (glm::mat3 (this->m_modelMatrix));
    this->m_viewProjectionMatrix = this->getScene ().getViewProjection ();
    this->m_modelViewProjectionMatrix = this->m_viewProjectionMatrix * this->m_modelMatrix;
    this->m_modelViewProjectionMatrixInverse = glm::inverse (this->m_modelViewProjectionMatrix);
}

void CModel::setup () {
    const auto fboProvider = std::make_shared<FBOProvider> (this);

    // Sized once upfront so every SubMesh has a stable address for the rest of this object's
    // lifetime -- the geometry callbacks below capture a reference into this vector, which would
    // dangle if a later push_back triggered a reallocation.
    this->m_subMeshes.resize (this->m_model.subMeshes.size ());

    for (size_t index = 0; index < this->m_model.subMeshes.size (); index++) {
	const auto& subMeshData = this->m_model.subMeshes[index];
	const auto& materialPass = *this->m_model.material->passes[index];
	SubMesh& sub = this->m_subMeshes[index];

	sub.fboProvider = fboProvider;
	sub.opaque
	    = materialPass.blending == BlendingMode_Normal || materialPass.blending == BlendingMode_AlphaToCoverage;
	sub.indexCount = static_cast<GLsizei> (subMeshData.indices.size ());

	sub.pass = new CPass (*this, fboProvider, materialPass, std::nullopt, std::nullopt, std::nullopt);
	sub.pass->setDestination (this->getScene ().getFBO ());
	// CPass::render() unconditionally skips the draw call ("no input texture set") unless an
	// input is set -- a gate designed for CImage/CParticle's multi-pass effect chains, where
	// "input" is the previous pass's output. CModel has no previous pass, so this must be the
	// sub-mesh's own base texture, the same role CParticle::setup() fills with its own single
	// texture (`m_pass->setInput(getTexture())`). resolveTexture0() already resolves this pass's
	// own material (including "_rt_"/"_alias_" FBO references, which a plain resolveTexture(name)
	// call can't handle) -- reusing it here instead of duplicating that resolution logic. Without
	// this, CModel never drew a single pixel regardless of correct geometry.
	auto input = sub.pass->resolveTexture0 ();
	if (input == nullptr) {
	    // shaders don't need to have any
	    input = this->getContext ().resolveTexture ("util/white", this->getAssetLocator ());
	}
	sub.pass->setInput (input);
	// measured: a model has no brightness of its own, what its material says counts
	sub.pass->setLayerColors (CPass::LayerColors::UnlessSet);
	sub.pass->setModelMatrix (&this->m_modelMatrix);
	sub.pass->setViewProjectionMatrix (&this->m_viewProjectionMatrix);
	// See m_modelViewProjectionMatrix's declaration in CModel.h -- without these, any shader
	// declaring g_ModelViewProjectionMatrix/Inverse reads an uninitialized CPass member pointer.
	sub.pass->setModelViewProjectionMatrix (&this->m_modelViewProjectionMatrix);
	sub.pass->setModelViewProjectionMatrixInverse (&this->m_modelViewProjectionMatrixInverse);
	sub.pass->setNormalModelMatrix (&this->m_normalModelMatrix);

	const GLuint program = sub.pass->getProgramID ();

	GLint prevVAO = 0;
	glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &prevVAO);

	glGenVertexArrays (1, &sub.vao);
	glGenBuffers (1, &sub.vboPositions);
	glGenBuffers (1, &sub.vboNormals);
	glGenBuffers (1, &sub.vboTangents);
	glGenBuffers (1, &sub.vboUVs);
	glGenBuffers (1, &sub.ebo);

	glBindVertexArray (sub.vao);

	glBindBuffer (GL_ARRAY_BUFFER, sub.vboPositions);
	glBufferData (
	    GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.positions.size () * sizeof (float)),
	    subMeshData.positions.data (), GL_STATIC_DRAW
	);
	const GLint positionLoc = glGetAttribLocation (program, "a_Position");
	if (positionLoc >= 0) {
	    glEnableVertexAttribArray (positionLoc);
	    glVertexAttribPointer (positionLoc, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	}

	glBindBuffer (GL_ARRAY_BUFFER, sub.vboNormals);
	glBufferData (
	    GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.normals.size () * sizeof (float)),
	    subMeshData.normals.data (), GL_STATIC_DRAW
	);
	const GLint normalLoc = glGetAttribLocation (program, "a_Normal");
	if (normalLoc >= 0) {
	    glEnableVertexAttribArray (normalLoc);
	    glVertexAttribPointer (normalLoc, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	}

	glBindBuffer (GL_ARRAY_BUFFER, sub.vboTangents);
	glBufferData (
	    GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.tangents.size () * sizeof (float)),
	    subMeshData.tangents.data (), GL_STATIC_DRAW
	);
	const GLint tangentLoc = glGetAttribLocation (program, "a_Tangent4");
	if (tangentLoc >= 0) {
	    glEnableVertexAttribArray (tangentLoc);
	    glVertexAttribPointer (tangentLoc, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
	}

	glBindBuffer (GL_ARRAY_BUFFER, sub.vboUVs);
	glBufferData (
	    GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.uvs.size () * sizeof (float)),
	    subMeshData.uvs.data (), GL_STATIC_DRAW
	);
	const GLint texCoordLoc = glGetAttribLocation (program, "a_TexCoord");
	if (texCoordLoc >= 0) {
	    glEnableVertexAttribArray (texCoordLoc);
	    glVertexAttribPointer (texCoordLoc, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
	}

	if (!subMeshData.bones.empty () && !this->m_bones.empty ()) {
	    sub.pass->addUniform ("g_Bones", this->m_bones.data (), static_cast<int> (this->m_bones.size ()));

	    glGenBuffers (1, &sub.vboBones);
	    glBindBuffer (GL_ARRAY_BUFFER, sub.vboBones);
	    glBufferData (
		GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.bones.size () * sizeof (uint32_t)),
		subMeshData.bones.data (), GL_STATIC_DRAW
	    );
	    if (const GLint location = glGetAttribLocation (program, "a_BlendIndices"); location >= 0) {
		glEnableVertexAttribArray (location);
		glVertexAttribIPointer (location, 4, GL_UNSIGNED_INT, 0, nullptr);
	    }

	    glGenBuffers (1, &sub.vboBoneWeights);
	    glBindBuffer (GL_ARRAY_BUFFER, sub.vboBoneWeights);
	    glBufferData (
		GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.boneWeights.size () * sizeof (float)),
		subMeshData.boneWeights.data (), GL_STATIC_DRAW
	    );
	    if (const GLint location = glGetAttribLocation (program, "a_BlendWeights"); location >= 0) {
		glEnableVertexAttribArray (location);
		glVertexAttribPointer (location, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }
	}

	glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, sub.ebo);
	glBufferData (
	    GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr> (subMeshData.indices.size () * sizeof (uint32_t)),
	    subMeshData.indices.data (), GL_STATIC_DRAW
	);

	glGenVertexArrays (1, &sub.shadowVao);
	glBindVertexArray (sub.shadowVao);
	glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, sub.ebo);
	const auto attribute = [] (const GLuint buffer, const GLuint place, const GLint size) {
	    glBindBuffer (GL_ARRAY_BUFFER, buffer);
	    glEnableVertexAttribArray (place);
	    glVertexAttribPointer (place, size, GL_FLOAT, GL_FALSE, 0, nullptr);
	};
	attribute (sub.vboPositions, Shadows::Position, 3);
	attribute (sub.vboUVs, Shadows::TexCoord, 2);
	if (sub.vboBones != 0) {
	    attribute (sub.vboBoneWeights, Shadows::BoneWeights, 4);
	    glBindBuffer (GL_ARRAY_BUFFER, sub.vboBones);
	    glEnableVertexAttribArray (Shadows::Bones);
	    glVertexAttribIPointer (Shadows::Bones, 4, GL_UNSIGNED_INT, 0, nullptr);
	}

	glBindVertexArray (static_cast<GLuint> (prevVAO));

	sub.pass->setGeometryCallback (
	    [&sub] () {
		glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &sub.prevVAO);
		glBindVertexArray (sub.vao);
	    },
	    [&sub] () { glDrawElements (GL_TRIANGLES, sub.indexCount, GL_UNSIGNED_INT, nullptr); },
	    [&sub] () { glBindVertexArray (static_cast<GLuint> (sub.prevVAO)); }
	);
    }

    sLog.out ("Loaded model '", this->m_model.modelPath, "': ", this->m_subMeshes.size (), " sub-mesh(es)");
}

void CModel::render () {
    this->renderOpaque ();
    this->renderTransparent ();
}

void CModel::prepare () {
    this->m_prepared = true;
    this->advanceAnimationTime ();

    this->m_shown = this->getModel ().visible->value->getBool () && this->ancestorsVisible (this->getModel ());
    if (!this->m_shown) {
	return;
    }

    this->updateModelMatrix ();
    if (!this->m_bones.empty ()) {
	// copied, the shader's uniform keeps the address
	std::ranges::copy (
	    this->m_skeleton.getModel ().skinMatrices (this->m_skeleton.getPlaying ()), this->m_bones.begin ()
	);
    }
}

void CModel::renderOpaque () {
    if (!this->m_prepared) {
	this->prepare ();
    }
    this->m_prepared = false;

    if (this->m_shown) {
	this->renderParts (true);
    }
}

void CModel::renderShadow (Shadows& shadows) const {
    if (!this->m_shown || !this->m_model.castShadow->value->getBool ()) {
	return;
    }

    for (const auto& sub : this->m_subMeshes) {
	// measured: neither what can be seen through nor the lighting, culling or depth of the material matter
	// otherwise
	if (!sub.opaque) {
	    continue;
	}
	GLuint cutout = GL_NONE;
	if (sub.pass->getPass ().blending == BlendingMode_AlphaToCoverage) {
	    const auto texture = sub.pass->resolveTexture0 ();
	    cutout = texture != nullptr ? texture->getTextureID (0) : GL_NONE;
	}
	static const std::vector<glm::mat4x3> none = {};
	shadows.use (this->m_modelMatrix, cutout, sub.vboBones != 0 ? this->m_bones : none);
	glBindVertexArray (sub.shadowVao);
	glDrawElements (GL_TRIANGLES, sub.indexCount, GL_UNSIGNED_INT, nullptr);
    }
}

void CModel::renderTransparent () {
    if (this->m_shown) {
	this->renderParts (false);
    }
}

void CModel::renderParts (const bool opaque) {
    // the scene is drawn upside down, which also turns the triangles around
    glFrontFace (GL_CW);
    for (const auto& sub : this->m_subMeshes) {
	if (sub.opaque == opaque) {
	    sub.pass->render ();
	}
    }
    glFrontFace (GL_CCW);
}
