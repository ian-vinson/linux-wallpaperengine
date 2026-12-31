#include "ScriptableObjectAdapter.h"

#include "EffectAdapter.h"
#include "Mat4Adapter.h"
#include "PlaybackAdapter.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include "WallpaperEngine/Render/Objects/Skeleton.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <algorithm>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <ranges>

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Scripting::Adapters;

namespace {
// magic value used to ensure the opaque value we got back is actually the ScriptableObject container
constexpr unsigned int LAYER_MAGIC = 0xf55afa5a;

/** Remembers the id instead of the layer itself, scripts can keep this for longer than the layer exists */
struct LayerContainer {
    unsigned int magic;
    ScriptEngine& engine;
    WallpaperEngine::Render::Wallpapers::CScene& scene;
    int id;
};

enum LayerKind { ImageLayer = 1, TextLayer = 2, ParticleLayer = 4, SoundLayer = 8, ModelLayer = 16, OtherLayer = 32 };
constexpr int Placed = ImageLayer | TextLayer | ParticleLayer | ModelLayer | OtherLayer;
constexpr int Any = Placed | SoundLayer;

LayerKind kindOf (const ScriptableObject& object) {
    return object.is<CImage> ()   ? ImageLayer
	: object.is<CText> ()     ? TextLayer
	: object.is<CParticle> () ? ParticleLayer
	: object.is<CSound> ()    ? SoundLayer
	: object.is<CModel> ()    ? ModelLayer
				  : OtherLayer;
}

LayerContainer* containerOf (JSValueConst value) {
    JSClassID classId = 0;
    auto* container = static_cast<LayerContainer*> (JS_GetAnyOpaque (value, &classId));
    return container != nullptr && container->magic == LAYER_MAGIC ? container : nullptr;
}

void finalizeLayer (JSRuntime*, JSValueConst value) { delete containerOf (value); }

struct Property {
    const char* name;
    int kinds;
};

// measured in the real program: anything else is undefined, and what a script writes there stays with the layer's
// object
constexpr Property PROPERTIES[] = {
    { "name", Any },
    { "origin", Any },
    { "angles", Any },
    { "scale", Any },
    { "visible", Placed },
    { "parallaxDepth", Placed },
    { "alpha", ImageLayer | TextLayer },
    { "color", ImageLayer | TextLayer },
    { "alignment", ImageLayer },
    { "solid", ImageLayer | TextLayer },
    { "perspective", ImageLayer | TextLayer | ModelLayer },
    { "brightness", ImageLayer },
    { "text", TextLayer },
    { "pointsize", TextLayer },
    { "font", TextLayer },
    { "padding", TextLayer },
    { "horizontalalign", TextLayer },
    { "verticalalign", TextLayer },
    { "anchor", TextLayer },
    { "opaquebackground", TextLayer },
    { "backgroundcolor", TextLayer },
    { "limitrows", TextLayer },
    { "maxrows", TextLayer },
    { "limitwidth", TextLayer },
    { "maxwidth", TextLayer },
    { "volume", SoundLayer },
    { "zoom", OtherLayer },
    { "fov", OtherLayer },
};

JSValue property_get (JSContext* ctx, JSValueConst self, int, JSValueConst*, int index) {
    auto* object = ScriptableObjectAdapter::extract (self);
    const auto* value = object != nullptr ? object->findProperty (PROPERTIES[index].name) : nullptr;

    return value != nullptr
	? containerOf (self)->engine.dynamicToJs (*value, ScriptableObject::getPropertyKind (PROPERTIES[index].name))
	: JS_UNDEFINED;
}

JSValue property_set (JSContext* ctx, JSValueConst self, int argc, JSValueConst* argv, int index) {
    auto* object = ScriptableObjectAdapter::extract (self);
    auto* value = object != nullptr ? object->findProperty (PROPERTIES[index].name) : nullptr;

    if (value != nullptr && argc > 0) {
	containerOf (self)->engine.jsToDynamic (
	    argv[0], *value, ScriptableObject::getPropertyKind (PROPERTIES[index].name)
	);
    }

    return JS_UNDEFINED;
}

JSValue layer_get_size (JSContext* ctx, JSValueConst self, int, JSValueConst*) {
    auto* object = ScriptableObjectAdapter::extract (self);
    const auto size = object != nullptr ? object->findSize () : std::nullopt;

    return size.has_value () ? containerOf (self)->engine.getAdapters ().vec2->instantiate (DynamicValue (*size))
			     : JS_UNDEFINED;
}

JSValue ignore (JSContext*, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }

JSValue layer_get_parent (JSContext* ctx, JSValueConst self, int, JSValueConst*) {
    const auto* object = ScriptableObjectAdapter::extract (self);

    if (object == nullptr || !object->getObject ().parent.has_value ()) {
	return JS_NULL;
    }

    for (auto* other : containerOf (self)->scene.getObjectsByRenderOrder ()) {
	if (other->getId () == *object->getObject ().parent && other->is<ScriptableObject> ()) {
	    return containerOf (self)->engine.getAdapters ().object->instantiate (*other->as<ScriptableObject> ());
	}
    }

    return JS_NULL;
}

JSValue layer_get_children (JSContext* ctx, JSValueConst self, int, JSValueConst*) {
    const auto* object = ScriptableObjectAdapter::extract (self);
    const JSValue result = JS_NewArray (ctx);
    uint32_t index = 0;

    if (object == nullptr) {
	return result;
    }

    for (auto* other : containerOf (self)->scene.getObjectsByRenderOrder ()) {
	if (other->getObject ().parent == object->getId () && other->is<ScriptableObject> ()) {
	    JS_SetPropertyUint32 (
		ctx, result, index++,
		containerOf (self)->engine.getAdapters ().object->instantiate (*other->as<ScriptableObject> ())
	    );
	}
    }

    return result;
}

JSValue layer_get_transform_matrix (JSContext* ctx, JSValueConst self, int, JSValueConst*) {
    const auto* object = ScriptableObjectAdapter::extract (self);

    return object != nullptr ? containerOf (self)->engine.getAdapters ().mat4->wrap (object->getTransformMatrix ())
			     : JS_NULL;
}

/** Points on puppets can be given by their name or their index */
std::string attachmentName (JSContext* ctx, const ScriptableObject& object, JSValueConst value) {
    if (JS_IsNumber (value)) {
	int index = -1;
	JS_ToInt32 (ctx, &index, value);
	const auto* skeleton = object.getSkeleton ();
	return skeleton != nullptr && index >= 0
		&& static_cast<size_t> (index) < skeleton->getModel ().attachments.size ()
	    ? skeleton->getModel ().attachments[index].name
	    : "";
    }

    const char* text = JS_ToCString (ctx, value);
    const std::string result = text != nullptr ? text : "";
    JS_FreeCString (ctx, text);
    return result;
}

// measured in the real program: the forms are (parent, stay) and (parent, attachment, stay). With a point to follow,
// "stay" puts the layer right there. Names of points that don't exist count as none at all, numbers always as one
JSValue layer_set_parent (JSContext* ctx, JSValueConst self, int argc, JSValueConst* argv) {
    auto* object = ScriptableObjectAdapter::extract (self);

    if (object == nullptr) {
	return JS_UNDEFINED;
    }

    const auto* parent = argc > 0 ? containerOf (self)->engine.getSceneObject ().findLayer (argv[0]) : nullptr;
    const bool named = argc > 1 && (JS_IsString (argv[1]) || JS_IsNumber (argv[1]));
    const std::string attachment = named && parent != nullptr ? attachmentName (ctx, *parent, argv[1]) : "";
    const bool attached
	= parent != nullptr && named && (JS_IsNumber (argv[1]) || parent->attachmentMatrix (attachment).has_value ());
    const int last = argc > 2 || named ? 2 : 1;
    const bool stay = argc > last && JS_ToBool (ctx, argv[last]) > 0;

    try {
	object->setParent (
	    parent, attached ? attachment : "",
	    !stay          ? ScriptableObject::Move::KeepValues
		: attached ? ScriptableObject::Move::ToParent
			   : ScriptableObject::Move::KeepPlace
	);
    } catch (const std::exception& e) {
	return JS_ThrowTypeError (ctx, "%s", e.what ());
    }
    return JS_UNDEFINED;
}

enum BoneValue { BoneCount, BoneIndex, BoneParent, BoneTransform, LocalBoneTransform, LocalBoneOrigin };

JSValue layer_get_bone (JSContext* ctx, JSValueConst self, int argc, JSValueConst* argv, int what) {
    const auto* object = ScriptableObjectAdapter::extract (self);
    const auto* skeleton = object != nullptr ? object->getSkeleton () : nullptr;
    const auto& adapters = containerOf (self)->engine.getAdapters ();
    const auto count = skeleton != nullptr ? static_cast<int> (skeleton->getModel ().bones.size ()) : 0;
    int index = -1;

    if (what == BoneCount) {
	return JS_NewInt32 (ctx, count);
    }

    if (argc > 0 && JS_IsNumber (argv[0])) {
	// the index is only there for names
	if (what != BoneIndex) {
	    JS_ToInt32 (ctx, &index, argv[0]);
	}
    } else if (const char* name = argc > 0 ? JS_ToCString (ctx, argv[0]) : nullptr; name != nullptr) {
	for (int i = count - 1; i >= 0; i--) {
	    index = skeleton->getModel ().bones[i].name == name ? i : index;
	}
	JS_FreeCString (ctx, name);
    }

    const bool found = index >= 0 && index < count;
    const int parent = found ? skeleton->getModel ().bones[index].parent : -1;

    if (what == BoneIndex) {
	return JS_NewInt32 (ctx, found ? index : -1);
    }
    if (what == BoneParent) {
	return JS_NewInt32 (ctx, parent);
    }

    // measured in the real program: bones that don't exist are where nothing is
    glm::mat4 result (1.0f);
    if (found) {
	const auto bones = skeleton->getBones ();
	result = what == BoneTransform ? object->getTransformMatrix () * bones[index]
	    : parent >= 0              ? glm::inverse (bones[parent]) * bones[index]
				       : bones[index];
    }
    return what == LocalBoneOrigin ? adapters.vec3->instantiate (DynamicValue (glm::vec3 (result[3])))
				   : adapters.mat4->wrap (result);
}

enum AttachmentValue { AttachmentIndex, AttachmentMatrix, AttachmentOrigin, AttachmentAngles };

JSValue layer_get_attachment (JSContext* ctx, JSValueConst self, int argc, JSValueConst* argv, int what) {
    const auto* object = ScriptableObjectAdapter::extract (self);

    if (object == nullptr) {
	return JS_UNDEFINED;
    }

    const std::string name = argc > 0 ? attachmentName (ctx, *object, argv[0]) : "";

    if (what == AttachmentIndex) {
	int index = -1;
	if (object->getSkeleton () != nullptr && argc > 0 && JS_IsString (argv[0])) {
	    const auto& attachments = object->getSkeleton ()->getModel ().attachments;
	    const auto match
		= std::ranges::find (attachments, name, &WallpaperEngine::Data::Parsers::PuppetAttachment::name);
	    index = match != attachments.end () ? static_cast<int> (match - attachments.begin ()) : -1;
	}
	return JS_NewInt32 (ctx, index);
    }

    // measured in the real program: it's the layer itself if there is no such point
    const glm::mat4 result
	= object->getTransformMatrix () * object->attachmentMatrix (name).value_or (glm::mat4 (1.0f));
    const auto& adapters = containerOf (self)->engine.getAdapters ();

    if (what == AttachmentMatrix) {
	return adapters.mat4->wrap (result);
    }
    if (what == AttachmentOrigin) {
	return adapters.vec3->instantiate (DynamicValue (glm::vec3 (result[3])));
    }

    glm::vec3 angles (0.0f);
    glm::mat4 turn (1.0f);
    for (int axis = 0; axis < 3; axis++) {
	if (const float length = glm::length (glm::vec3 (result[axis])); length > 0.0f) {
	    turn[axis] = result[axis] / length;
	}
    }
    glm::extractEulerAngleZYX (turn, angles.z, angles.y, angles.x);
    return adapters.vec3->instantiate (DynamicValue (glm::degrees (angles)));
}

enum Action { Play, Pause, Stop, IsPlaying };

JSValue sound_control (JSContext* ctx, JSValueConst self, int, JSValueConst*, int action) {
    auto* object = ScriptableObjectAdapter::extract (self);

    if (object == nullptr) {
	return JS_UNDEFINED;
    }

    auto& sound = *object->as<CSound> ();

    switch (action) {
	case Play:
	    sound.play ();
	    return JS_UNDEFINED;
	case Pause:
	    sound.pause ();
	    return JS_UNDEFINED;
	case Stop:
	    sound.stop ();
	    return JS_UNDEFINED;
	default:
	    return JS_NewBool (ctx, sound.isPlaying ());
    }
}

JSValue particle_control (JSContext* ctx, JSValueConst self, int, JSValueConst*, int action) {
    auto* object = ScriptableObjectAdapter::extract (self);

    if (object == nullptr) {
	return JS_UNDEFINED;
    }

    auto& particles = *object->as<CParticle> ();

    switch (action) {
	case Play:
	    particles.play ();
	    return JS_UNDEFINED;
	case Pause:
	    particles.pause ();
	    return JS_UNDEFINED;
	case Stop:
	    particles.stop ();
	    return JS_UNDEFINED;
	default:
	    return JS_NewBool (ctx, particles.isPlaying ());
    }
}

JSValue particle_emit (JSContext* ctx, JSValueConst self, int argc, JSValueConst* argv) {
    auto* object = ScriptableObjectAdapter::extract (self);
    int32_t count = 1;

    if (argc > 0 && JS_IsNumber (argv[0])) {
	JS_ToInt32 (ctx, &count, argv[0]);
    }
    if (object != nullptr && count > 0) {
	object->as<CParticle> ()->emitParticles (static_cast<uint32_t> (count));
    }

    return JS_UNDEFINED;
}

struct InstanceSetting {
    const char* name;
    ValueKind kind;
    UserSettingUniquePtr ParticleInstanceOverride::* setting;
};

constexpr InstanceSetting INSTANCE_SETTINGS[] = {
    { "alpha", ValueKind::Number, &ParticleInstanceOverride::alpha },
    { "size", ValueKind::Number, &ParticleInstanceOverride::size },
    { "count", ValueKind::Number, &ParticleInstanceOverride::count },
    { "speed", ValueKind::Number, &ParticleInstanceOverride::speed },
    { "lifetime", ValueKind::Number, &ParticleInstanceOverride::lifetime },
    { "rate", ValueKind::Number, &ParticleInstanceOverride::rate },
    { "colorn", ValueKind::Vector3, &ParticleInstanceOverride::colorn },
};

JSValue instance_get (JSContext* ctx, JSValueConst, int, JSValueConst*, int index, JSValueConst* layer) {
    const auto* object = ScriptableObjectAdapter::extract (layer[0]);
    const auto& [name, kind, setting] = INSTANCE_SETTINGS[index];

    return object != nullptr
	? containerOf (layer[0])->engine.dynamicToJs (*(object->as<CParticle> ()->getInstance ().*setting)->value, kind)
	: JS_UNDEFINED;
}

JSValue instance_set (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int index, JSValueConst* layer) {
    auto* object = ScriptableObjectAdapter::extract (layer[0]);
    const auto& [name, kind, setting] = INSTANCE_SETTINGS[index];

    if (object != nullptr && argc > 0) {
	containerOf (layer[0])->engine.jsToDynamic (
	    argv[0], *(object->as<CParticle> ()->getInstance ().*setting)->value, kind
	);
    }

    return JS_UNDEFINED;
}

JSValue point_get (JSContext* ctx, JSValueConst, int, JSValueConst*, int index, JSValueConst* layer) {
    const auto* object = ScriptableObjectAdapter::extract (layer[0]);

    return object != nullptr ? containerOf (layer[0])->engine.getAdapters ().vec3->instantiate (
				   DynamicValue (object->as<CParticle> ()->getPointOffset (index))
			       )
			     : JS_UNDEFINED;
}

JSValue point_set (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int index, JSValueConst* layer) {
    auto* object = ScriptableObjectAdapter::extract (layer[0]);

    if (object != nullptr && argc > 0) {
	DynamicValue value (object->as<CParticle> ()->getPointOffset (index));
	containerOf (layer[0])->engine.jsToDynamic (argv[0], value, ValueKind::Vector3);
	object->as<CParticle> ()->setPointOffset (index, value.getVec3 ());
    }

    return JS_UNDEFINED;
}

JSValue particle_get_instance (JSContext* ctx, JSValueConst self, int, JSValueConst*) {
    const JSValue result = JS_NewObject (ctx);
    JSValueConst layer[] = { self };
    const auto define = [&] (const char* name, JSCFunctionData* get, JSCFunctionData* set, const int index) {
	const JSAtom atom = JS_NewAtom (ctx, name);
	JS_DefinePropertyGetSet (
	    ctx, result, atom, JS_NewCFunctionData (ctx, get, 0, index, 1, layer),
	    JS_NewCFunctionData (ctx, set, 1, index, 1, layer), JS_PROP_ENUMERABLE
	);
	JS_FreeAtom (ctx, atom);
    };

    for (int i = 0; i < static_cast<int> (std::size (INSTANCE_SETTINGS)); i++) {
	define (INSTANCE_SETTINGS[i].name, instance_get, instance_set, i);
    }
    for (int i = 0; i < 8; i++) {
	define (("controlpoint" + std::to_string (i)).c_str (), point_get, point_set, i);
    }

    return result;
}
}

ScriptableObjectAdapter::ScriptableObjectAdapter (ScriptEngine& engine) : ObjectAdapter (engine) {
    this->registerType ({ .class_name = "ILayer", .finalizer = finalizeLayer });
}

JSValue ScriptableObjectAdapter::getPrototype (const ScriptableObject& object) {
    const int kind = kindOf (object);
    const auto [it, added] = this->m_prototypes.try_emplace (kind, JS_UNDEFINED);

    if (!added) {
	return it->second;
    }

    JSContext* ctx = this->m_engine.getContext ();
    const JSValue prototype = it->second = JS_NewObject (ctx);
    const auto accessor = [&] (const char* name, const JSValue get, const JSValue set) {
	const JSAtom atom = JS_NewAtom (ctx, name);
	JS_DefinePropertyGetSet (ctx, prototype, atom, get, set, JS_PROP_ENUMERABLE);
	JS_FreeAtom (ctx, atom);
    };
    const auto method = [&] (const int kinds, const char* name, JSCFunction* function, const int length) {
	if ((kinds & kind) != 0) {
	    JS_SetPropertyStr (ctx, prototype, name, JS_NewCFunction (ctx, function, name, length));
	}
    };

    for (int i = 0; i < static_cast<int> (std::size (PROPERTIES)); i++) {
	if ((PROPERTIES[i].kinds & kind) != 0) {
	    accessor (
		PROPERTIES[i].name, JS_NewCFunctionMagic (ctx, property_get, "get", 0, JS_CFUNC_generic_magic, i),
		JS_NewCFunctionMagic (ctx, property_set, "set", 1, JS_CFUNC_generic_magic, i)
	    );
	}
    }

    if ((kind & (ImageLayer | TextLayer)) != 0) {
	accessor ("size", JS_NewCFunction (ctx, layer_get_size, "get", 0), JS_NewCFunction (ctx, ignore, "set", 1));
    }
    if (kind == ParticleLayer) {
	accessor (
	    "instance", JS_NewCFunction (ctx, particle_get_instance, "get", 0), JS_NewCFunction (ctx, ignore, "set", 1)
	);
    }
    if (kind == SoundLayer || kind == ParticleLayer) {
	auto* control = kind == SoundLayer ? sound_control : particle_control;
	for (const auto& [name, action] :
	     { std::pair { "play", Play }, { "pause", Pause }, { "stop", Stop }, { "isPlaying", IsPlaying } }) {
	    JS_SetPropertyStr (
		ctx, prototype, name, JS_NewCFunctionMagic (ctx, control, name, 0, JS_CFUNC_generic_magic, action)
	    );
	}
    }

    method (Any, "getParent", layer_get_parent, 0);
    method (Any, "getChildren", layer_get_children, 0);
    method (Any, "getTransformMatrix", layer_get_transform_matrix, 0);
    method (Any, "getAnimation", layer_get_animation, 1);
    method (ImageLayer | TextLayer | ModelLayer, "getEffect", layer_get_effect, 1);
    method (ImageLayer | TextLayer | ModelLayer, "getEffectCount", layer_get_effect_count, 0);
    method (ImageLayer, "getTextureAnimation", layer_get_texture_animation, 0);
    method (ImageLayer, "getVideoTexture", layer_get_video_texture, 0);
    method (ImageLayer | ModelLayer, "getAnimationLayer", layer_get_animation_layer, 1);
    method (ImageLayer | ModelLayer, "getAnimationLayerCount", layer_get_animation_layer_count, 0);
    method (ParticleLayer, "emitParticles", particle_emit, 1);
    method (Any, "setParent", layer_set_parent, 1);

    const auto lookup = [&] (const char* name, JSCFunctionMagic* function, const int what) {
	JS_SetPropertyStr (
	    ctx, prototype, name, JS_NewCFunctionMagic (ctx, function, name, 1, JS_CFUNC_generic_magic, what)
	);
    };
    lookup ("getAttachmentIndex", layer_get_attachment, AttachmentIndex);
    lookup ("getAttachmentMatrix", layer_get_attachment, AttachmentMatrix);
    lookup ("getAttachmentOrigin", layer_get_attachment, AttachmentOrigin);
    lookup ("getAttachmentAngles", layer_get_attachment, AttachmentAngles);
    if (kind == ImageLayer || kind == ModelLayer) {
	lookup ("getBoneCount", layer_get_bone, BoneCount);
	lookup ("getBoneIndex", layer_get_bone, BoneIndex);
	lookup ("getBoneParentIndex", layer_get_bone, BoneParent);
	lookup ("getBoneTransform", layer_get_bone, BoneTransform);
	lookup ("getLocalBoneTransform", layer_get_bone, LocalBoneTransform);
	lookup ("getLocalBoneOrigin", layer_get_bone, LocalBoneOrigin);
    }

    return prototype;
}

JSValue ScriptableObjectAdapter::instantiate (ScriptableObject& object) {
    JSContext* ctx = this->m_engine.getContext ();
    const auto [it, added] = this->m_layers.try_emplace (object.getId (), JS_UNDEFINED);

    if (added) {
	it->second = JS_NewObjectProtoClass (ctx, this->getPrototype (object), this->m_classId);
	JS_SetOpaque (
	    it->second,
	    new LayerContainer {
		.magic = LAYER_MAGIC, .engine = this->m_engine, .scene = object.getScene (), .id = object.getId () }
	);
    }

    return JS_DupValue (ctx, it->second);
}

JSValue ScriptableObjectAdapter::instantiate (DynamicValue& value) {
    throw std::runtime_error ("Cannot create a ScriptableObject instance from a DynamicValue");
}

void ScriptableObjectAdapter::forget (const int id) {
    if (const auto it = this->m_layers.find (id); it != this->m_layers.end ()) {
	JS_FreeValue (this->m_engine.getContext (), it->second);
	this->m_layers.erase (it);
    }
}

void ScriptableObjectAdapter::releaseBeforeRuntimeShutdown () {
    for (auto* values : { &this->m_layers, &this->m_prototypes }) {
	for (const auto& value : *values | std::views::values) {
	    JS_FreeValue (this->m_engine.getContext (), value);
	}
	values->clear ();
    }
}

ScriptableObject* ScriptableObjectAdapter::extract (JSValueConst value) {
    const auto* container = containerOf (value);
    const auto* object = container != nullptr ? container->scene.getObject (container->id) : nullptr;

    return object != nullptr && object->is<ScriptableObject> ()
	? const_cast<ScriptableObject*> (object->as<ScriptableObject> ())
	: nullptr;
}
