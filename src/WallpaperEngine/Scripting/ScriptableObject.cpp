#include "ScriptableObject.h"

#include "ScriptEngine.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <ranges>
#include <stdexcept>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Scripting;

ScriptableObject::ScriptableObject (Wallpapers::CScene& scene, const Object& object) : CObject (scene, object) {
    // register common dynamic values
    this->registerProperty ("origin", *object.origin->value);
    this->registerProperty ("scale", *object.groupScale->value);
    this->registerProperty ("angles", *object.groupAngles->value);
    this->registerProperty ("visible", *object.groupVisible->value);
    this->registerProperty ("parallaxDepth", *object.parallaxDepth->value);
    this->addProperty ("name", object.name);
}

DynamicValue* ScriptableObject::findProperty (const std::string& name) {
    const auto it = this->m_properties.find (name);
    return it != this->m_properties.end () ? &it->second.value : nullptr;
}

const DynamicValue* ScriptableObject::findProperty (const std::string& name) const {
    return const_cast<ScriptableObject*> (this)->findProperty (name);
}

ValueKind ScriptableObject::getPropertyKind (const std::string& name) {
    static const std::map<std::string, ValueKind> kinds = {
	{ "origin", ValueKind::Vector3 },
	{ "scale", ValueKind::Vector3 },
	{ "angles", ValueKind::Angles },
	{ "color", ValueKind::Color },
	{ "colorn", ValueKind::Vector3 },
	{ "backgroundcolor", ValueKind::Color },
	{ "parallaxDepth", ValueKind::Vector2 },
	{ "padding", ValueKind::Vector2 },
	{ "visible", ValueKind::Boolean },
	{ "solid", ValueKind::Boolean },
	{ "perspective", ValueKind::Boolean },
	{ "opaquebackground", ValueKind::Boolean },
	{ "limitrows", ValueKind::Boolean },
	{ "limitwidth", ValueKind::Boolean },
	{ "name", ValueKind::Text },
	{ "text", ValueKind::Text },
	{ "font", ValueKind::Text },
	{ "alignment", ValueKind::Text },
	{ "horizontalalign", ValueKind::Text },
	{ "verticalalign", ValueKind::Text },
	{ "anchor", ValueKind::Text },
    };
    // some belong to a part of the layer, which comes first in their name
    const auto it = kinds.find (name.substr (name.rfind (' ') + 1));
    return it != kinds.end () ? it->second : ValueKind::Number;
}

const std::string& ScriptableObject::getName () const { return this->findProperty ("name")->getString (); }

glm::vec2 ScriptableObject::getAlignmentOffset () const {
    const auto size = const_cast<ScriptableObject*> (this)->findSize ();
    const auto* value = this->findProperty ("alignment");

    if (!size.has_value () || value == nullptr) {
	return {};
    }

    const auto has = [&value] (const char* side) { return value->getString ().find (side) != std::string::npos; };
    return *size / 2.0f
	* glm::vec2 (has ("left") ? 1.0f : has ("right") ? -1.0f : 0.0f, has ("bottom") ? 1.0f : has ("top") ? -1.0f : 0.0f);
}

glm::mat4 ScriptableObject::getTransformMatrix () const {
    if (!this->getScene ().getCamera ().isOrthogonal ()) {
	return this->worldMatrix (this->getObject ());
    }

    const auto transform = this->resolveTransform (this->getObject ());
    glm::mat4 result = glm::translate (glm::mat4 (1.0f), transform.origin);
    result = glm::rotate (result, transform.angle, glm::vec3 (0.0f, 0.0f, 1.0f));
    result = glm::scale (result, transform.scale);
    return glm::translate (result, glm::vec3 (this->getAlignmentOffset (), 0.0f));
}

void ScriptableObject::setParent (const ScriptableObject* parent, const std::string& attachment, const Move move) {
    for (const CObject* other = parent; other != nullptr;) {
	if (other == this) {
	    throw std::invalid_argument ("Invalid parent configuration.");
	}
	const auto next = other->getObject ().parent;
	other = next.has_value () ? this->getScene ().getObject (*next) : nullptr;
    }

    auto& object = const_cast<Object&> (this->getObject ());
    const auto before = this->resolveTransform (object);

    object.parent = parent != nullptr ? std::optional (parent->getId ()) : std::nullopt;
    object.attachment = attachment;

    // TODO: layers that keep their place in 3D scenes, where they can be turned around every axis
    if (move == Move::KeepValues || (move == Move::KeepPlace && !this->getScene ().getCamera ().isOrthogonal ())) {
	return;
    }

    auto* origin = this->findProperty ("origin");
    auto* scale = this->findProperty ("scale");
    auto* angles = this->findProperty ("angles");
    glm::vec3 turned = angles->getVec3 ();
    const auto set = [] (DynamicValue* value, const glm::vec3& to) { value->update (to, DynamicValue::UpdateSource::Script); };

    // without a place of its own it is where the parent, or the point on it, is
    set (origin, glm::vec3 (0.0f));
    set (scale, glm::vec3 (1.0f));
    if (move == Move::ToParent) {
	set (angles, glm::vec3 (0.0f));
	return;
    }
    set (angles, glm::vec3 (turned.x, turned.y, 0.0f));
    const auto base = this->resolveTransform (object);
    const auto divide = [] (const float a, const float b) { return b != 0.0f ? a / b : 0.0f; };
    const glm::vec3 away = before.origin - base.origin;
    const float cos = std::cos (base.angle);
    const float sin = std::sin (base.angle);

    turned.z = before.angle - base.angle;
    set (origin,
	 { divide (away.x * cos + away.y * sin, base.scale.x), divide (away.y * cos - away.x * sin, base.scale.y),
	   divide (away.z, base.scale.z) });
    set (scale,
	 { divide (before.scale.x, base.scale.x), divide (before.scale.y, base.scale.y), divide (before.scale.z, base.scale.z) });
    set (angles, turned);
}

std::optional<glm::vec2> ScriptableObject::findLocalPosition (const glm::vec2& position) {
    const auto size = this->findSize ();
    const auto* solid = this->findProperty ("solid");

    // TODO: layers in 3D scenes, which need the direction from the camera
    if (!size.has_value () || (solid != nullptr && !solid->getBool ()) || !this->getScene ().getCamera ().isOrthogonal ()) {
	return std::nullopt;
    }

    const auto transform = this->resolveTransform (this->getObject ());
    if (transform.scale.x == 0.0f || transform.scale.y == 0.0f) {
	return std::nullopt;
    }

    const glm::vec2 shift = this->parallaxShift (this->getObject ());
    const glm::vec2 away = position - glm::vec2 (transform.origin) - glm::vec2 (shift.x, -shift.y);
    const float cos = std::cos (transform.angle);
    const float sin = std::sin (transform.angle);
    const glm::vec2 turned = glm::vec2 (away.x * cos + away.y * sin, away.y * cos - away.x * sin) / glm::vec2 (transform.scale)
	- this->findMiddle ();
    const glm::vec2 result (turned.x + size->x / 2.0f, size->y / 2.0f - turned.y);

    if (result.x < 0.0f || result.y < 0.0f || result.x > size->x || result.y > size->y) {
	return std::nullopt;
    }
    return result;
}

const std::map<std::string, ScriptableObject::PropertyEntry>& ScriptableObject::getProperties () const {
    return this->m_properties;
}

void ScriptableObject::registerAnimationLayers (const std::vector<ImageAnimationLayerUniquePtr>& layers) {
    for (size_t i = 0; i < layers.size (); i++) {
	const std::string name = "animationlayers " + std::to_string (i) + " ";
	this->registerProperty (name + "rate", *layers[i]->rate->value, static_cast<int> (i));
	this->registerProperty (name + "blend", *layers[i]->blend->value, static_cast<int> (i));
	this->registerProperty (name + "visible", *layers[i]->visible->value, static_cast<int> (i));
    }
}

void ScriptableObject::registerProperty (const std::string& name, DynamicValue& value, const int animationLayer) {
    // it holds a reference, which can't be replaced
    this->m_properties.erase (name);
    this->m_properties.emplace (name, PropertyEntry { .value = value, .animationLayer = animationLayer });
}

void ScriptableObject::addProperty (const std::string& name, DynamicValueUniquePtr value) {
    this->registerProperty (name, *value);
    this->m_ownValues.push_back (std::move (value));
}

void ScriptableObject::finalizeProperties () {
    for (const auto& [name, entry] : this->m_properties) {
	this->getScene ().getScriptEngine ().queueScript (
	    name, entry.value, { .object = this, .animationLayer = entry.animationLayer }, getPropertyKind (name)
	);
	this->getScene ().queueAnimation (
	    entry.value, *this, entry.animationLayer >= 0 ? name.substr (name.rfind (' ') + 1) : name,
	    { .animationLayer = entry.animationLayer }
	);
    }
}
