#include "ColorModule.h"

#include <algorithm>
#include <glm/common.hpp>

#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

using namespace WallpaperEngine::Scripting::Modules;
using WallpaperEngine::Data::Utils::ScopeGuard;

// measured: hues go around once from 0 to 1, and any number of times
glm::dvec3 ColorModule::toHsv (const glm::dvec3& rgb) {
    const double most = std::max ({ rgb.r, rgb.g, rgb.b });
    const double range = most - std::min ({ rgb.r, rgb.g, rgb.b });
    if (range <= 0.0) {
	return { 0.0, 0.0, most };
    }

    double sixth = 0.0;
    if (most == rgb.r) {
	sixth = (rgb.g - rgb.b) / range;
    } else if (most == rgb.g) {
	sixth = 2.0 + (rgb.b - rgb.r) / range;
    } else {
	sixth = 4.0 + (rgb.r - rgb.g) / range;
    }
    return { glm::fract (sixth / 6.0), range / most, most };
}

glm::dvec3 ColorModule::toRgb (const glm::dvec3& hsv) {
    // every color is strongest at its own hue, and gone two sixths away from it
    const glm::dvec3 away = glm::abs (glm::fract (hsv.x - glm::dvec3 (0.0, 1.0, 2.0) / 3.0 + 0.5) - 0.5) * 6.0;
    return hsv.z * (1.0 - hsv.y * glm::clamp (away - 1.0, 0.0, 1.0));
}

static uint32_t ColorModuleInstanceId = 0;
std::map<uint32_t, ColorModule&> colorModules;

JSValue wecolor_rgb2hsv (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "rgb2hsv() expects 1 argument");
    }

    if (JS_VALUE_GET_TAG (argv[0]) != JS_TAG_OBJECT) {
	return JS_ThrowTypeError (ctx, "rgb2hsv() expects an object with x, y, z properties");
    }

    JSValue x = JS_GetPropertyStr (ctx, argv[0], "x");
    JSValue y = JS_GetPropertyStr (ctx, argv[0], "y");
    JSValue z = JS_GetPropertyStr (ctx, argv[0], "z");

    ScopeGuard guard ([ctx, x, y, z] () {
	JS_FreeValue (ctx, x);
	JS_FreeValue (ctx, y);
	JS_FreeValue (ctx, z);
    });

    double xVal = 0.0f, yVal = 0.0f, zVal = 0.0f;

    JS_ToFloat64 (ctx, &xVal, x);
    JS_ToFloat64 (ctx, &yVal, y);
    JS_ToFloat64 (ctx, &zVal, z);

    const glm::dvec3 hsv = ColorModule::toHsv ({ xVal, yVal, zVal });

    const auto it = colorModules.find (magic);

    if (it == colorModules.end ()) {
	return JS_UNDEFINED;
    }

    JSValue value = it->second.getEngine ().getAdapters ().vec3->instantiate ();

    JS_SetPropertyStr (ctx, value, "x", JS_NewFloat64 (ctx, hsv.x));
    JS_SetPropertyStr (ctx, value, "y", JS_NewFloat64 (ctx, hsv.y));
    JS_SetPropertyStr (ctx, value, "z", JS_NewFloat64 (ctx, hsv.z));

    return value;
}

JSValue wecolor_hsv2rgb (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "hsv2rgb() expects 1 argument");
    }

    if (JS_VALUE_GET_TAG (argv[0]) != JS_TAG_OBJECT) {
	return JS_ThrowTypeError (ctx, "hsv2rgb() expects an object with x, y, z properties");
    }

    JSValue x = JS_GetPropertyStr (ctx, argv[0], "x");
    JSValue y = JS_GetPropertyStr (ctx, argv[0], "y");
    JSValue z = JS_GetPropertyStr (ctx, argv[0], "z");

    ScopeGuard guard ([ctx, x, y, z] () {
	JS_FreeValue (ctx, x);
	JS_FreeValue (ctx, y);
	JS_FreeValue (ctx, z);
    });

    double xVal = 0.0f, yVal = 0.0f, zVal = 0.0f;

    JS_ToFloat64 (ctx, &xVal, x);
    JS_ToFloat64 (ctx, &yVal, y);
    JS_ToFloat64 (ctx, &zVal, z);

    const glm::dvec3 rgb = ColorModule::toRgb ({ xVal, yVal, zVal });

    const auto it = colorModules.find (magic);

    if (it == colorModules.end ()) {
	return JS_UNDEFINED;
    }

    JSValue value = it->second.getEngine ().getAdapters ().vec3->instantiate ();

    JS_SetPropertyStr (ctx, value, "x", JS_NewFloat64 (ctx, rgb.x));
    JS_SetPropertyStr (ctx, value, "y", JS_NewFloat64 (ctx, rgb.y));
    JS_SetPropertyStr (ctx, value, "z", JS_NewFloat64 (ctx, rgb.z));

    return value;
}

JSValue wecolor_normalizecolor (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "normalizeColor() expects 1 argument");
    }

    if (JS_VALUE_GET_TAG (argv[0]) != JS_TAG_OBJECT) {
	return JS_ThrowTypeError (ctx, "normalizeColor() expects an object with x, y, z properties");
    }

    const auto it = colorModules.find (magic);

    if (it == colorModules.end ()) {
	return JS_UNDEFINED;
    }

    JSValue x = JS_GetPropertyStr (ctx, argv[0], "x");
    JSValue y = JS_GetPropertyStr (ctx, argv[0], "y");
    JSValue z = JS_GetPropertyStr (ctx, argv[0], "z");

    ScopeGuard guard ([ctx, x, y, z] () {
	JS_FreeValue (ctx, x);
	JS_FreeValue (ctx, y);
	JS_FreeValue (ctx, z);
    });

    if (!JS_IsNumber (x) || !JS_IsNumber (y) || !JS_IsNumber (z)) {
	return JS_ThrowTypeError (ctx, "normalizeColor() argument must have numeric x, y, z properties");
    }

    double xVal = 0.0f, yVal = 0.0f, zVal = 0.0f;

    JS_ToFloat64 (ctx, &xVal, x);
    JS_ToFloat64 (ctx, &yVal, y);
    JS_ToFloat64 (ctx, &zVal, z);

    JSValue value = it->second.getEngine ().getAdapters ().vec3->instantiate ();

    JS_SetPropertyStr (ctx, value, "x", JS_NewFloat64 (ctx, xVal / 255.0f));
    JS_SetPropertyStr (ctx, value, "y", JS_NewFloat64 (ctx, yVal / 255.0f));
    JS_SetPropertyStr (ctx, value, "z", JS_NewFloat64 (ctx, zVal / 255.0f));

    return value;
}

JSValue wecolor_expandcolor (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    if (argc != 1) {
	return JS_ThrowTypeError (ctx, "expandColor() expects 1 argument");
    }

    if (JS_VALUE_GET_TAG (argv[0]) != JS_TAG_OBJECT) {
	return JS_ThrowTypeError (ctx, "expandColor() expects an object with x, y, z properties");
    }

    const auto it = colorModules.find (magic);

    if (it == colorModules.end ()) {
	return JS_UNDEFINED;
    }

    JSValue x = JS_GetPropertyStr (ctx, argv[0], "x");
    JSValue y = JS_GetPropertyStr (ctx, argv[0], "y");
    JSValue z = JS_GetPropertyStr (ctx, argv[0], "z");

    ScopeGuard guard ([ctx, x, y, z] () {
	JS_FreeValue (ctx, x);
	JS_FreeValue (ctx, y);
	JS_FreeValue (ctx, z);
    });

    if (!JS_IsNumber (x) || !JS_IsNumber (y) || !JS_IsNumber (z)) {
	return JS_ThrowTypeError (ctx, "expandColor() argument must have numeric x, y, z properties");
    }

    double xVal = 0.0f, yVal = 0.0f, zVal = 0.0f;

    JS_ToFloat64 (ctx, &xVal, x);
    JS_ToFloat64 (ctx, &yVal, y);
    JS_ToFloat64 (ctx, &zVal, z);

    JSValue value = it->second.getEngine ().getAdapters ().vec3->instantiate ();

    JS_SetPropertyStr (ctx, value, "x", JS_NewFloat64 (ctx, xVal * 255.0f));
    JS_SetPropertyStr (ctx, value, "y", JS_NewFloat64 (ctx, yVal * 255.0f));
    JS_SetPropertyStr (ctx, value, "z", JS_NewFloat64 (ctx, zVal * 255.0f));

    return value;
}

// Called lazily by QuickJS the first time this module is evaluated (not at JS_NewCModule time),
// so this is where the actual export VALUES must be bound — JS_SetModuleExport() only succeeds
// once the corresponding JS_AddModuleExport() name declaration exists, and those are registered
// eagerly in the constructor below, immediately after JS_NewCModule().
int wecolor_init (JSContext* ctx, JSModuleDef* m) {
    for (const auto& [id, mod] : colorModules) {
	if (mod.getDefinition () != m) {
	    continue;
	}

	JS_SetModuleExport (
	    ctx, m, "rgb2hsv", JS_NewCFunctionMagic (ctx, wecolor_rgb2hsv, "rgb2hsv", 1, JS_CFUNC_generic_magic, id)
	);
	JS_SetModuleExport (
	    ctx, m, "hsv2rgb", JS_NewCFunctionMagic (ctx, wecolor_hsv2rgb, "hsv2rgb", 1, JS_CFUNC_generic_magic, id)
	);
	JS_SetModuleExport (
	    ctx, m, "normalizeColor",
	    JS_NewCFunctionMagic (ctx, wecolor_normalizecolor, "normalizeColor", 1, JS_CFUNC_generic_magic, id)
	);
	JS_SetModuleExport (
	    ctx, m, "expandColor",
	    JS_NewCFunctionMagic (ctx, wecolor_expandcolor, "expandColor", 1, JS_CFUNC_generic_magic, id)
	);

	break;
    }

    return 0;
}

ColorModule::ColorModule (ScriptEngine& engine) : ScriptModule (engine, "WEColor", wecolor_init) {
    this->m_instanceId = ++ColorModuleInstanceId;

    colorModules.emplace (this->m_instanceId, *this);

    // Declare the export names now, eagerly — QuickJS needs these known during module linking,
    // well before wecolor_init() is invoked lazily at evaluation time to bind the actual values.
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "rgb2hsv");
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "hsv2rgb");
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "normalizeColor");
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "expandColor");
}

ColorModule::~ColorModule () { colorModules.erase (this->m_instanceId); }
