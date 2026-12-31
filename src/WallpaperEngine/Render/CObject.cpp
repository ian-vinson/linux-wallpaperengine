#include "CObject.h"

#include "WallpaperEngine/Render/Objects/Skeleton.h"

#include <cmath>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/rotate_vector.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;

namespace {
glm::vec2 rotateVec2 (const glm::vec2& value, float angle) {
    const float cosAngle = std::cos (angle);
    const float sinAngle = std::sin (angle);
    return { value.x * cosAngle - value.y * sinAngle, value.x * sinAngle + value.y * cosAngle };
}

bool localVisibility (const Object& object) {
    if (object.is<Image> ()) {
	return object.as<Image> ()->visible->value->getBool ();
    }
    if (object.is<Text> ()) {
	return object.as<Text> ()->visible->value->getBool ();
    }
    if (object.is<Particle> ()) {
	return object.as<Particle> ()->visible->value->getBool ();
    }
    if (object.is<Model3D> ()) {
	return object.as<Model3D> ()->visible->value->getBool ();
    }
    return object.groupVisible->value->getBool ();
}
} // namespace

CObject::CObject (Wallpapers::CScene& scene, const Object& object) :
    Helpers::ContextAware (scene), m_scene (scene), m_object (object) { }

void CObject::setup () { }
void CObject::render () { }

Wallpapers::CScene& CObject::getScene () const { return this->m_scene; }

const AssetLocator& CObject::getAssetLocator () const { return this->getScene ().getAssetLocator (); }

int CObject::getId () const { return this->m_object.id; }

const Object& CObject::getObject () const { return this->m_object; }

namespace {
/** Most kinds of layers have a value of their own that scripts and timelines change */
glm::vec3 currentScale (const Object& object) {
    const auto& scale = object.is<Model3D> () ? object.as<Model3D> ()->scale
	: object.is<Image> ()                 ? object.as<Image> ()->scale
	: object.is<Text> ()                  ? object.as<Text> ()->scale
	: object.is<Particle> ()              ? object.as<Particle> ()->scale
					      : object.groupScale;
    return scale->value->getVec3 ();
}

glm::vec3 currentAngles (const Object& object) {
    const auto& angles = object.is<Model3D> () ? object.as<Model3D> ()->angles
	: object.is<Image> ()                  ? object.as<Image> ()->angles
	: object.is<Particle> ()               ? object.as<Particle> ()->angles
					       : object.groupAngles;
    return angles->value->getVec3 ();
}
} // namespace

CObject::ResolvedTransform CObject::localTransform (const Object& object) {
    return { object.origin->value->getVec3 (), currentScale (object), currentAngles (object).z };
}

CObject::ResolvedTransform CObject::resolveTransform (const Object& object) const {
    constexpr int kMaxParentDepth = 32;

    // Walk up the parent chain leaf-first, bounded by kMaxParentDepth to guard
    // against cycles. chain[0] is the requested object; the last entry is the root.
    const Object* chain[kMaxParentDepth + 1];
    int count = 0;
    const Object* current = &object;
    chain[count++] = current;

    while (current->parent.has_value ()) {
	if (count > kMaxParentDepth) {
	    sLog.error ("Parent transform chain is too deep; possible cycle at object id=", current->id);
	    break;
	}
	const auto* parentObject = this->getScene ().getObject (current->parent.value ());
	if (parentObject == nullptr) {
	    break;
	}
	current = &parentObject->getObject ();
	chain[count++] = current;
    }

    // Accumulate top-down: the root's local transform is already its resolved
    // transform, then fold each child onto its already-resolved parent.
    ResolvedTransform resolved = localTransform (*chain[count - 1]);
    const auto fold = [&resolved] (ResolvedTransform local) {
	const glm::vec2 offset
	    = rotateVec2 ({ local.origin.x * resolved.scale.x, local.origin.y * resolved.scale.y }, resolved.angle);
	local.origin.x = resolved.origin.x + offset.x;
	local.origin.y = resolved.origin.y + offset.y;
	local.origin.z = resolved.origin.z + local.origin.z * resolved.scale.z;
	resolved = { local.origin, local.scale * resolved.scale, local.angle + resolved.angle };
    };
    for (int i = count - 2; i >= 0; --i) {
	if (!chain[i]->attachment.empty ()) {
	    const auto* parent = this->getScene ().getObject (chain[i + 1]->id);
	    if (const auto point = parent->attachmentMatrix (chain[i]->attachment); point.has_value ()) {
		const glm::vec2 right ((*point)[0]), up ((*point)[1]);
		const float width = glm::length (right);
		const float area = right.x * up.y - right.y * up.x;
		fold (
		    {
			.origin = glm::vec3 (glm::vec2 ((*point)[3]), 0.0f),
			.scale = glm::vec3 (width, width > 0.0f ? area / width : 0.0f, 1.0f),
			.angle = std::atan2 (right.y, right.x),
		    }
		);
	    }
	}
	fold (localTransform (*chain[i]));
    }

    return resolved;
}

std::optional<glm::mat4> CObject::attachmentMatrix (const std::string& name) const {
    const auto* skeleton = this->getSkeleton ();
    return skeleton != nullptr ? skeleton->getAttachment (name) : std::nullopt;
}

glm::vec2 CObject::parallaxShift (const Object& object) const {
    const auto& parallax = this->getScene ().getScene ().camera.parallax;

    if (!this->getScene ().isParallaxEnabled ()) {
	return {};
    }

    constexpr int kMaxParentDepth = 32;
    const Object* root = &object;
    for (int depth = 0; depth < kMaxParentDepth && root->parent.has_value (); depth++) {
	const auto* parent = this->getScene ().getObject (*root->parent);
	if (parent == nullptr) {
	    break;
	}
	root = &parent->getObject ();
    }

    const glm::vec2 size (this->getScene ().getWidth (), this->getScene ().getHeight ());
    const glm::vec2 origin (root->origin->value->getVec3 ());
    const glm::vec2 middle = size / 2.0f + this->getScene ().getCamera ().getOffset ();
    const glm::vec2 fromMiddle (origin.x - middle.x, middle.y - origin.y);

    // measured with scenes of our own, see docs/origin
    return root->parallaxDepth->value->getVec2 () * parallax.amount->value->getFloat ()
	* (fromMiddle - parallax.mouseInfluence->value->getFloat () * this->getScene ().getParallaxMouse () * size);
}

glm::mat4 CObject::worldMatrix (const Object& object) const { return this->chainMatrix (object, true); }

glm::mat4 CObject::flatMatrix (const Object& object, const bool keepDepth) const {
    glm::mat4 world = this->worldMatrix (object);
    // the depth is only kept from being zero, so there still is an inverse
    for (int i = 0; i < 4 && !keepDepth; i++) {
	world[i].z = 0.0f;
    }
    world[2] = glm::vec4 (0.0f, 0.0f, 1.0f, 0.0f);

    const auto& camera = this->getScene ().getCamera ();
    const glm::mat4 flip = glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f));
    return glm::translate (glm::mat4 (1.0f), glm::vec3 (camera.getWidth () / -2.0f, camera.getHeight () / 2.0f, 0.0f))
	* flip * world * flip;
}

glm::mat4 CObject::parentMatrix (const Object& object) const { return this->chainMatrix (object, false); }

glm::mat4 CObject::chainMatrix (const Object& object, const bool own) const {
    constexpr int kMaxParentDepth = 32;
    glm::mat4 result (1.0f);
    const Object* current = &object;

    for (int depth = 0; depth <= kMaxParentDepth; depth++) {
	const glm::vec3 scale = currentScale (*current);
	const glm::vec3 angles = currentAngles (*current);

	glm::mat4 local = glm::translate (glm::mat4 (1.0f), current->origin->value->getVec3 ());
	local = glm::rotate (local, angles.z, glm::vec3 (0.0f, 0.0f, 1.0f));
	local = glm::rotate (local, angles.y, glm::vec3 (0.0f, 1.0f, 0.0f));
	local = glm::rotate (local, angles.x, glm::vec3 (1.0f, 0.0f, 0.0f));
	if (own || current != &object) {
	    result = glm::scale (local, scale) * result;
	}

	const auto* parent = current->parent.has_value () ? this->getScene ().getObject (*current->parent) : nullptr;
	if (parent == nullptr) {
	    break;
	}
	if (!current->attachment.empty ()) {
	    result = parent->attachmentMatrix (current->attachment).value_or (glm::mat4 (1.0f)) * result;
	}
	current = &parent->getObject ();
    }

    return result;
}

bool CObject::ancestorsVisible (const Object& object) const {
    constexpr int kMaxParentDepth = 32;

    const Object* current = &object;
    int depth = 0;

    while (current->parent.has_value ()) {
	if (depth++ > kMaxParentDepth) {
	    sLog.error ("Parent visibility chain is too deep; possible cycle at object id=", current->id);
	    break;
	}

	const auto* parentObject = this->getScene ().getObject (current->parent.value ());
	if (parentObject == nullptr) {
	    break;
	}

	current = &parentObject->getObject ();
	if (!localVisibility (*current)) {
	    return false;
	}
    }

    return true;
}