#include "ScriptPropertiesObject.h"

#include "Adapters/ScriptableObjectAdapter.h"
#include "EngineObject.h"
#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Builders/VectorBuilder.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <ranges>
#include <set>
#include <sstream>

using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Builders;

static uint32_t ScriptPropertiesObjectInstanceId = 0;
std::map<uint32_t, ScriptPropertiesObject&> scriptPropertiesObjectInstances;

// Identifies which .addXxx() method was used to register a property, since they all share the
// same dispatch function — only the value's shape (and whether it needs color-string parsing)
// differs.
enum class ScriptPropertyType { Slider, Checkbox, Text, Combo, Color, File };

struct OpaqueScriptPropertiesInstance {
    ScriptPropertiesObject& object;
    DynamicValue& value;
    // Default values from .addXxx({..., value: ...}) calls, used when the wallpaper's JSON does
    // not carry a "scriptproperties" override for a given name.
    std::map<std::string, JSValue> defaults;
};

struct OpaqueScriptProperties {
    ScriptPropertiesObject& object;
    std::map<std::string, JSValue> defaults;
};

/** One option, which is always what the wallpaper has at the moment. data: the options, and the name of this one */
JSValue scriptproperties_property_get (JSContext* ctx, JSValueConst, int, JSValueConst*, int, JSValueConst* data) {
    JSClassID classId = 0;

    auto* container = static_cast<OpaqueScriptPropertiesInstance*> (JS_GetAnyOpaque (data[0], &classId));

    const char* name = JS_ToCString (ctx, data[1]);

    if (name == nullptr) {
	return JS_EXCEPTION;
    }

    ScopeGuard guard ([=] { JS_FreeCString (ctx, name); });

    try {
	auto& properties = container->value.getProperties ();
	const auto it = properties.find (name);

	const auto defaultIt = container->defaults.find (name);

	if (it != properties.end ()) {
	    // text options stay text, even if they look like a number or a vector
	    const auto& text = it->second->value->getSourceText ();
	    if (text.has_value () && it->second->property == nullptr && defaultIt != container->defaults.end ()
		&& JS_IsString (defaultIt->second)) {
		return JS_NewString (ctx, text->c_str ());
	    }

	    // measured: a color is one whatever the option of the user is, and only a text for everything else
	    const auto& value = *it->second->value;
	    const auto type = value.getType ();
	    const bool isColor = defaultIt != container->defaults.end () && JS_IsObject (defaultIt->second);
	    if (isColor && type != DynamicValue::UnderlyingType::Vec3) {
		return container->object.getEngine ().dynamicToJs (DynamicValue (value.getVec3 ()));
	    }
	    if (const auto& color = value.getVec3 (); !isColor && it->second->property != nullptr
		&& defaultIt != container->defaults.end ()
		&& (type == DynamicValue::UnderlyingType::Vec3 || type == DynamicValue::UnderlyingType::Vec4)) {
		std::ostringstream text;
		text << color.x << ' ' << color.y << ' ' << color.z;
		return JS_NewString (ctx, text.str ().c_str ());
	    }

	    return container->object.getEngine ().dynamicToJs (value);
	}

	// No JSON-provided override for this name — fall back to the default given to
	// .addSlider()/.addCheckbox()/etc. when the script declared the property.
	if (defaultIt != container->defaults.end ()) {
	    return JS_DupValue (ctx, defaultIt->second);
	}

	return JS_UNDEFINED;
    } catch (const std::exception& e) {
	return JS_ThrowInternalError (ctx, "%s", e.what ());
    }
}

/** Measured in the real program: scripts can put anything there, which only they see */
JSValue scriptproperties_property_set (
    JSContext* ctx, JSValueConst self, int argc, JSValueConst* argv, int, JSValueConst* data
) {
    if (argc > 0 && JS_IsObject (self)) {
	const JSAtom atom = JS_ValueToAtom (ctx, data[1]);
	JS_DefinePropertyValue (ctx, self, atom, JS_DupValue (ctx, argv[0]), JS_PROP_C_W_E);
	JS_FreeAtom (ctx, atom);
    }
    return JS_UNDEFINED;
}

// Builds a JS Vec3 instance from a "r g b" WE color string, matching what scripts expect to read
// off a color scriptProperty (see WEColor's own Vec3-returning conversions for the same pattern).
JSValue scriptproperties_parse_color_default (JSContext* ctx, ScriptEngine& engine, const std::string& str) {
    const glm::vec3 color = VectorBuilder::parse<glm::vec3> (str);
    JSValue value = engine.getAdapters ().vec3->instantiate ();

    JS_SetPropertyStr (ctx, value, "x", JS_NewFloat64 (ctx, color.x));
    JS_SetPropertyStr (ctx, value, "y", JS_NewFloat64 (ctx, color.y));
    JS_SetPropertyStr (ctx, value, "z", JS_NewFloat64 (ctx, color.z));

    return value;
}

JSValue scriptpropertiescreator_add (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    if (argc >= 1 && JS_VALUE_GET_TAG (argv[0]) == JS_TAG_OBJECT) {
	JSClassID classId = 0;
	auto* container = static_cast<OpaqueScriptProperties*> (JS_GetAnyOpaque (this_val, &classId));

	if (container != nullptr) {
	    JSValue nameVal = JS_GetPropertyStr (ctx, argv[0], "name");
	    const char* name = JS_ToCString (ctx, nameVal);

	    if (name != nullptr) {
		JSValue defaultValue = JS_GetPropertyStr (ctx, argv[0], "value");

		if (static_cast<ScriptPropertyType> (magic) == ScriptPropertyType::Color
		    && JS_IsString (defaultValue)) {
		    const char* colorStr = JS_ToCString (ctx, defaultValue);

		    if (colorStr != nullptr) {
			container->defaults[name]
			    = scriptproperties_parse_color_default (ctx, container->object.getEngine (), colorStr);
			JS_FreeCString (ctx, colorStr);
		    }

		    JS_FreeValue (ctx, defaultValue);
		} else {
		    container->defaults[name] = defaultValue;
		}

		JS_FreeCString (ctx, name);
	    }

	    JS_FreeValue (ctx, nameVal);
	}
    }

    // this_val is a borrowed reference (JSValueConst) — the caller takes ownership of whatever we
    // return, so it must be dup'd before returning it, or the object's refcount goes stale and it
    // gets collected/detached partway through a chained .addSlider(...).addCheckbox(...) call.
    return JS_DupValue (ctx, this_val);
}

JSValue scriptpropertiescreator_finish (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    JSClassID classId = 0;
    const auto container = static_cast<OpaqueScriptProperties*> (JS_GetAnyOpaque (this_val, &classId));

    // get all the properties and set the right values
    const auto* module = container->object.getEngine ().getRunningModule ();

    if (module == nullptr) {
	return JS_UNDEFINED;
    }

    std::map<std::string, JSValue> defaults;

    for (const auto& [name, value] : container->defaults) {
	defaults[name] = JS_DupValue (ctx, value);
    }

    // create a new object based off the properties in the dynamic value and call it a day
    std::set<std::string> names;
    for (const auto& name : defaults | std::views::keys) {
	names.insert (name);
    }
    for (const auto& name : module->value.getProperties () | std::views::keys) {
	names.insert (name);
    }

    const JSValue instance = JS_NewObjectClass (ctx, container->object.getPropertiesClassId ());
    JS_SetOpaque (
	instance,
	new OpaqueScriptPropertiesInstance {
	    .object = container->object,
	    .value = container->object.getEngine ().getRunningModule ()->value,
	    .defaults = std::move (defaults),
	}
    );

    const JSValue result = JS_NewObject (ctx);
    for (const auto& name : names) {
	const JSAtom atom = JS_NewAtom (ctx, name.c_str ());
	JSValue data[] = { instance, JS_NewString (ctx, name.c_str ()) };
	JS_DefinePropertyGetSet (
	    ctx, result, atom, JS_NewCFunctionData (ctx, scriptproperties_property_get, 0, 0, 2, data),
	    JS_NewCFunctionData (ctx, scriptproperties_property_set, 1, 0, 2, data),
	    JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE
	);
	JS_FreeValue (ctx, data[1]);
	JS_FreeAtom (ctx, atom);
    }
    JS_FreeValue (ctx, instance);

    return result;
}

void scriptpropertiescreator_finalizer (JSRuntime* rt, JSValueConst val) {
    JSClassID classId = 0;
    auto* container = static_cast<OpaqueScriptProperties*> (JS_GetAnyOpaque (val, &classId));

    if (container == nullptr) {
	return;
    }

    for (const auto& [name, value] : container->defaults) {
	JS_FreeValueRT (rt, value);
    }

    delete container;
}

void scriptproperties_finalizer (JSRuntime* rt, JSValueConst val) {
    JSClassID classId = 0;
    auto* container = static_cast<OpaqueScriptPropertiesInstance*> (JS_GetAnyOpaque (val, &classId));

    if (container == nullptr) {
	return;
    }

    for (const auto& [name, value] : container->defaults) {
	JS_FreeValueRT (rt, value);
    }

    delete container;
}

JSValue
scriptpropertiescreator_create (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    const auto instance = scriptPropertiesObjectInstances.find (magic);

    if (instance == scriptPropertiesObjectInstances.end ()) {
	return JS_UNDEFINED;
    }

    JSValue creator = JS_NewObjectClass (ctx, instance->second.getCreatorClassId ());

    // setup the current script properties creator
    JS_SetOpaque (creator, new OpaqueScriptProperties { .object = instance->second, .defaults = {} });

    return creator;
}

ScriptPropertiesObject::ScriptPropertiesObject (ScriptEngine& engine, Render::Wallpapers::CScene& scene) :
    m_scene (scene), m_engine (engine), m_instanceId (++ScriptPropertiesObjectInstanceId), m_creatorClassId (0),
    m_propertiesClassId (0) {
    scriptPropertiesObjectInstances.emplace (this->m_instanceId, *this);

    this->m_creatorDefinition = {
	.class_name = "IScriptPropertiesCreator",
	.finalizer = scriptpropertiescreator_finalizer,
    };
    JS_NewClassID (this->m_engine.getRuntime (), &this->m_creatorClassId);
    JS_NewClass (this->m_engine.getRuntime (), this->m_creatorClassId, &this->m_creatorDefinition);
    this->m_creatorPrototype = JS_NewObject (this->m_engine.getContext ());

    this->m_propertiesDefinition = {
	.class_name = "IScriptProperties",
	.finalizer = scriptproperties_finalizer,
    };
    JS_NewClassID (this->m_engine.getRuntime (), &this->m_propertiesClassId);
    JS_NewClass (this->m_engine.getRuntime (), this->m_propertiesClassId, &this->m_propertiesDefinition);
    this->m_propertiesPrototype = JS_NewObject (this->m_engine.getContext ());

    JS_DupValue (this->m_engine.getContext (), this->m_propertiesPrototype);
    JS_DupValue (this->m_engine.getContext (), this->m_creatorPrototype);

    // set properties
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addSlider",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addSlider", 1, JS_CFUNC_generic_magic,
	    static_cast<int> (ScriptPropertyType::Slider)
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addCheckbox",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addCheckbox", 1, JS_CFUNC_generic_magic,
	    static_cast<int> (ScriptPropertyType::Checkbox)
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addText",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addText", 1, JS_CFUNC_generic_magic,
	    static_cast<int> (ScriptPropertyType::Text)
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addCombo",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addCombo", 1, JS_CFUNC_generic_magic,
	    static_cast<int> (ScriptPropertyType::Combo)
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addColor",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addColor", 1, JS_CFUNC_generic_magic,
	    static_cast<int> (ScriptPropertyType::Color)
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addFile",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addFile", 1, JS_CFUNC_generic_magic,
	    static_cast<int> (ScriptPropertyType::File)
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "finish",
	JS_NewCFunction (this->m_engine.getContext (), scriptpropertiescreator_finish, "finish", 0), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_engine.getGlobalThis (), "createScriptProperties",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_create, "createScriptProperties", 0,
	    JS_CFUNC_generic_magic, m_instanceId
	),
	JS_PROP_ENUMERABLE
    );

    JS_SetClassProto (this->m_engine.getContext (), this->m_propertiesClassId, this->m_propertiesPrototype);
    JS_SetClassProto (this->m_engine.getContext (), this->m_creatorClassId, this->m_creatorPrototype);
}

ScriptPropertiesObject::~ScriptPropertiesObject () {
    JS_FreeValue (this->m_engine.getContext (), this->m_creatorPrototype);
    JS_FreeValue (this->m_engine.getContext (), this->m_propertiesPrototype);
}
