#include "SceneObject.h"

#include "Adapters/ScriptableObjectAdapter.h"
#include "ScriptEngine.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <cmath>

using namespace WallpaperEngine::Scripting;

SceneObject* get_opaque (JSValueConst this_val) {
    JSClassID classId;
    return static_cast<SceneObject*> (JS_GetAnyOpaque (this_val, &classId));
}

JSValue get_bloom (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewBool (ctx, container->getScene ().getScene ().camera.bloom.enabled->value->getBool ());
}

JSValue get_bloomstrength (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewInt32 (ctx, container->getScene ().getScene ().camera.bloom.strength->value->getInt ());
}

JSValue get_bloomthreshold (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewInt32 (ctx, container->getScene ().getScene ().camera.bloom.threshold->value->getInt ());
}

JSValue get_clearenabled (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewBool (ctx, container->getScene ().getScene ().camera.bloom.enabled->value->getBool ());
}

JSValue get_clearcolor (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return container->getEngine ().getAdapters ().vec3->instantiate (
	*container->getScene ().getScene ().colors.clear->value
    );
}

JSValue get_ambientcolor (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return container->getEngine ().getAdapters ().vec3->instantiate (
	*container->getScene ().getScene ().colors.ambient->value
    );
}

JSValue get_skylightcolor (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return container->getEngine ().getAdapters ().vec3->instantiate (
	*container->getScene ().getScene ().colors.ambient->value
    );
}

JSValue get_fov (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.projection.fov->value->getFloat ());
}

JSValue get_nearz (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.projection.nearz->value->getFloat ());
}

JSValue get_farz (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.projection.farz->value->getFloat ());
}

JSValue get_camerafade (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewBool (ctx, container->getScene ().getScene ().camera.fade->value->getBool ());
}

JSValue get_camerashake (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewBool (ctx, container->getScene ().getScene ().camera.shake.enabled->value->getBool ());
}

JSValue get_camerashakespeed (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.shake.speed->value->getFloat ());
}

JSValue get_camerashakeamplitude (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.shake.amplitude->value->getFloat ());
}

JSValue get_camerashakeroughness (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.shake.roughness->value->getFloat ());
}

using ShakeSettings = decltype (SceneData::Camera::shake);

template <UserSettingUniquePtr ShakeSettings::* setting>
JSValue set_shake (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto& value = (get_opaque (this_val)->getScene ().getScene ().camera.shake.*setting)->value;

    if (argc < 1) {
	return JS_UNDEFINED;
    }
    if (JS_IsBool (argv[0])) {
	value->update (JS_ToBool (ctx, argv[0]) != 0, DynamicValue::UpdateSource::Script);
	return JS_UNDEFINED;
    }

    double number = 0.0;

    if (JS_ToFloat64 (ctx, &number, argv[0]) != 0) {
	return JS_EXCEPTION;
    }
    if (std::isfinite (number)) {
	value->update (static_cast<float> (number), DynamicValue::UpdateSource::Script);
    }

    return JS_UNDEFINED;
}

JSValue get_cameraparallax (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewBool (ctx, container->getScene ().getScene ().camera.parallax.enabled->value->getBool ());
}

JSValue get_cameraparallaxamount (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.parallax.amount->value->getFloat ());
}

JSValue get_cameraparallaxdelay (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.parallax.delay->value->getFloat ());
}

JSValue get_cameraparallaxmouseinfluence (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);

    return JS_NewFloat64 (ctx, container->getScene ().getScene ().camera.parallax.mouseInfluence->value->getFloat ());
}

JSValue get_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "getLayer() expects exactly one argument");
    }

    auto* container = get_opaque (this_val);

    JSValue layer = argv[0];

    if (JS_IsNumber (layer)) {
	int id = 0;

	JS_ToInt32 (ctx, &id, layer);

	auto* object = container->getScene ().getObject (id);

	if (object == nullptr) {
	    return JS_UNDEFINED;
	}

	if (!object->is<ScriptableObject> ()) {
	    return JS_UNDEFINED;
	}

	// TODO: REMOVE THIS CONST_CAST?
	return container->getEngine ().getAdapters ().object->instantiate (
	    const_cast<ScriptableObject&> (*object->as<ScriptableObject> ())
	);
    } else if (JS_IsString (layer)) {
	// find by name, this is harder
	const char* result = JS_ToCString (ctx, layer);

	if (result == nullptr) {
	    return JS_UNDEFINED;
	}

	ScopeGuard guard ([=] { JS_FreeCString (ctx, result); });

	for (auto object : container->getScene ().getObjectsByRenderOrder ()) {
	    if (object->getObject ().name != result) {
		continue;
	    }

	    if (!object->is<ScriptableObject> ()) {
		continue;
	    }

	    return container->getEngine ().getAdapters ().object->instantiate (*object->as<ScriptableObject> ());
	}

	// No layer with that name (yet, or ever) — match the numeric-id lookup above and WE's own
	// documented behavior: scripts commonly guard with `if (layer == null) return;`, so this
	// must resolve to undefined/null rather than throw a bare, unset JS_EXCEPTION (which
	// propagates as an untraceable "[uninitialized]" error and aborts the whole caller).
	return JS_UNDEFINED;
    }

    return JS_ThrowTypeError (ctx, "getLayer() argument must be a number or string");
}

// thisScene.destroyLayer(layer: String|Number|ILayer): Boolean. Real Wallpaper Engine's own
// removeLayer() is documented as deferred ("the layer will actually be removed in a deferred
// manner so consider this when expecting scripts to stop or destroy on that layer") — this
// matches that: resolves `layer` the same way getLayer() (number -> id, string -> name scan) and
// getLayerIndex()/sortLayer() (ILayer object -> ScriptableObjectAdapter::extract()) already do,
// combining both existing conventions rather than inventing a third, then marks the resolved id
// for destruction via CScene::destroyObject(). The object remains fully alive/functional for the
// rest of the current tick() — actual teardown happens once, right after tick() returns
// (CScene::processPendingDestructions()). Returns false if `layer` couldn't be resolved to a live
// object at all; true otherwise (including if it was already marked this same frame).
JSValue scene_destroy_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "destroyLayer() expects exactly one argument");
    }

    auto* container = get_opaque (this_val);
    JSValue layer = argv[0];
    int id = 0;
    bool resolved = false;

    if (JS_IsNumber (layer)) {
	resolved = JS_ToInt32 (ctx, &id, layer) == 0;
    } else if (JS_IsString (layer)) {
	const char* result = JS_ToCString (ctx, layer);

	if (result != nullptr) {
	    ScopeGuard guard ([=] { JS_FreeCString (ctx, result); });

	    for (auto* object : container->getScene ().getObjectsByRenderOrder ()) {
		if (object->getObject ().name != result) {
		    continue;
		}

		id = object->getId ();
		resolved = true;
		break;
	    }
	}
    } else {
	auto* scriptable = WallpaperEngine::Scripting::Adapters::ScriptableObjectAdapter::extract (layer);

	if (scriptable != nullptr) {
	    id = scriptable->getId ();
	    resolved = true;
	}
    }

    if (!resolved) {
	return JS_NewBool (ctx, false);
    }

    return JS_NewBool (ctx, container->getMutableScene ().destroyObject (id));
}

// thisScene.getLayerByID(id): same lookup as get_layer()'s numeric-id branch, but coerces its
// argument to a number regardless of how it arrives — generated "attachment" scripts call this
// with a template-substituted numeric-looking *string* (e.g. getLayerByID('123')), which would
// otherwise fall through to a by-name search for an object literally named "123".
JSValue scene_get_layer_by_id (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "getLayerByID() expects exactly one argument");
    }

    auto* container = get_opaque (this_val);

    int id = 0;

    if (JS_ToInt32 (ctx, &id, argv[0]) < 0) {
	return JS_UNDEFINED;
    }

    auto* object = container->getScene ().getObject (id);

    if (object == nullptr || !object->is<ScriptableObject> ()) {
	return JS_UNDEFINED;
    }

    return container->getEngine ().getAdapters ().object->instantiate (
	const_cast<ScriptableObject&> (*object->as<ScriptableObject> ())
    );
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
// (the bloom composite object) that scripts can never see via ILayer. CSound audio objects *are*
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

JSValue scene_create_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    if (argc < 1 || !JS_IsString (argv[0])) {
	return JS_ThrowTypeError (ctx, "createLayer() expects a string model path argument");
    }

    auto* container = get_opaque (this_val);
    const char* modelPath = JS_ToCString (ctx, argv[0]);

    if (modelPath == nullptr) {
	return JS_EXCEPTION;
    }

    ScopeGuard guard ([=] { JS_FreeCString (ctx, modelPath); });

    WallpaperEngine::Render::CObject* object = container->getMutableScene ().createLayer (modelPath);

    if (object == nullptr || !object->is<ScriptableObject> ()) {
	return JS_UNDEFINED;
    }

    return container->getEngine ().getAdapters ().object->instantiate (*object->as<ScriptableObject> ());
}

// layers can be given as themselves or by their name
ScriptableObject* resolve_layer (JSContext* ctx, const SceneObject& container, JSValueConst layer) {
    if (!JS_IsString (layer)) {
	return WallpaperEngine::Scripting::Adapters::ScriptableObjectAdapter::extract (layer);
    }

    const char* name = JS_ToCString (ctx, layer);
    ScopeGuard guard ([=] { JS_FreeCString (ctx, name); });

    for (auto* object : container.getScene ().getObjectsByRenderOrder ()) {
	if (name != nullptr && object->getObject ().name == name && object->is<ScriptableObject> ()) {
	    return object->as<ScriptableObject> ();
	}
    }

    return nullptr;
}

JSValue scene_get_camera_transforms (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* container = get_opaque (this_val);
    const auto& view = container->getScene ().getCamera ().getSceneView ();
    const JSValue result = JS_NewObject (ctx);

    const auto vector = [&] (const char* name, const glm::vec3& value) {
	DynamicValue copy (value);
	JS_SetPropertyStr (ctx, result, name, container->getEngine ().getAdapters ().vec3->instantiate (copy, true));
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
    if (argc < 1) {
	return JS_ThrowTypeError (ctx, "getLayerIndex() expects one argument");
    }

    auto* container = get_opaque (this_val);
    const auto* scriptable = resolve_layer (ctx, *container, argv[0]);

    if (scriptable == nullptr) {
	return JS_NewInt32 (ctx, -1);
    }

    return JS_NewInt32 (ctx, container->getScene ().getRenderOrderIndex (*scriptable));
}

JSValue scene_sort_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    if (argc < 2) {
	return JS_ThrowTypeError (ctx, "sortLayer() expects two arguments");
    }

    auto* container = get_opaque (this_val);
    auto* scriptable = resolve_layer (ctx, *container, argv[0]);

    if (scriptable == nullptr) {
	return JS_NewBool (ctx, false);
    }

    int index = 0;

    if (JS_ToInt32 (ctx, &index, argv[1]) < 0) {
	return JS_EXCEPTION;
    }

    container->getMutableScene ().setRenderOrderIndex (*scriptable, index);

    return JS_UNDEFINED;
}

JSValue scene_set_value (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    return JS_ThrowTypeError (ctx, "Cannot assign to read-only property");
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
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "bloom"),
	JS_NewCFunction (this->m_engine.getContext (), get_bloom, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "bloomstrength"),
	JS_NewCFunction (this->m_engine.getContext (), get_bloomstrength, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "bloomthreshold"),
	JS_NewCFunction (this->m_engine.getContext (), get_bloomthreshold, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "clearenabled"),
	JS_NewCFunction (this->m_engine.getContext (), get_clearenabled, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "clearcolor"),
	JS_NewCFunction (this->m_engine.getContext (), get_clearcolor, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "ambientcolor"),
	JS_NewCFunction (this->m_engine.getContext (), get_ambientcolor, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "skylightcolor"),
	JS_NewCFunction (this->m_engine.getContext (), get_skylightcolor, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "fov"),
	JS_NewCFunction (this->m_engine.getContext (), get_fov, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "nearz"),
	JS_NewCFunction (this->m_engine.getContext (), get_nearz, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "farz"),
	JS_NewCFunction (this->m_engine.getContext (), get_farz, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "camerafade"),
	JS_NewCFunction (this->m_engine.getContext (), get_camerafade, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "camerashake"),
	JS_NewCFunction (this->m_engine.getContext (), get_camerashake, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), set_shake<&ShakeSettings::enabled>, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "camerashakespeed"),
	JS_NewCFunction (this->m_engine.getContext (), get_camerashakespeed, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), set_shake<&ShakeSettings::speed>, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance,
	JS_NewAtom (this->m_engine.getContext (), "camerashakeamplitude"),
	JS_NewCFunction (this->m_engine.getContext (), get_camerashakeamplitude, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), set_shake<&ShakeSettings::amplitude>, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance,
	JS_NewAtom (this->m_engine.getContext (), "camerashakeroughness"),
	JS_NewCFunction (this->m_engine.getContext (), get_camerashakeroughness, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), set_shake<&ShakeSettings::roughness>, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance, JS_NewAtom (this->m_engine.getContext (), "cameraparallax"),
	JS_NewCFunction (this->m_engine.getContext (), get_cameraparallax, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance,
	JS_NewAtom (this->m_engine.getContext (), "cameraparallaxamount"),
	JS_NewCFunction (this->m_engine.getContext (), get_cameraparallaxamount, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance,
	JS_NewAtom (this->m_engine.getContext (), "cameraparallaxdelay"),
	JS_NewCFunction (this->m_engine.getContext (), get_cameraparallaxdelay, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyGetSet (
	this->m_engine.getContext (), this->m_instance,
	JS_NewAtom (this->m_engine.getContext (), "cameraparallaxmouseinfluence"),
	JS_NewCFunction (this->m_engine.getContext (), get_cameraparallaxmouseinfluence, "get", 0),
	JS_NewCFunction (this->m_engine.getContext (), scene_set_value, "set", 1), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_instance, "getLayer",
	JS_NewCFunction (this->m_engine.getContext (), get_layer, "getLayer", 1), JS_PROP_ENUMERABLE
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