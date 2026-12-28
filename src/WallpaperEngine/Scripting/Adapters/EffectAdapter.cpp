#include "EffectAdapter.h"

#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

#include "PlaybackAdapter.h"
#include "ScriptableObjectAdapter.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Scripting;
using WallpaperEngine::Scripting::Adapters::ScriptableObjectAdapter;

namespace {
// Everything handed to scripts remembers its layer and where to look in there, instead of a pointer: scripts can keep
// an effect for longer than its layer exists.
enum Bound { BoundLayer, BoundEffect, BoundMaterial, BoundName };

const std::vector<ImageEffectUniquePtr>* effectsOf (JSValueConst layer) {
    const auto* object = ScriptableObjectAdapter::extract (layer);
    if (object == nullptr) {
	return nullptr;
    }
    if (object->is<WallpaperEngine::Render::Objects::CText> ()) {
	const auto& image = object->as<WallpaperEngine::Render::Objects::CText> ()->getText ().image;
	return image != nullptr ? &image->effects : nullptr;
    }
    return object->is<WallpaperEngine::Render::Objects::CImage> ()
	? &object->as<WallpaperEngine::Render::Objects::CImage> ()->getImage ().effects
	: nullptr;
}

const ImageEffect* boundEffect (JSValueConst* bound) {
    const auto* effects = effectsOf (bound[BoundLayer]);
    const auto index = static_cast<size_t> (JS_VALUE_GET_INT (bound[BoundEffect]));
    return effects != nullptr && index < effects->size () ? effects->at (index).get () : nullptr;
}

/** The setting with this name in one of the effect's materials, nullptr if the wallpaper doesn't set it */
DynamicValue* findConstant (const ImageEffect& effect, const size_t material, const std::string& name) {
    if (material >= effect.passOverrides.size ()) {
	return nullptr;
    }
    const auto& constants = effect.passOverrides[material]->constants;
    const auto it = constants.find (name);
    return it != constants.end () ? it->second->value.get () : nullptr;
}

DynamicValue* boundConstant (JSContext* ctx, JSValueConst* bound) {
    const auto* effect = boundEffect (bound);
    const char* name = JS_ToCString (ctx, bound[BoundName]);
    DynamicValue* result = effect != nullptr && name != nullptr
	? findConstant (*effect, static_cast<size_t> (JS_VALUE_GET_INT (bound[BoundMaterial])), name)
	: nullptr;
    JS_FreeCString (ctx, name);
    return result;
}

const ScriptEngine& engineOf (JSValueConst* bound) {
    return ScriptableObjectAdapter::extract (bound[BoundLayer])->getScene ().getScriptEngine ();
}

JSValue assign (JSContext* ctx, JSValueConst* bound, DynamicValue* target, JSValueConst value) {
    // there is no target if the layer is gone
    if (target != nullptr) {
	engineOf (bound).jsToDynamic (value, *target);
    }
    return JS_UNDEFINED;
}

JSValue constant_get (JSContext* ctx, JSValueConst, int, JSValueConst*, int, JSValueConst* bound) {
    auto* value = boundConstant (ctx, bound);
    return value != nullptr ? engineOf (bound).dynamicToJs (*value) : JS_UNDEFINED;
}

JSValue constant_set (JSContext* ctx, JSValueConst, int, JSValueConst* argv, int, JSValueConst* bound) {
    return assign (ctx, bound, boundConstant (ctx, bound), argv[0]);
}

JSValue effect_get_visible (JSContext* ctx, JSValueConst, int, JSValueConst*, int, JSValueConst* bound) {
    const auto* effect = boundEffect (bound);
    return JS_NewBool (ctx, effect != nullptr && effect->visible->value->getBool ());
}

JSValue effect_set_visible (JSContext* ctx, JSValueConst, int, JSValueConst* argv, int, JSValueConst* bound) {
    const auto* effect = boundEffect (bound);
    return assign (ctx, bound, effect != nullptr ? effect->visible->value.get () : nullptr, argv[0]);
}

void accessor (
    JSContext* ctx, JSValueConst object, const char* name, JSCFunctionData* get, JSCFunctionData* set,
    std::initializer_list<JSValueConst> bound
) {
    const JSAtom atom = JS_NewAtom (ctx, name);
    const auto count = static_cast<int> (bound.size ());
    auto* data = const_cast<JSValueConst*> (bound.begin ());
    JS_DefinePropertyGetSet (
	ctx, object, atom, JS_NewCFunctionData (ctx, get, 0, 0, count, data),
	JS_NewCFunctionData (ctx, set, 1, 0, count, data), JS_PROP_ENUMERABLE
    );
    JS_FreeAtom (ctx, atom);
}

JSValue bound_get_animation (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int isMaterial, JSValueConst* bound) {
    return WallpaperEngine::Scripting::Adapters::find_timeline (
	ctx, bound[BoundLayer], argc, argv,
	{ .effect = JS_VALUE_GET_INT (bound[BoundEffect]),
	  .material = isMaterial != 0 ? JS_VALUE_GET_INT (bound[BoundMaterial]) : -1 }
    );
}

JSValue effect_get_material (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* bound) {
    const auto* effect = boundEffect (bound);
    int index = 0;
    if (effect == nullptr || (argc > 0 && !JS_IsUndefined (argv[0]) && !JS_IsNumber (argv[0]))) {
	return JS_NULL;
    }
    if (argc > 0 && JS_IsNumber (argv[0])) {
	JS_ToInt32 (ctx, &index, argv[0]);
    }
    if (index < 0 || static_cast<size_t> (index) >= effect->effect->passes.size ()) {
	return JS_NULL;
    }

    auto* object = ScriptableObjectAdapter::extract (bound[BoundLayer]);
    return JS_DupValue (
	ctx, object->getScene ().getScriptEngine ().getPart (
		 { .object = object, .effect = JS_VALUE_GET_INT (bound[BoundEffect]), .material = index }
	     )
    );
}

JSValue effect_get_material_count (JSContext* ctx, JSValueConst, int, JSValueConst*, int, JSValueConst* bound) {
    const auto* effect = boundEffect (bound);
    return JS_NewUint32 (ctx, effect != nullptr ? static_cast<uint32_t> (effect->effect->passes.size ()) : 0);
}

JSValue effect_set_material_property (
    JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* bound
) {
    const auto* effect = boundEffect (bound);
    const char* name = argc > 1 ? JS_ToCString (ctx, argv[0]) : nullptr;
    JSValue result = JS_UNDEFINED;

    for (size_t index = 0; effect != nullptr && name != nullptr && index < effect->passOverrides.size (); index++) {
	result = assign (ctx, bound, findConstant (*effect, index, name), argv[1]);
	if (JS_IsException (result)) {
	    break;
	}
    }
    JS_FreeCString (ctx, name);
    return result;
}
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_effect_count (JSContext* ctx, JSValueConst this_val, int, JSValueConst*) {
    const auto* effects = effectsOf (this_val);
    return JS_NewUint32 (ctx, effects != nullptr ? static_cast<uint32_t> (effects->size ()) : 0);
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_effect (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    const auto* effects = effectsOf (this_val);
    if (effects == nullptr || argc < 1) {
	return JS_NULL;
    }

    int index = -1;
    if (JS_IsNumber (argv[0])) {
	JS_ToInt32 (ctx, &index, argv[0]);
    } else if (const char* name = JS_ToCString (ctx, argv[0])) {
	for (size_t candidate = 0; index < 0 && candidate < effects->size (); candidate++) {
	    if (effects->at (candidate)->name == name) {
		index = static_cast<int> (candidate);
	    }
	}
	JS_FreeCString (ctx, name);
    }
    if (index < 0 || static_cast<size_t> (index) >= effects->size ()) {
	return JS_NULL;
    }

    auto* object = ScriptableObjectAdapter::extract (this_val);
    return JS_DupValue (ctx, object->getScene ().getScriptEngine ().getPart ({ .object = object, .effect = index }));
}

JSValue WallpaperEngine::Scripting::Adapters::create_effect (JSContext* ctx, JSValueConst layer, const int index) {
    const JSValue effect = JS_NewObject (ctx);
    JSValueConst bound[] = { layer, JS_NewInt32 (ctx, index) };
    const auto* data = boundEffect (bound);
    const auto method = [&] (const char* name, JSCFunctionData* function, const int length) {
	JS_SetPropertyStr (ctx, effect, name, JS_NewCFunctionData (ctx, function, length, 0, 2, bound));
    };

    JS_SetPropertyStr (ctx, effect, "name", JS_NewString (ctx, data != nullptr ? data->name.c_str () : ""));
    accessor (ctx, effect, "visible", effect_get_visible, effect_set_visible, { bound[0], bound[1] });
    method ("getMaterial", effect_get_material, 1);
    method ("getMaterialCount", effect_get_material_count, 0);
    method ("setMaterialProperty", effect_set_material_property, 2);
    method ("getAnimation", bound_get_animation, 1);
    return effect;
}

JSValue WallpaperEngine::Scripting::Adapters::create_material (
    JSContext* ctx, JSValueConst layer, const int effectIndex, const int index
) {
    const JSValue material = JS_NewObject (ctx);
    JSValueConst bound[] = { layer, JS_NewInt32 (ctx, effectIndex), JS_NewInt32 (ctx, index) };
    const auto* effect = boundEffect (bound);

    if (effect != nullptr && static_cast<size_t> (index) < effect->passOverrides.size ()) {
	for (const auto& [name, setting] : effect->passOverrides[index]->constants) {
	    const JSValue text = JS_NewString (ctx, name.c_str ());
	    accessor (
		ctx, material, name.c_str (), constant_get, constant_set, { bound[0], bound[1], bound[2], text }
	    );
	    JS_FreeValue (ctx, text);
	}
    }

    JS_SetPropertyStr (ctx, material, "getAnimation", JS_NewCFunctionData (ctx, bound_get_animation, 1, 1, 3, bound));
    return material;
}
