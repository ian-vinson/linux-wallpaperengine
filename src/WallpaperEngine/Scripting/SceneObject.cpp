#include "SceneObject.h"

#include "Adapters/PlaybackAdapter.h"
#include "Adapters/ScriptableObjectAdapter.h"
#include "ScriptEngine.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <cmath>
#include <string_view>

using namespace WallpaperEngine::Scripting;

SceneObject* get_opaque (JSValueConst this_val) {
    JSClassID classId;
    return static_cast<SceneObject*> (JS_GetAnyOpaque (this_val, &classId));
}

namespace {
#define SCENE_SETTING(name, kind, exposed, field)                                                                      \
    { name, ValueKind::kind, exposed, [] (const SceneData& scene) -> const UserSetting& { return *scene.field; } }

// the zoom of a scene is only there for its own script, the documentation of thisScene doesn't have it
constexpr SceneObject::Setting SETTINGS[] = {
    SCENE_SETTING ("bloom", Boolean, true, camera.bloom.enabled),
    SCENE_SETTING ("bloomstrength", Number, true, camera.bloom.strength),
    SCENE_SETTING ("bloomthreshold", Number, true, camera.bloom.threshold),
    SCENE_SETTING ("bloomtint", Color, true, camera.bloom.tint),
    SCENE_SETTING ("bloomhdrstrength", Number, true, camera.bloom.hdrStrength),
    SCENE_SETTING ("bloomhdrthreshold", Number, true, camera.bloom.hdrThreshold),
    SCENE_SETTING ("bloomhdrfeather", Number, true, camera.bloom.hdrFeather),
    SCENE_SETTING ("bloomhdrscatter", Number, true, camera.bloom.hdrScatter),
    SCENE_SETTING ("bloomhdriterations", Number, true, camera.bloom.hdrIterations),
    SCENE_SETTING ("clearenabled", Boolean, true, colors.clearEnabled),
    SCENE_SETTING ("clearcolor", Color, true, colors.clear),
    SCENE_SETTING ("ambientcolor", Color, true, colors.ambient),
    SCENE_SETTING ("skylightcolor", Color, true, colors.skylight),
    SCENE_SETTING ("fov", Number, true, camera.projection.fov),
    SCENE_SETTING ("nearz", Number, true, camera.projection.nearz),
    SCENE_SETTING ("farz", Number, true, camera.projection.farz),
    SCENE_SETTING ("zoom", Number, false, camera.projection.zoom),
    SCENE_SETTING ("camerafade", Boolean, true, camera.fade),
    SCENE_SETTING ("camerashake", Boolean, true, camera.shake.enabled),
    SCENE_SETTING ("camerashakespeed", Number, true, camera.shake.speed),
    SCENE_SETTING ("camerashakeamplitude", Number, true, camera.shake.amplitude),
    SCENE_SETTING ("camerashakeroughness", Number, true, camera.shake.roughness),
    SCENE_SETTING ("cameraparallax", Boolean, true, camera.parallax.enabled),
    SCENE_SETTING ("cameraparallaxamount", Number, true, camera.parallax.amount),
    SCENE_SETTING ("cameraparallaxdelay", Number, true, camera.parallax.delay),
    SCENE_SETTING ("cameraparallaxmouseinfluence", Number, true, camera.parallax.mouseInfluence),
};

#undef SCENE_SETTING

JSValue scene_get_setting (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int index) {
    const auto* container = get_opaque (this_val);
    const auto& setting = SETTINGS[index];
    return container->getEngine ().dynamicToJs (*setting.get (container->getScene ().getScene ()).value, setting.kind);
}

JSValue scene_set_setting (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int index) {
    const auto* container = get_opaque (this_val);
    const auto& setting = SETTINGS[index];

    if (argc > 0) {
	container->getEngine ().jsToDynamic (
	    argv[0], *setting.get (container->getScene ().getScene ()).value, setting.kind
	);
    }

    return JS_UNDEFINED;
}

JSValue layer_or_null (const SceneObject& container, const WallpaperEngine::Render::CObject* object) {
    // TODO: REMOVE THIS CONST_CAST?
    return object != nullptr && !container.getScene ().isDestroyed (object->getId ()) && object->is<ScriptableObject> ()
	? container.getEngine ().getAdapters ().object->instantiate (
	      const_cast<ScriptableObject&> (*object->as<ScriptableObject> ())
	  )
	: JS_NULL;
}
}

std::span<const SceneObject::Setting> SceneObject::getSettings () { return SETTINGS; }

ScriptableObject* SceneObject::findLayer (JSValueConst layer) const {
    JSContext* ctx = this->m_engine.getContext ();
    const auto& objects = this->m_scene.getObjectsByRenderOrder ();

    if (JS_IsNumber (layer)) {
	int index = -1;
	JS_ToInt32 (ctx, &index, layer);
	return index >= 0 && static_cast<size_t> (index) < objects.size () && objects[index]->is<ScriptableObject> ()
	    ? objects[index]->as<ScriptableObject> ()
	    : nullptr;
    }
    if (!JS_IsString (layer)) {
	return WallpaperEngine::Scripting::Adapters::ScriptableObjectAdapter::extract (layer);
    }

    const char* name = JS_ToCString (ctx, layer);
    ScopeGuard guard ([=] { JS_FreeCString (ctx, name); });

    for (auto* object : objects) {
	if (name != nullptr && !this->m_scene.isDestroyed (object->getId ()) && object->is<ScriptableObject> ()
	    && object->as<ScriptableObject> ()->getName () == name) {
	    return object->as<ScriptableObject> ();
	}
    }

    return nullptr;
}
JSValue get_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* container = get_opaque (this_val);
    return argc > 0 ? layer_or_null (*container, container->findLayer (argv[0])) : JS_NULL;
}

// it stays until all scripts of this frame have run
JSValue scene_destroy_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* container = get_opaque (this_val);
    const auto* layer = argc > 0 ? container->findLayer (argv[0]) : nullptr;
    return JS_NewBool (ctx, layer != nullptr && container->getMutableScene ().destroyObject (layer->getId ()));
}

// measured in the real program: ids are text, there's nothing for numbers
JSValue scene_get_layer_by_id (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    int id = 0;

    if (argc < 1 || !JS_IsString (argv[0]) || JS_ToInt32 (ctx, &id, argv[0]) < 0) {
	return JS_NULL;
    }

    const auto* container = get_opaque (this_val);
    return layer_or_null (*container, container->getScene ().getObject (id));
}

JSValue to_js (JSContext* ctx, const WallpaperEngine::Data::JSON::JSON& value) {
    const std::string text = value.dump ();
    return JS_ParseJSON (ctx, text.c_str (), text.size (), "<layer>");
}

JSValue scene_get_initial_layer_config (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* container = get_opaque (this_val);
    const auto* layer = argc > 0 ? container->findLayer (argv[0]) : nullptr;

    if (layer == nullptr) {
	return JS_NULL;
    }

    try {
	return to_js (ctx, container->getScene ().getDefinition (layer->getId ()));
    } catch (const std::exception& e) {
	return JS_ThrowInternalError (ctx, "Cannot read the scene: %s", e.what ());
    }
}

// thisScene.enumerateLayers(): every layer in the scene, in render order, as the same ILayer
// proxies getLayer()/getLayerByID() return.
JSValue scene_enumerate_layers (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    JSValue array = JS_NewArray (ctx);
    uint32_t index = 0;

    for (auto object : container->getScene ().getObjectsByRenderOrder ()) {
	if (!object->is<ScriptableObject> ()) {
	    continue;
	}

	JSValue layer
	    = container->getEngine ().getAdapters ().object->instantiate (*object->as<ScriptableObject> ());

	JS_SetPropertyUint32 (ctx, array, index++, layer);
    }

    return array;
}

// thisScene.getLayerCount(): total number of layers currently in the scene, in the same
// collection enumerateLayers() iterates. Filtered to ScriptableObject-derived objects, same as
// enumerateLayers() — getObjectsByRenderOrder() also holds non-layer internal render objects
// that scripts can never see via ILayer. CSound audio objects *are*
// ScriptableObject-derived (ISoundLayer surface) and so are correctly included here.
JSValue scene_get_layer_count (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);
    uint32_t count = 0;

    for (auto object : container->getScene ().getObjectsByRenderOrder ()) {
	if (object->is<ScriptableObject> ()) {
	    count++;
	}
    }

    return JS_NewUint32 (ctx, count);
}

/** The scene file has vectors as text, scripts can give them as objects */
void flatten_vectors (WallpaperEngine::Data::JSON::JSON& definition) {
    for (auto& [name, value] : definition.items ()) {
	if (!value.is_object () || !value.contains ("x") || !value.contains ("y")) {
	    continue;
	}

	std::string text;
	for (const char* component : { "x", "y", "z", "w" }) {
	    if (const auto it = value.find (component); it != value.end () && it->is_number ()) {
		text += (text.empty () ? "" : " ") + std::to_string (it->get<double> ());
	    }
	}
	value = text;
    }
}

JSValue scene_create_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    WallpaperEngine::Data::JSON::JSON definition = WallpaperEngine::Data::JSON::JSON::object ();

    if (argc < 1 || (!JS_IsString (argv[0]) && !JS_IsObject (argv[0]))) {
	return JS_ThrowTypeError (ctx, "createLayer() needs the path of a file or an object");
    }

    if (JS_IsString (argv[0])) {
	const char* path = JS_ToCString (ctx, argv[0]);
	definition[std::string_view (path).starts_with ("particles/") ? "particle" : "image"] = path;
	JS_FreeCString (ctx, path);
    } else {
	const JSValue json = JS_JSONStringify (ctx, argv[0], JS_UNDEFINED, JS_UNDEFINED);
	if (JS_IsException (json)) {
	    return json;
	}
	const char* text = JS_ToCString (ctx, json);
	definition = WallpaperEngine::Data::JSON::JSON::parse (text, nullptr, false);
	JS_FreeCString (ctx, text);
	JS_FreeValue (ctx, json);
	if (!definition.is_object ()) {
	    return JS_ThrowTypeError (ctx, "createLayer() needs an object with settings");
	}
	flatten_vectors (definition);
    }

    const auto* container = get_opaque (this_val);
    return layer_or_null (*container, container->getMutableScene ().createLayer (std::move (definition)));
}

JSValue scene_get_camera_transforms (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);
    const auto& view = container->getScene ().getCamera ().getSceneView ();
    const JSValue result = JS_NewObject (ctx);

    const auto vector = [&] (const char* name, const glm::vec3& value) {
	DynamicValue copy (value);
	JS_SetPropertyStr (ctx, result, name, container->getEngine ().getAdapters ().vec3->instantiate (copy));
    };
    vector ("eye", view.eye);
    vector ("center", view.center);
    vector ("up", view.up);
    JS_SetPropertyStr (ctx, result, "zoom", JS_NewFloat64 (ctx, view.zoom));

    return result;
}

JSValue scene_set_camera_transforms (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    if (argc < 1 || !JS_IsObject (argv[0])) {
	return JS_NewBool (ctx, false);
    }

    auto& camera = get_opaque (this_val)->getScene ().getCamera ();
    auto view = camera.getSceneView ();

    // whatever is left out or isn't a number stays as it is
    const auto number = [ctx] (JSValueConst object, const char* name, float& target) {
	const JSValue value = JS_GetPropertyStr (ctx, object, name);
	double result = 0.0;
	if (JS_IsNumber (value) && JS_ToFloat64 (ctx, &result, value) == 0 && std::isfinite (result)) {
	    target = static_cast<float> (result);
	}
	JS_FreeValue (ctx, value);
    };
    const auto vector = [&] (const char* name, glm::vec3& target) {
	const JSValue value = JS_GetPropertyStr (ctx, argv[0], name);
	if (JS_IsObject (value)) {
	    number (value, "x", target.x);
	    number (value, "y", target.y);
	    number (value, "z", target.z);
	}
	JS_FreeValue (ctx, value);
    };
    vector ("eye", view.eye);
    vector ("center", view.center);
    vector ("up", view.up);
    number (argv[0], "zoom", view.zoom);

    // there is no direction to look in otherwise
    if (glm::length (glm::cross (view.center - view.eye, view.up)) > 0.0f) {
	camera.setSceneView (view);
    }

    return JS_NewBool (ctx, true);
}

JSValue scene_get_layer_index (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* container = get_opaque (this_val);
    const auto* layer = argc > 0 ? container->findLayer (argv[0]) : nullptr;
    return JS_NewInt32 (ctx, layer != nullptr ? container->getScene ().getRenderOrderIndex (*layer) : -1);
}

JSValue scene_sort_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* container = get_opaque (this_val);
    auto* layer = argc > 1 ? container->findLayer (argv[0]) : nullptr;
    int index = 0;

    if (layer == nullptr || !JS_IsNumber (argv[1])) {
	return JS_FALSE;
    }

    JS_ToInt32 (ctx, &index, argv[1]);
    container->getMutableScene ().setRenderOrderIndex (*layer, index);
    return JS_TRUE;
}

// a timeline of any layer
JSValue scene_get_animation (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* container = get_opaque (this_val);

    if (argc < 1 || !JS_IsString (argv[0])) {
	return JS_NULL;
    }

    const char* name = JS_ToCString (ctx, argv[0]);
    auto* timeline = container->getMutableScene ().findTimeline (std::string (name != nullptr ? name : ""));
    JS_FreeCString (ctx, name);

    if (timeline == nullptr) {
	return JS_NULL;
    }

    const JSValue layer = layer_or_null (*container, timeline->object);
    const JSValue result = JS_IsNull (layer)
	? JS_NULL
	: WallpaperEngine::Scripting::Adapters::give_timeline (ctx, layer, *timeline);
    JS_FreeValue (ctx, layer);
    return result;
}

SceneObject::SceneObject (ScriptEngine& engine, Render::Wallpapers::CScene& scene) :
    m_scene (scene), m_engine (engine), m_classId (0) {
    this->m_definition = { .class_name = "IScene" };
    JS_NewClassID (this->m_engine.getRuntime (), &this->m_classId);
    JS_NewClass (this->m_engine.getRuntime (), this->m_classId, &this->m_definition);
    this->m_instance = JS_NewObjectClass (this->m_engine.getContext (), this->m_classId);

    JS_DupValue (this->m_engine.getContext (), this->m_instance);

    // set properties
    JS_SetOpaque (this->m_instance, this);
    JSContext* ctx = this->m_engine.getContext ();

    for (int i = 0; i < static_cast<int> (std::size (SETTINGS)); i++) {
	if (!SETTINGS[i].exposed) {
	    continue;
	}
	const JSAtom name = JS_NewAtom (ctx, SETTINGS[i].name);
	JS_DefinePropertyGetSet (
	    ctx, this->m_instance, name,
	    JS_NewCFunctionMagic (ctx, scene_get_setting, "get", 0, JS_CFUNC_generic_magic, i),
	    JS_NewCFunctionMagic (ctx, scene_set_setting, "set", 1, JS_CFUNC_generic_magic, i), JS_PROP_ENUMERABLE
	);
	JS_FreeAtom (ctx, name);
    }

    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "getLayer",
	JS_NewCFunction (this->m_engine.getContext (), get_layer, "getLayer", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	ctx, this->m_instance, "getInitialLayerConfig",
	JS_NewCFunction (ctx, scene_get_initial_layer_config, "getInitialLayerConfig", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	ctx, this->m_instance, "getAnimation", JS_NewCFunction (ctx, scene_get_animation, "getAnimation", 1),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "getLayerByID",
	JS_NewCFunction (this->m_engine.getContext (), scene_get_layer_by_id, "getLayerByID", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "enumerateLayers",
	JS_NewCFunction (this->m_engine.getContext (), scene_enumerate_layers, "enumerateLayers", 0),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "getLayerCount",
	JS_NewCFunction (this->m_engine.getContext (), scene_get_layer_count, "getLayerCount", 0),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "createLayer",
	JS_NewCFunction (this->m_engine.getContext (), scene_create_layer, "createLayer", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "getCameraTransforms",
	JS_NewCFunction (this->m_engine.getContext (), scene_get_camera_transforms, "getCameraTransforms", 0),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "setCameraTransforms",
	JS_NewCFunction (this->m_engine.getContext (), scene_set_camera_transforms, "setCameraTransforms", 1),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "getLayerIndex",
	JS_NewCFunction (this->m_engine.getContext (), scene_get_layer_index, "getLayerIndex", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "sortLayer",
	JS_NewCFunction (this->m_engine.getContext (), scene_sort_layer, "sortLayer", 2), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "destroyLayer",
	JS_NewCFunction (this->m_engine.getContext (), scene_destroy_layer, "destroyLayer", 1), JS_PROP_ENUMERABLE
    );
}

SceneObject::~SceneObject () { JS_FreeValue (this->m_engine.getContext (), this->m_instance); }