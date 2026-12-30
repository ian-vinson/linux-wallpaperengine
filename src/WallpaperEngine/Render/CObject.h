#pragma once

#include <optional>
#include <string>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Render/Wallpapers/CScene.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
class Skeleton;
}

namespace WallpaperEngine::Render {
class CObject : public Helpers::ContextAware, public TypeCaster {
public:
    CObject (Wallpapers::CScene& scene, const Object& object);
    virtual ~CObject () override = default;

    virtual void setup ();
    virtual void render ();

    [[nodiscard]] Wallpapers::CScene& getScene () const;
    [[nodiscard]] const AssetLocator& getAssetLocator () const;
    [[nodiscard]] int getId () const;
    [[nodiscard]] const Object& getObject () const;

    /** The bones and their animations, only puppets and 3D models have them */
    [[nodiscard]] virtual Objects::Skeleton* getSkeleton () const { return nullptr; }
    /** Where the middle of the object is in a 3D scene */
    [[nodiscard]] glm::vec3 getPlace () const { return this->worldMatrix (this->getObject ())[3]; }

protected:
    struct ResolvedTransform {
	glm::vec3 origin;
	glm::vec3 scale;
	float angle;
    };

    /**
     * How far the camera parallax moves the object, in the space things are drawn in (from the middle, y down).
     * An object moves as one with everything it belongs to, so this goes by the topmost parent.
     */
    [[nodiscard]] glm::vec2 parallaxShift (const Object& object) const;

    /** Where a named point of this object's puppet is, seen from the middle of the object (y up) */
    [[nodiscard]] std::optional<glm::mat4> attachmentMatrix (const std::string& name) const;

    /**
     * Walks the object's parent chain (if any) and folds each ancestor's local transform onto
     * its parent's, so a child's own origin/scale/angle compose relative to a
     * scaled/rotated/repositioned parent instead of being read as absolute scene coordinates.
     * Shared by every CObject-derived render type (CImage originally, now also CText) so parent
     * nesting behaves the same way regardless of which object type is involved.
     */
    [[nodiscard]] ResolvedTransform resolveTransform (const Object& object) const;

    /**
     * Computes the object's own transform (origin/scale/angle) without walking the
     * parent chain. Used as the per-node step of resolveTransform.
     */
    [[nodiscard]] static ResolvedTransform localTransform (const Object& object);

    /** Where the object is, with everything it belongs to. Flat scenes count from their lower left corner */
    [[nodiscard]] glm::mat4 worldMatrix (const Object& object) const;
    /** The same for drawing in a flat scene: from the middle, y down on both sides, and without any depth */
    [[nodiscard]] glm::mat4 flatMatrix (const Object& object, bool keepDepth = false) const;
    /** Same without the place of the object itself, so only what it belongs to */
    [[nodiscard]] glm::mat4 parentMatrix (const Object& object) const;
    [[nodiscard]] glm::mat4 chainMatrix (const Object& object, bool own) const;

    /**
     * Walks the object's parent chain (if any) and requires every ancestor to be visible.
     * Each object type keeps its own "visible" (image.visible, text.visible, etc, falling back
     * to the generic ObjectData::groupVisible for types with no dedicated field, e.g. Sound) --
     * this only checks ANCESTORS, not the object itself, so callers combine it with their own
     * existing visible check (e.g. `image.visible->value->getBool() && ancestorsVisible(image)`).
     * Nothing previously walked this chain for visibility (only resolveTransform did, for
     * transforms), so a parent's visible=false was never propagated to its children -- see NEW-40.
     */
    [[nodiscard]] bool ancestorsVisible (const Object& object) const;

private:
    Wallpapers::CScene& m_scene;
    const Object& m_object;
};
} // namespace WallpaperEngine::Render