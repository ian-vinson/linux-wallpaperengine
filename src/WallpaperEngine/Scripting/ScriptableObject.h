#pragma once
#include "WallpaperEngine/Data/Model/Types.h"
#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Render/CObject.h"

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Scripting {
class ScriptableObject : virtual public CObject {
public:
    struct PropertyEntry {
	DynamicValue& value;
	/** Which of the animations of a puppet it belongs to, -1 if it is one of the layer itself */
	int animationLayer = -1;
    };

    ScriptableObject (Wallpapers::CScene& scene, const Object& object);
    virtual ~ScriptableObject () = default;

    /** @return The value of a property, nullptr if this layer doesn't have it */
    [[nodiscard]] DynamicValue* findProperty (const std::string& name);
    [[nodiscard]] const DynamicValue* findProperty (const std::string& name) const;
    [[nodiscard]] static ValueKind getPropertyKind (const std::string& name);

    /** What scripts find it by, they can change it */
    [[nodiscard]] const std::string& getName () const;
    /** Size in pixels before the scale, only for layers that are a rectangle */
    [[nodiscard]] virtual std::optional<glm::vec2> findSize () { return std::nullopt; }
    /** The layer that scripts on it belong to */
    [[nodiscard]] virtual ScriptableObject& getScriptLayer () { return *this; }
    /**
     * @param position A place in the scene, y up
     * @return The pixel of the layer there, from its top left corner. Nothing if that's outside, or if it isn't solid
     */
    [[nodiscard]] std::optional<glm::vec2> findLocalPosition (const glm::vec2& position);
    /** Scripts can ask for the points on a puppet too */
    using CObject::attachmentMatrix;
    /** Where the middle of the layer is in the scene */
    [[nodiscard]] glm::mat4 getTransformMatrix () const;

    /** What happens to the place of a layer that gets another parent */
    enum class Move { KeepValues, KeepPlace, ToParent };
    /**
     * Moves with another layer from now on, or with none. Throws std::invalid_argument if that one moves with this
     *
     * @param attachment The point of the other's puppet to follow, empty for the layer itself
     */
    void setParent (const ScriptableObject* parent, const std::string& attachment, Move move);

    const std::map<std::string, PropertyEntry>& getProperties () const;

    // Queues a script for every property currently registered under m_properties. Must be called
    // exactly once, after an object's FULL constructor chain (base ScriptableObject ctor plus
    // every derived class's own ctor body) has finished registering its properties -- see
    // CScene::dispatchObjectType(), the only call site. Deliberately separate from
    // registerProperty() itself: a base class commonly registers a generic placeholder (e.g.
    // ScriptableObject's own "visible" from object.groupVisible) that a derived class then
    // replaces with its own more specific value (e.g. CImage's "visible" from image.visible) --
    // queuing inline per-registerProperty() call would bind the script to whichever registration
    // happened to run first, not to the one that's actually read at render time.
    void finalizeProperties ();

protected:
    // Last registration for a given name wins. Derived classes always construct after their base
    // (C++ guarantees base ctors run first), so a subclass's own more-specific field naturally
    // replaces a base class's generic placeholder registered under the same name -- see
    // finalizeProperties() for why the actual script-queuing is deferred rather than done here.
    void registerProperty (const std::string& name, DynamicValue& value, int animationLayer = -1);
    /** The animations that play on bones */
    void registerAnimationLayers (const std::vector<Data::Model::ImageAnimationLayerUniquePtr>& layers);

    /** Same for a property that nothing else has a value for */
    void addProperty (const std::string& name, DynamicValueUniquePtr value);
    template <typename T> void addProperty (const std::string& name, const T& value) {
	auto created = std::make_unique<DynamicValue> ();
	created->update (value, DynamicValue::UpdateSource::Initialization);
	this->addProperty (name, std::move (created));
    }

private:
    /** From the origin to the middle, before scale and rotation, y up */
    [[nodiscard]] glm::vec2 getAlignmentOffset () const;
    /** Where the middle of the layer is, seen from its origin (y up) */
    [[nodiscard]] virtual glm::vec2 findMiddle () { return this->getAlignmentOffset (); }

    std::vector<DynamicValueUniquePtr> m_ownValues;
    std::map<std::string, PropertyEntry> m_properties;
};
}