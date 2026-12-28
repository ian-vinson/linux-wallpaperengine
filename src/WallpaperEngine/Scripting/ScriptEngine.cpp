#include "ScriptEngine.h"

#include "Adapters/Mat3Adapter.h"
#include "Adapters/Mat4Adapter.h"
#include "Adapters/ScriptableObjectAdapter.h"
#include "Modules/ColorModule.h"
#include "Modules/MathModule.h"
#include "Modules/VectorModule.h"
#include "Modules/ScriptModule.h"
#include "ScriptPropertiesObject.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/Builtins.generated.h"
#include "quickjs.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <future>
#include <optional>
#include <poll.h>
#include <ranges>
#include <signal.h>
#include <spawn.h>
#include <sstream>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace WallpaperEngine::Render::Objects {
class CSound;
}
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;

extern char** environ;
extern float g_Time;
extern float g_TimeLast;

void scriptengine_dump (JSContext* ctx, JSValueConst obj) {
    JSPropertyEnum* props;
    uint32_t len;

    if (JS_GetOwnPropertyNames (ctx, &props, &len, obj, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) {
	return;
    }

    for (uint32_t i = 0; i < len; ++i) {
	const char* name = JS_AtomToCString (ctx, props[i].atom);

	JSValue val = JS_GetProperty (ctx, obj, props[i].atom);

	const char* value_str = JS_ToCString (ctx, val);

	printf ("%s = %s\n", name, value_str ? value_str : "<non-string>");

	JS_FreeCString (ctx, value_str);
	JS_FreeValue (ctx, val);
	JS_FreeCString (ctx, name);
    }

    js_free (ctx, props);
}

JSModuleDef* scriptengine_module_loader (JSContext* ctx, const char* module, void* opaque) {
    const auto* scriptEngine = static_cast<ScriptEngine*> (opaque);

    const auto& modules = scriptEngine->getModules ();
    const auto it = modules.find (module);

    if (it == modules.end ()) {
	JS_ThrowReferenceError (ctx, "could not find module '%s'", module);
	return nullptr;
    }

    return it->second->getDefinition ();
}

JSValue ScriptEngine::dynamicToJs (DynamicValue& value) const {
    switch (value.getType ()) {
	case DynamicValue::Null:
	    return JS_NULL;
	case DynamicValue::String:
	    return JS_NewString (this->m_context, value.getString ().c_str ());
	case DynamicValue::Float:
	    return JS_NewFloat64 (this->m_context, value.getFloat ());
	case DynamicValue::Int:
	    return JS_NewInt32 (this->m_context, value.getInt ());
	case DynamicValue::Boolean:
	    return JS_NewBool (this->m_context, value.getBool ());
	case DynamicValue::Vec2:
	    return this->m_adapters.vec2->instantiate (value);
	case DynamicValue::Vec3:
	    return this->m_adapters.vec3->instantiate (value);
	case DynamicValue::Vec4:
	    return this->m_adapters.vec4->instantiate (value);
	default:
	    return JS_UNDEFINED;
    }
}

static void jsToDynamicValue (JSContext* ctx, JSValue val, DynamicValue& source) {
    if (JS_IsException (val)) {
	return;
    }

    // scalar types returned directly
    int tag = JS_VALUE_GET_TAG (val);

    // a script that returns nothing leaves its property as it is
    if (tag == JS_TAG_UNDEFINED || tag == JS_TAG_UNINITIALIZED || tag == JS_TAG_NULL) {
	return;
    }

    if (tag == JS_TAG_INT) {
	source.update (JS_VALUE_GET_INT (val), DynamicValue::UpdateSource::Script);
	return;
    }

    if (tag == JS_TAG_BOOL) {
	source.update (static_cast<bool> (JS_VALUE_GET_BOOL (val)), DynamicValue::UpdateSource::Script);
    }

    if (JS_TAG_IS_FLOAT64 (tag)) {
	source.update (static_cast<float> (JS_VALUE_GET_FLOAT64 (val)), DynamicValue::UpdateSource::Script);
	return;
    }

    if (tag == JS_TAG_STRING) {
	const char* str = JS_ToCString (ctx, val);
	source.update (str == nullptr ? "" : str, DynamicValue::UpdateSource::Script);
	JS_FreeCString (ctx, str);
	return;
    }

    // look into the object and extract x/y/z/w properties
    if (tag == JS_TAG_OBJECT) {
	JSValue x = JS_GetPropertyStr (ctx, val, "x");
	JSValue y = JS_GetPropertyStr (ctx, val, "y");
	JSValue z = JS_GetPropertyStr (ctx, val, "z");
	JSValue w = JS_GetPropertyStr (ctx, val, "w");
	ScopeGuard guard ([=] {
	    JS_FreeValue (ctx, x);
	    JS_FreeValue (ctx, y);
	    JS_FreeValue (ctx, z);
	    JS_FreeValue (ctx, w);
	});

	if (!JS_IsNumber (x) || !JS_IsNumber (y)) {
	    sLog.exception ("Vector's x and y components must be numbers");
	}

	double xVal = 0.0, yVal = 0.0, zVal = 0.0, wVal = 0.0;

	JS_ToFloat64 (ctx, &xVal, x);
	JS_ToFloat64 (ctx, &yVal, y);

	if (!JS_IsNumber (z)) {
	    source.update (glm::vec2 (xVal, yVal), DynamicValue::UpdateSource::Script);
	    return;
	}

	JS_ToFloat64 (ctx, &zVal, z);
	if (!JS_IsNumber (w)) {
	    source.update (glm::vec3 (xVal, yVal, zVal), DynamicValue::UpdateSource::Script);
	    return;
	}

	JS_ToFloat64 (ctx, &wVal, w);
	source.update (glm::vec4 (xVal, yVal, zVal, wVal), DynamicValue::UpdateSource::Script);
    }
}

void ScriptEngine::jsToDynamic (JSValue val, DynamicValue& dst) const {
    jsToDynamicValue (this->m_context, val, dst);
}

ScriptEngine::ScriptEngine (Wallpapers::CScene& scene, Media::MediaSource& mediaSource) :
    m_scene (scene), m_mediaSource (mediaSource) {
    this->m_unregisterMediaUpdateCallback
	= mediaSource.addMetadataListener ([this] (const Media::MediaSource::MediaInfo& info) {
	      this->notifyMediaUpdate (info);
	  });

    this->m_unregisterAlbumArtUpdateCallback
	= mediaSource.addAlbumArtListener ([this] (const Media::MediaSource::MediaInfo& info) {
	      // TODO: SEPARATE THESE INTO THEIR OWN UPDATES SO JS ONLY RECEIVES THE MEANINGFUL UPDATES
	      this->notifyMediaUpdate (info);
	  });

    this->m_runtime = JS_NewRuntime ();

    if (!this->m_runtime) {
	sLog.exception ("ScriptEngine: Failed to create JS runtime");
    }

    // debug leaks on termination
    JS_SetDumpFlags (this->m_runtime, JS_DUMP_LEAKS);

    this->m_context = JS_NewContext (this->m_runtime);

    if (!this->m_context) {
	JS_FreeRuntime (this->m_runtime);
	sLog.exception ("ScriptEngine: Failed to create JS context");
    }

    this->m_globalThis = JS_GetGlobalObject (this->m_context);

    this->m_adapters = {
	.vec4 = std::unique_ptr<Adapters::VectorAdapter<4>> (new Adapters::VectorAdapter<4> (*this)),
	.vec3 = std::unique_ptr<Adapters::VectorAdapter<3>> (new Adapters::VectorAdapter<3> (*this)),
	.vec2 = std::unique_ptr<Adapters::VectorAdapter<2>> (new Adapters::VectorAdapter<2> (*this)),
	.object
	= std::unique_ptr<Adapters::ScriptableObjectAdapter> (new Adapters::ScriptableObjectAdapter (*this, "ILayer")),
	// Mat4 must exist before Mat3 — Mat3::fromMat4() reads back through m_adapters.mat4.
	.mat4 = std::unique_ptr<Adapters::Mat4Adapter> (new Adapters::Mat4Adapter (*this)),
	.mat3 = std::unique_ptr<Adapters::Mat3Adapter> (new Adapters::Mat3Adapter (*this)),
    };

    this->m_engineObject = std::make_unique<EngineObject> (*this, scene);
    this->m_inputObject = std::make_unique<InputObject> (*this, scene);
    this->m_sceneObject = std::make_unique<SceneObject> (*this, scene);
    this->m_consoleObject = std::make_unique<ConsoleObject> (*this, scene);
    this->m_scriptPropertiesObject = std::make_unique<ScriptPropertiesObject> (*this, scene);
    this->m_localStorageObject = std::make_unique<LocalStorageObject> (*this, scene);

    auto wemath = std::make_unique<Modules::MathModule> (*this);
    auto wecolor = std::make_unique<Modules::ColorModule> (*this);
    auto wevector = std::make_unique<Modules::VectorModule> (*this);

    this->m_modules.emplace (wemath->getName (), std::move (wemath));
    this->m_modules.emplace (wecolor->getName (), std::move (wecolor));
    this->m_modules.emplace (wevector->getName (), std::move (wevector));

    JS_SetModuleLoaderFunc (this->m_runtime, nullptr, scriptengine_module_loader, this);
    // setup scene objects and other things
    this->installBuiltins ();
    // add engine to the global
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "engine", this->m_engineObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "input", this->m_inputObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "thisScene", this->m_sceneObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "console", this->m_consoleObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "shared", JS_NewObject (this->m_context), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "localStorage", this->m_localStorageObject->getInstance (),
	JS_PROP_ENUMERABLE
    );
}

ScriptEngine::~ScriptEngine () {
    this->m_unregisterMediaUpdateCallback ();
    this->m_unregisterAlbumArtUpdateCallback ();

    for (const auto& module : this->m_scriptModules | std::views::values) {
	JS_FreeValue (this->m_context, module.module);
    }

    JS_FreeValue (this->m_context, this->m_globalThis);

    // Release each vector/matrix adapter's own reference to its prototype object now, but do NOT
    // destroy the adapters themselves yet (see note below).
    this->m_adapters.vec4->releaseBeforeRuntimeShutdown ();
    this->m_adapters.vec3->releaseBeforeRuntimeShutdown ();
    this->m_adapters.vec2->releaseBeforeRuntimeShutdown ();
    this->m_adapters.mat4->releaseBeforeRuntimeShutdown ();
    this->m_adapters.mat3->releaseBeforeRuntimeShutdown ();

    // Note: m_adapters (vec2/vec3/vec4/object/mat4/mat3) is intentionally NOT reset here.
    // JS_FreeRuntime() below runs a final GC pass that finalizes any still-alive
    // Vec2/Vec3/Vec4/ILayer/Mat4/Mat3 JS objects. Vec2/3/4's finalizer calls back into its
    // adapter (VectorAdapter::free(), to drop the adapter-owned temporal DynamicValue). ILayer's
    // finalizer does not need to call back into ScriptableObjectAdapter — it only frees its own
    // small opaque wrapper struct, which never owned the underlying CObject (that's owned by
    // CScene). Mat4/Mat3's finalizer doesn't call back into its adapter either — the opaque
    // struct embeds the glm::mat4/mat3 by value, so freeing it needs nothing from the adapter.
    // Regardless, all adapters must still stay alive until after JS_FreeRuntime() returns, since
    // the wrapper's own `adapter` reference and exotic-method function pointers are only valid
    // while it does. They are torn down automatically afterwards as ScriptEngine's members are
    // destructed.

    this->m_consoleObject.reset ();
    this->m_engineObject.reset ();
    this->m_inputObject.reset ();
    this->m_sceneObject.reset ();
    this->m_scriptPropertiesObject.reset ();
    this->m_localStorageObject.reset ();
    this->m_modules.clear ();
    this->m_scriptModules.clear ();

    if (this->m_context) {
	JS_FreeContext (this->m_context);
    }
    if (this->m_runtime) {
	JS_FreeRuntime (this->m_runtime);
    }
}

/// Helper to check for and log JS exceptions
static void logJSException (JSContext* ctx, const char* context) {
    JSValue exc = JS_GetException (ctx);
    if (!JS_IsNull (exc) && !JS_IsUndefined (exc)) {
	const char* str = JS_ToCString (ctx, exc);
	if (str) {
	    sLog.error ("ScriptEngine [", context, "]: ", str);
	    JS_FreeCString (ctx, str);
	}

	JSValue stack = JS_GetPropertyStr (ctx, exc, "stack");

	if (JS_IsString (stack)) {
	    const char* stackStr = JS_ToCString (ctx, stack);

	    if (stackStr && stackStr[0] != '\0') {
		sLog.error ("ScriptEngine [", context, "]: ", stackStr);
	    }

	    JS_FreeCString (ctx, stackStr);
	}

	JS_FreeValue (ctx, stack);
    }
    JS_FreeValue (ctx, exc);
}

void ScriptEngine::installBuiltins () {
    if (this->m_builtinsInstalled || !this->m_context) {
	return;
    }

    JSValue result = JS_Eval (
	this->m_context, SCENE_SCRIPT_BUILTINS, strlen (SCENE_SCRIPT_BUILTINS), "<scene-script-builtins>",
	JS_EVAL_TYPE_GLOBAL
    );
    if (JS_IsException (result)) {
	logJSException (this->m_context, "installBuiltins");
    }
    JS_FreeValue (this->m_context, result);

    // Expose each registered native module as a global namespace object so
    // that layer scripts (evaluated as plain IIFE, not modules) can reference
    // e.g. WEMath.smoothStep after their 'import * as WEMath from …' lines
    // are stripped.  The module loader is already installed at this point.
    for (const auto& [name, _] : this->m_modules) {
	const std::string src = "import * as m from '" + name
				+ "';\nglobalThis['" + name + "'] = m;\n";
	JSValue modResult
	    = JS_Eval (this->m_context, src.c_str (), src.size (), "<module-global>", JS_EVAL_TYPE_MODULE);
	if (JS_IsException (modResult)) {
	    logJSException (this->m_context, "installBuiltins/module-global");
	}
	JS_FreeValue (this->m_context, modResult);
    }

    this->m_builtinsInstalled = true;
}

// ---------------------------------------------------------------------------
// Layer-script API (Phase 2)
// ---------------------------------------------------------------------------

void ScriptEngine::ensureLayerRegistry () {
    if (this->m_layerRegistryReady || !this->m_context) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);
    JS_SetPropertyStr (ctx, globalObj, "__textLayers", JS_NewObject (ctx));
    JS_FreeValue (ctx, globalObj);
    this->m_layerRegistryReady = true;
}

ScriptLayerHandle ScriptEngine::createLayerScript (
    const std::string& scriptSource, std::map<std::string, UserSettingUniquePtr>& initialScriptProps,
    const std::string& initialText
) {
    if (!this->m_context) {
	sLog.error ("ScriptEngine: No JS context available");
	return kInvalidLayerHandle;
    }

    this->ensureLayerRegistry ();

    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);

    // Seed initial scriptProperties and text as temporary globals the IIFE reads.
    JSValue seedProps = JS_NewObject (ctx);

    for (auto& [name, dynVal] : initialScriptProps) {
	JS_SetPropertyStr (ctx, seedProps, name.c_str (), this->dynamicToJs (*dynVal->value));
    }

    JS_SetPropertyStr (ctx, globalObj, "__layerSeedProps", seedProps);
    JS_SetPropertyStr (ctx, globalObj, "__layerSeedText", JS_NewString (ctx, initialText.c_str ()));

    const ScriptLayerHandle id = this->m_nextLayerId++;

    // Same stripping logic as evaluate(): WE scripts come as ES6 modules but
    // QuickJS is easier to drive as plain script evaluation.
    std::string body = scriptSource;
    size_t pos;
    while ((pos = body.find ("'use strict';")) != std::string::npos) {
	body.erase (pos, 13);
    }
    while ((pos = body.find ("\"use strict\";")) != std::string::npos) {
	body.erase (pos, 13);
    }
    while ((pos = body.find ("export ")) != std::string::npos) {
	body.erase (pos, 7);
    }
    // Strip ES6 static import declarations — they are valid only at module
    // top-level but layer scripts run inside an IIFE in global evaluation
    // mode.  Native module namespaces (WEMath, WEColor, …) are pre-exposed
    // as globals by installBuiltins() so references to them still resolve.
    {
	size_t i = 0;
	while ((i = body.find ("import ", i)) != std::string::npos) {
	    // Only strip when 'import' is at a line start (no non-whitespace
	    // chars before it on the same line) to avoid matching 'import'
	    // inside a string literal or comment.
	    if (i != 0 && body[i - 1] != '\n') {
		i += 7;
		continue;
	    }
	    const size_t end = body.find ('\n', i);
	    body.erase (i, end == std::string::npos ? body.size () - i : end - i + 1);
	}
    }

    // The IIFE gives every layer its own closure for top-level vars and
    // functions, so two layers that both define `function update()` or a
    // top-level `var scriptProperties` don't clobber each other. Lifecycle
    // hooks are captured into globalThis.__textLayers[id] so tick/destroy can
    // reach them later. `typeof init === 'function'` is safe even when
    // `init` was never declared — bare-identifier `typeof` never throws.
    std::ostringstream wrapper;
    wrapper
	<< "(function() {\n"
	<< "  var __id = " << id << ";\n"
	<< "  var __props = Object.assign({}, globalThis.__layerSeedProps || {});\n"
	<< "  var thisLayer = { text: String(globalThis.__layerSeedText || '') };\n"
	<< "  var thisScene = {\n"
	<< "    get time()        { var c = globalThis.__sceneCtx; return c ? c.time : 0; },\n"
	<< "    get currentTime() { var c = globalThis.__sceneCtx; return c ? c.time : 0; },\n"
	<< "    get dt()          { var c = globalThis.__sceneCtx; return c ? c.dt   : 0; },\n"
	<< "    get fps()         { var c = globalThis.__sceneCtx; return c ? c.fps  : 60; },\n"
	<< "    getLayer: function(name) { var s = globalThis.thisScene; return (s && s.getLayer) ? s.getLayer(name) : undefined; },\n"
	<< "  };\n"
	// Minimal WE `engine` shim. Real Wallpaper Engine exposes a broad API
	// (media events, audio buffer, user input); we provide just enough for
	// the common built-in text scripts to run without ReferenceError.
	// `frametime` is the per-frame delta in seconds (what InsertFPS reads).
	<< "  var engine = {\n"
	<< "    get frametime() { var c = globalThis.__sceneCtx; return c ? c.dt : 0; },\n"
	<< "    get time()      { var c = globalThis.__sceneCtx; return c ? c.time : 0; },\n"
	<< "  };\n"
	<< "  function createScriptProperties() {\n"
	<< "    var builder = {\n"
	<< "      addSlider:   function(o){ if (!(o.name in __props)) __props[o.name] = o.value; return builder; },\n"
	<< "      addCheckbox: function(o){ if (!(o.name in __props)) __props[o.name] = o.value; return builder; },\n"
	<< "      addCombo:    function(o){ if (!(o.name in __props)) __props[o.name] = o.value; return builder; },\n"
	<< "      addColor:    function(o){ if (!(o.name in __props)) __props[o.name] = o.value; return builder; },\n"
	<< "      addText:     function(o){ if (!(o.name in __props)) __props[o.name] = o.value; return builder; },\n"
	<< "      finish:      function(){ return __props; }\n"
	<< "    };\n"
	<< "    return builder;\n"
	<< "  }\n"
	<< body
	<< "\n"
	// `_tick` wraps the user's `update()` so both WE text conventions work:
	//   A) `export function update() { thisLayer.text = …; }` (mutates in place)
	//   B) `export function update(value) { …; return value; }` (returns new text)
	// We pass the current text in, and if the return value is a string we
	// adopt it as the new `thisLayer.text`. Non-string / undefined return
	// leaves `thisLayer.text` as whatever the function assigned itself.
	<< "  globalThis.__textLayers[__id] = {\n"
	<< "    thisLayer: thisLayer,\n"
	<< "    thisScene: thisScene,\n"
	<< "    _init:    (typeof init    === 'function') ? init    : null,\n"
	<< "    _destroy: (typeof destroy === 'function') ? destroy : null,\n"
	<< "    _tick:    (typeof update  === 'function')\n"
	<< "              ? function() {\n"
	<< "                  var r = update(thisLayer.text);\n"
	<< "                  if (typeof r === 'string') thisLayer.text = r;\n"
	<< "                }\n"
	<< "              : null,\n"
	<< "    _scriptProperties: (typeof scriptProperties !== 'undefined') ? scriptProperties : __props\n"
	<< "  };\n"
	<< "})();\n";

    const std::string evalScript = wrapper.str ();
    JSValue result = JS_Eval (ctx, evalScript.c_str (), evalScript.size (), "<layer-script>", JS_EVAL_TYPE_GLOBAL);

    // Unset seeds so they don't leak into the next createLayerScript call.
    JS_SetPropertyStr (ctx, globalObj, "__layerSeedProps", JS_UNDEFINED);
    JS_SetPropertyStr (ctx, globalObj, "__layerSeedText", JS_UNDEFINED);
    JS_FreeValue (ctx, globalObj);

    if (JS_IsException (result)) {
	logJSException (ctx, "createLayerScript");
	JS_FreeValue (ctx, result);
	return kInvalidLayerHandle;
    }
    JS_FreeValue (ctx, result);

    this->m_layerInitialized[id] = false;
    return id;
}

void ScriptEngine::tickLayer (ScriptLayerHandle handle, double time, double deltaTime, double fps) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);

    JSValue sceneCtx = JS_NewObject (ctx);
    JS_SetPropertyStr (ctx, sceneCtx, "time", JS_NewFloat64 (ctx, time));
    JS_SetPropertyStr (ctx, sceneCtx, "dt", JS_NewFloat64 (ctx, deltaTime));
    JS_SetPropertyStr (ctx, sceneCtx, "fps", JS_NewFloat64 (ctx, fps));
    JS_SetPropertyStr (ctx, globalObj, "__sceneCtx", sceneCtx);

    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));
    JS_FreeValue (ctx, layers);

    if (JS_IsUndefined (layerObj) || JS_IsNull (layerObj)) {
	JS_FreeValue (ctx, layerObj);
	JS_FreeValue (ctx, globalObj);
	return;
    }

    auto callHook = [&] (const char* prop, const char* tag) {
	JSValue fn = JS_GetPropertyStr (ctx, layerObj, prop);
	if (JS_IsFunction (ctx, fn)) {
	    JSValue ret = JS_Call (ctx, fn, layerObj, 0, nullptr);
	    if (JS_IsException (ret)) {
		logJSException (ctx, tag);
	    }
	    JS_FreeValue (ctx, ret);
	}
	JS_FreeValue (ctx, fn);
    };

    auto it = this->m_layerInitialized.find (handle);
    if (it != this->m_layerInitialized.end () && !it->second) {
	callHook ("_init", "layer.init");
	it->second = true;
    }
    callHook ("_tick", "layer.update");

    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, globalObj);
}

std::string ScriptEngine::layerText (ScriptLayerHandle handle) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return {};
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);
    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));

    std::string result;
    if (!JS_IsUndefined (layerObj) && !JS_IsNull (layerObj)) {
	JSValue thisLayer = JS_GetPropertyStr (ctx, layerObj, "thisLayer");
	JSValue textVal = JS_GetPropertyStr (ctx, thisLayer, "text");
	if (!JS_IsUndefined (textVal) && !JS_IsNull (textVal)) {
	    const char* cstr = JS_ToCString (ctx, textVal);
	    if (cstr) {
		result.assign (cstr);
		JS_FreeCString (ctx, cstr);
	    }
	}
	JS_FreeValue (ctx, textVal);
	JS_FreeValue (ctx, thisLayer);
    }

    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, layers);
    JS_FreeValue (ctx, globalObj);
    return result;
}

void ScriptEngine::destroyLayer (ScriptLayerHandle handle) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);
    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));

    if (!JS_IsUndefined (layerObj) && !JS_IsNull (layerObj)) {
	JSValue fn = JS_GetPropertyStr (ctx, layerObj, "_destroy");
	if (JS_IsFunction (ctx, fn)) {
	    JSValue ret = JS_Call (ctx, fn, layerObj, 0, nullptr);
	    if (JS_IsException (ret)) {
		logJSException (ctx, "layer.destroy");
	    }
	    JS_FreeValue (ctx, ret);
	}
	JS_FreeValue (ctx, fn);
    }
    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, layers);
    JS_FreeValue (ctx, globalObj);

    // Remove the entry from globalThis.__textLayers so GC can reclaim its closures.
    const std::string delScript = "delete globalThis.__textLayers[" + std::to_string (handle) + "];";
    JSValue delResult = JS_Eval (ctx, delScript.c_str (), delScript.size (), "<layer-destroy>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException (delResult)) {
	logJSException (ctx, "layer.destroy.delete");
    }
    JS_FreeValue (ctx, delResult);

    this->m_layerInitialized.erase (handle);
}

JSValue ScriptEngine::call (JSValue module, int argc, JSValue argv[], const char* name) {
    // check if there's an update method and run it
    JSValue function = JS_GetPropertyStr (this->m_context, module, name);
    ScopeGuard guard ([&] () { JS_FreeValue (this->m_context, function); });

    if (!JS_IsFunction (this->m_context, function)) {
	return JS_UNDEFINED;
    }

    return JS_Call (this->m_context, function, module, argc, argv);
}

void ScriptEngine::queueScript (const std::string& key, DynamicValue& currentValue, ScriptableObject& object) {
    this->loadScript (key, currentValue, &object);
}

void ScriptEngine::queueSceneScripts () {
    for (const auto& setting : SceneObject::getSettings ()) {
	// scripts run in the order of their keys, and measured in the real program, these go before all layers
	this->loadScript (std::string ("!scene_") + setting.name, *setting.get (this->m_scene.getScene ()).value, nullptr);
    }
}

void ScriptEngine::enterModule (LoadedModule& module) {
    this->m_runningModule = &module;

    // the settings of a scene have no layer. The real program gives their scripts an object with the settings
    // under both names, and the scene has all of those too
    const auto owner = [this, &module] {
	return module.object != nullptr ? this->m_adapters.object->instantiate (*module.object)
					: JS_DupValue (this->m_context, this->m_sceneObject->getInstance ());
    };
    JS_SetPropertyStr (this->m_context, this->m_globalThis, "thisLayer", owner ());
    JS_SetPropertyStr (
	this->m_context, this->m_globalThis, "thisObject", module.object != nullptr ? JS_UNDEFINED : owner ()
    );
}

void ScriptEngine::loadScript (const std::string& key, DynamicValue& currentValue, ScriptableObject* object) {
    const auto source = currentValue.getScriptSource ();

    if (!source.has_value ()) {
	return;
    }

    auto it = this->m_scriptModules.find (key);

    if (it != this->m_scriptModules.end ()) {
	return;
    }

    // Compile the module without running it (JS_EVAL_FLAG_COMPILE_ONLY) so we keep a handle to
    // its JSModuleDef. JS_Eval's own return value for JS_EVAL_TYPE_MODULE is just a promise that
    // tracks evaluation completion, not the module's exports — init()/update() must be looked up
    // on the namespace object obtained separately via JS_GetModuleNamespace() below.
    JSValue moduleFunc = JS_Eval (
	this->m_context, source->c_str (), source->size (), key.c_str (),
	JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY
    );

    if (JS_IsException (moduleFunc)) {
	logJSException (this->m_context, key.c_str ());
	JS_FreeValue (this->m_context, moduleFunc);
	return;
    }

    JSModuleDef* moduleDef = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (moduleFunc));

    // Scripts commonly call APIs like createScriptProperties()...finish() directly at module top
    // level (e.g. `export var scriptProperties = createScriptProperties()...finish();`), which
    // need getRunningModule() to already resolve to this script's DynamicValue/object while the
    // module body is still running. But JS_GetModuleNamespace() cannot be called yet: the export
    // bindings it reads are only wired up by js_create_module_function()/js_link_module(), which
    // JS_EvalFunction() itself runs as its first steps (calling it any earlier segfaults). So
    // point getRunningModule() at a temporary, stack-local entry (namespace left JS_UNDEFINED —
    // finish() only needs .value/.object) for the duration of the eval below, then re-point it at
    // the real, heap-stable map entry once the namespace actually exists.
    LoadedModule pendingModule { .value = currentValue, .module = JS_UNDEFINED, .object = object };
    this->m_runningModule = &pendingModule;

    // JS_EvalFunction consumes moduleFunc and runs the module body (synchronously, since none of
    // these scripts use top-level await); its return value is just the completion promise. A
    // top-level throw in the module body rejects this promise rather than making JS_IsException()
    // true here, so that has to be checked too or evaluation failures pass by silently.
    JSValue evalResult = JS_EvalFunction (this->m_context, moduleFunc);

    if (JS_PromiseState (this->m_context, evalResult) == JS_PROMISE_REJECTED) {
	JSValue reason = JS_PromiseResult (this->m_context, evalResult);
	const char* str = JS_ToCString (this->m_context, reason);
	sLog.error ("ScriptEngine [", key, "]: ", str ? str : "<unknown error>");
	JS_FreeCString (this->m_context, str);
	JS_FreeValue (this->m_context, reason);
	JS_FreeValue (this->m_context, evalResult);
	this->m_runningModule = nullptr;
	return;
    }

    if (JS_IsException (evalResult)) {
	logJSException (this->m_context, key.c_str ());
	JS_FreeValue (this->m_context, evalResult);
	this->m_runningModule = nullptr;
	return;
    }

    JS_FreeValue (this->m_context, evalResult);

    JSValue module = JS_GetModuleNamespace (this->m_context, moduleDef);

    auto inserted = this->m_scriptModules.emplace (
	key,
	LoadedModule {
	    .value = currentValue,
	    .module = module,
	    .object = object,
	}
    );

    if (!inserted.second) {
	JS_FreeValue (this->m_context, module);
	this->m_runningModule = nullptr;
	return;
    }

    // script properties do not need update as they're connected directly to the source data
    this->m_runningModule = &inserted.first->second;

    // Deferred to runPendingInits() — see its doc comment. Don't call init()/update() here: a
    // script's init() commonly does thisScene.getLayer("someOtherObject"), which must not run
    // before every object in the scene has been constructed.
    this->m_pendingInitKeys.push_back (key);
}

JSValue ScriptEngine::buildUserPropertiesObject () const {
    JSValue obj = JS_NewObject (this->m_context);

    for (auto& [name, property] : this->m_scene.getScene ().project.properties) {
	JS_SetPropertyStr (this->m_context, obj, name.c_str (), this->dynamicToJs (*property));
    }

    return obj;
}

JSValue ScriptEngine::buildUserPropertiesObject (const std::map<std::string, PropertySharedPtr>& changed) const {
    JSValue obj = JS_NewObject (this->m_context);

    for (auto& [name, property] : changed) {
	JS_SetPropertyStr (this->m_context, obj, name.c_str (), this->dynamicToJs (*property));
    }

    return obj;
}

void ScriptEngine::notifyUserPropertiesChanged (const std::map<std::string, PropertySharedPtr>& changed) {
    if (changed.empty ()) {
	return;
    }

    for (auto& [key, loaded] : this->m_scriptModules) {
	this->enterModule (loaded);

	JSValue propsArgs[] = { this->buildUserPropertiesObject (changed) };
	JSValue propsResult = this->call (loaded.module, 1, propsArgs, "applyUserProperties");

	ScopeGuard propsGuard ([this, propsArgs, propsResult] () {
	    JS_FreeValue (this->m_context, propsResult);
	    JS_FreeValue (this->m_context, propsArgs[0]);
	});

	if (JS_IsException (propsResult)) {
	    logJSException (this->m_context, key.c_str ());
	}
    }

    this->m_runningModule = nullptr;
}

void ScriptEngine::forgetObject (const ScriptableObject& object) {
    for (auto it = this->m_scriptModules.begin (); it != this->m_scriptModules.end ();) {
	if (it->second.object != &object) {
	    ++it;
	    continue;
	}

	// A leftover key in m_pendingInitKeys pointing at this now-erased entry is safe to leave:
	// runPendingInits() already gracefully skips any key it can't find in m_scriptModules.
	JS_FreeValue (this->m_context, it->second.module);
	it = this->m_scriptModules.erase (it);
    }
}

void ScriptEngine::runPendingInits () {
    // Snapshot-and-clear rather than iterate m_pendingInitKeys directly: an init()/update() call
    // below can itself queue new scripts (e.g. a dynamically created layer), which would append
    // to m_pendingInitKeys while this loop is running. The outer while re-drains anything queued
    // during the pass just completed, so those still get primed instead of left stranded.
    while (!this->m_pendingInitKeys.empty ()) {
	const auto keys = std::move (this->m_pendingInitKeys);
	this->m_pendingInitKeys.clear ();

	for (const auto& key : keys) {
	    const auto it = this->m_scriptModules.find (key);

	    if (it == this->m_scriptModules.end ()) {
		continue;
	    }

	    LoadedModule& loaded = it->second;
	    DynamicValue& currentValue = loaded.value;
	    JSValue module = loaded.module;

	    this->enterModule (loaded);

	    // Call init() if the script exports it — it sets up initial state (e.g. transition
	    // timer, shared palette values) and returns the correct starting value. Fall back to
	    // update() for scripts that don't export init. This runs before applyUserProperties()
	    // below so that state init() sets up (e.g. capturing the object's starting value into a
	    // module-level variable) is already available the first time a script's
	    // applyUserProperties() runs — scripts commonly rely on that ordering (#44).
	    JSValue initArgs[] = { this->dynamicToJs (currentValue) };
	    JSValue initResult = this->call (module, 1, initArgs, "init");

	    ScopeGuard initGuard ([this, initArgs, initResult] () {
		JS_FreeValue (this->m_context, initResult);
		JS_FreeValue (this->m_context, initArgs[0]);
	    });

	    if (JS_IsException (initResult)) {
		logJSException (this->m_context, key.c_str ());
	    } else if (!JS_IsUndefined (initResult)) {
		// See the matching comment in tick() -- jsToDynamicValue() throws (already logged
		// via sLog.exception) on a malformed return value, and left uncaught here it would
		// unwind straight out of runPendingInits(), skipping every other pending script's
		// init this pass and every object's first tick(), all the way to main()'s
		// top-level catch.
		try {
		    jsToDynamicValue (this->m_context, initResult, currentValue);
		} catch (const std::exception&) {
		}
	    } else {
		// No init() exported — fall back to a first update() call to prime the value.
		JSValue args[] = { this->dynamicToJs (currentValue) };
		JSValue result = this->call (module, 1, args, "update");

		ScopeGuard guard2 ([this, args, result] () {
		    JS_FreeValue (this->m_context, result);
		    JS_FreeValue (this->m_context, args[0]);
		});

		if (JS_IsException (result)) {
		    logJSException (this->m_context, key.c_str ());
		} else {
		    try {
			jsToDynamicValue (this->m_context, result, currentValue);
		    } catch (const std::exception&) {
		    }
		}
	    }

	    JSValue propsArgs[] = { this->buildUserPropertiesObject () };
	    JSValue propsResult = this->call (module, 1, propsArgs, "applyUserProperties");

	    ScopeGuard propsGuard ([this, propsArgs, propsResult] () {
		JS_FreeValue (this->m_context, propsResult);
		JS_FreeValue (this->m_context, propsArgs[0]);
	    });

	    if (JS_IsException (propsResult)) {
		logJSException (this->m_context, key.c_str ());
	    }
	}
    }
}

void ScriptEngine::tick () {
    // run intervals
    this->m_engineObject->tick ();

    // run any pending notifications

    // run all update methods
    for (auto& [key, module] : this->m_scriptModules) {
	this->enterModule (module);

	JSValue args[] = { this->dynamicToJs (module.value) };
	JSValue result = this->call (module.module, 1, args, "update");
	ScopeGuard guard ([result, args, this] () {
	    JS_FreeValue (this->m_context, result);
	    JS_FreeValue (this->m_context, args[0]);
	});

	// A script's update() throwing here previously propagated no differently than success --
	// the exception was silently discarded and this object's value just never got updated
	// this frame. Log it the same way runPendingInits() logs init()/applyUserProperties()
	// exceptions, so a bad update() is visible instead of behaving like a silent no-op.
	if (JS_IsException (result)) {
	    logJSException (this->m_context, key.c_str ());
	} else if (!JS_IsUndefined (result)) {
	    // jsToDynamicValue() throws (via sLog.exception) if update() returns an object
	    // missing numeric x/y, e.g. a malformed vector-like return value. That throw already
	    // logs the error, but left uncaught here it unwinds straight out of tick() and past
	    // every other object's update() this frame, all the way to main()'s top-level catch --
	    // catch it so one bad script only skips its own value update, not the whole process.
	    try {
		jsToDynamicValue (this->m_context, result, module.value);
	    } catch (const std::exception&) {
	    }
	}
    }

    this->dispatchCursorEvents ();
}

JSValue ScriptEngine::buildCursorEvent (const glm::vec3& worldPosition, const glm::vec2& screenPosition, bool leftDown) {
    DynamicValue worldValue (worldPosition);
    DynamicValue screenValue (screenPosition);

    JSValue event = JS_NewObject (this->m_context);
    JS_SetPropertyStr (
	this->m_context, event, "worldPosition", this->m_adapters.vec3->instantiate (worldValue, true)
    );
    JS_SetPropertyStr (
	this->m_context, event, "screenPosition", this->m_adapters.vec2->instantiate (screenValue, true)
    );
    JS_SetPropertyStr (this->m_context, event, "leftDown", JS_NewBool (this->m_context, leftDown));

    return event;
}

void ScriptEngine::dispatchCursorEvent (
    LoadedModule& module, const char* name, const glm::vec3& worldPosition, const glm::vec2& screenPosition,
    bool leftDown
) {
    this->enterModule (module);

    JSValue event = this->buildCursorEvent (worldPosition, screenPosition, leftDown);
    JSValue args[] = { event };
    JSValue result = this->call (module.module, 1, args, name);

    if (JS_IsException (result)) {
	logJSException (this->m_context, name);
    }

    JS_FreeValue (this->m_context, result);
    JS_FreeValue (this->m_context, event);
}

void ScriptEngine::dispatchCursorEvents () {
    const bool leftDown = this->m_scene.isCursorLeftDown ();
    const glm::vec3 worldPosition = this->m_scene.getCursorWorldPosition ();
    const glm::vec2 screenPosition = this->m_scene.getCursorScreenPosition ();

    const bool pressedEdge = leftDown && !this->m_cursorLeftDownLast;
    const bool releasedEdge = !leftDown && this->m_cursorLeftDownLast;
    const bool moved
	= worldPosition != this->m_cursorWorldPositionLast || screenPosition != this->m_cursorScreenPositionLast;

    this->m_cursorLeftDownLast = leftDown;
    this->m_cursorWorldPositionLast = worldPosition;
    this->m_cursorScreenPositionLast = screenPosition;

    if (!pressedEdge && !releasedEdge && !moved) {
	return;
    }

    for (auto& module : this->m_scriptModules | std::views::values) {
	this->m_runningModule = &module;

	if (pressedEdge) {
	    this->dispatchCursorEvent (module, "cursorDown", worldPosition, screenPosition, leftDown);
	}
	if (moved) {
	    this->dispatchCursorEvent (module, "cursorMove", worldPosition, screenPosition, leftDown);
	}
	if (releasedEdge) {
	    this->dispatchCursorEvent (module, "cursorUp", worldPosition, screenPosition, leftDown);
	    this->dispatchCursorEvent (module, "cursorClick", worldPosition, screenPosition, leftDown);
	}
    }
}

void ScriptEngine::notifyMediaUpdate (const Media::MediaSource::MediaInfo& media) {
    JSContext* ctx = this->m_context;

    DynamicValue primaryColorValue (glm::vec3 (0.12f, 0.12f, 0.12f));
    DynamicValue secondaryColorValue (glm::vec3 (0.0f, 0.0f, 0.0f));
    DynamicValue tertiaryColorValue (glm::vec3 (0.25f, 0.25f, 0.25f));
    DynamicValue highContrastColorValue (glm::vec3 (1.0f, 1.0f, 1.0f));

    // TODO: PROCESS THESE COLORS INSTEAD OF HARDCODING THEM
    JSValue primaryColor = this->m_adapters.vec3->instantiate (primaryColorValue, true);
    JSValue secondaryColor = this->m_adapters.vec3->instantiate (secondaryColorValue, true);
    JSValue tertiaryColor = this->m_adapters.vec3->instantiate (tertiaryColorValue, true);
    JSValue highContrastColor = this->m_adapters.vec3->instantiate (highContrastColorValue, true);

    JSValue propertiesEvent = JS_NewObject (ctx);

    // set properties
    JS_SetPropertyStr (ctx, propertiesEvent, "title", JS_NewString (ctx, media.title.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "artist", JS_NewString (ctx, media.artist.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "albumTitle", JS_NewString (ctx, media.album.c_str ()));

    JSValue playbackEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, playbackEvent, "state", JS_NewInt32 (ctx, media.playbackState));

    JSValue mediaTimelineEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, mediaTimelineEvent, "position", JS_NewFloat64 (ctx, media.position));
    JS_SetPropertyStr (ctx, mediaTimelineEvent, "duration", JS_NewFloat64 (ctx, media.duration));

    JSValue mediaThumbnailEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "hasThumbnail", JS_NewBool (ctx, media.url.has_value ()));
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "primaryColor", primaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "secondaryColor", secondaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "tertiaryColor", tertiaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "highContrastColor", highContrastColor);

    JSValue propertiesArgs[] = { propertiesEvent };
    JSValue playbackArgs[] = { playbackEvent };
    JSValue mediaTimelineArgs[] = { mediaTimelineEvent };
    JSValue mediaThumbnailArgs[] = { mediaThumbnailEvent };

    for (auto& [key, module] : this->m_scriptModules) {
	this->enterModule (module);

	// "effectvisible_" scripts (see CImage's registerEffectVisibleScript(), used by
	// NEW-32-style hooks like mediaThumbnailChanged) follow WE's documented convention of
	// mutating their own state via `thisObject.visible = ...` rather than returning a new
	// value the way update(value) scripts do -- bind a minimal thisObject exposing just
	// `visible` (the only field this pattern is known to need) before calling the hooks, then
	// read it back afterward and write it through to the actual DynamicValue this module was
	// registered with. Scoped to this key prefix specifically so an unrelated script (e.g. a
	// pass constant's own scalar/vector update(value) script) never has its DynamicValue
	// coerced to a boolean by a stray thisObject.visible read-back.
	const bool isEffectVisibility = key.starts_with ("effectvisible_");

	if (isEffectVisibility) {
	    JSValue thisObjectValue = JS_NewObject (ctx);
	    JS_SetPropertyStr (ctx, thisObjectValue, "visible", JS_NewBool (ctx, module.value.getBool ()));
	    JS_SetPropertyStr (ctx, this->m_globalThis, "thisObject", thisObjectValue);
	}

	// call all methods
	JSValue result1 = this->call (module.module, 1, propertiesArgs, "mediaPropertiesChanged");
	JSValue result2 = this->call (module.module, 1, playbackArgs, "mediaPlaybackChanged");
	JSValue result3 = this->call (module.module, 1, mediaTimelineArgs, "mediaTimelineChanged");
	JSValue result4 = this->call (module.module, 1, mediaThumbnailArgs, "mediaThumbnailChanged");

	JS_FreeValue (ctx, result1);
	JS_FreeValue (ctx, result2);
	JS_FreeValue (ctx, result3);
	JS_FreeValue (ctx, result4);

	if (isEffectVisibility) {
	    JSValue thisObjectAfter = JS_GetPropertyStr (ctx, this->m_globalThis, "thisObject");
	    JSValue visibleAfter = JS_GetPropertyStr (ctx, thisObjectAfter, "visible");
	    module.value.update (JS_ToBool (ctx, visibleAfter) != 0, DynamicValue::UpdateSource::Script);
	    JS_FreeValue (ctx, visibleAfter);
	    JS_FreeValue (ctx, thisObjectAfter);
	}
    }

    this->m_runningModule = nullptr;

    // free all created objects as we don't keep a ref to them anymore
    JS_FreeValue (ctx, propertiesEvent);
    JS_FreeValue (ctx, playbackEvent);
    JS_FreeValue (ctx, mediaTimelineEvent);
    JS_FreeValue (ctx, mediaThumbnailEvent);
}