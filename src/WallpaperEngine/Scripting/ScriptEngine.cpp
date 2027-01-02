#include "ScriptEngine.h"

#include "Adapters/EffectAdapter.h"
#include "Adapters/Mat3Adapter.h"
#include "Adapters/Mat4Adapter.h"
#include "Adapters/PlaybackAdapter.h"
#include "Adapters/ScriptableObjectAdapter.h"
#include "Modules/ColorModule.h"
#include "Modules/MathModule.h"
#include "Modules/ScriptModule.h"
#include "Modules/VectorModule.h"
#include "ScriptPropertiesObject.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/Skeleton.h"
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

JSValue ScriptEngine::dynamicToJs (const DynamicValue& value, const ValueKind kind) const {
    switch (kind) {
	case ValueKind::Boolean:
	    return JS_NewBool (this->m_context, value.getBool ());
	case ValueKind::Number:
	    return JS_NewFloat64 (this->m_context, value.getFloat ());
	case ValueKind::Text:
	    return JS_NewString (
		this->m_context,
		(value.getType () == DynamicValue::String ? value.getString () : value.toString ()).c_str ()
	    );
	case ValueKind::Vector2:
	    return this->m_adapters.vec2->instantiate (value);
	case ValueKind::Vector3:
	case ValueKind::Color:
	    return this->m_adapters.vec3->instantiate (value);
	case ValueKind::Angles:
	    return this->m_adapters.vec3->instantiate (DynamicValue (glm::degrees (value.getVec3 ())));
	case ValueKind::Any:
	    break;
    }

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

/** @return How many of x, y, z and w are numbers, up to the first that isn't */
static int readComponents (JSContext* ctx, JSValueConst source, glm::vec4& result) {
    static constexpr const char* names[] = { "x", "y", "z", "w" };

    for (int i = 0; i < 4; i++) {
	const JSValue component = JS_GetPropertyStr (ctx, source, names[i]);
	double number = 0.0;
	const bool good = JS_IsNumber (component) && JS_ToFloat64 (ctx, &number, component) == 0;

	JS_FreeValue (ctx, component);
	if (!good) {
	    return i;
	}
	result[i] = static_cast<float> (number);
    }

    return 4;
}

void ScriptEngine::jsToDynamic (JSValueConst val, DynamicValue& dst, const ValueKind kind) const {
    constexpr auto source = DynamicValue::UpdateSource::Script;
    JSContext* ctx = this->m_context;

    if (kind == ValueKind::Text || (kind == ValueKind::Any && dst.getType () == DynamicValue::String)) {
	// a script that returns nothing leaves its property as it is
	if (JS_IsUndefined (val) || JS_IsNull (val)) {
	    return;
	}
	if (const char* text = JS_ToCString (ctx, val); text != nullptr) {
	    dst.update (std::string (text), source);
	    JS_FreeCString (ctx, text);
	} else {
	    JS_FreeValue (ctx, JS_GetException (ctx));
	}
	return;
    }

    if (JS_IsBool (val)) {
	if (kind == ValueKind::Any || kind == ValueKind::Boolean) {
	    dst.update (JS_VALUE_GET_BOOL (val) != 0, source);
	}
	return;
    }

    if (JS_IsNumber (val)) {
	double number = 0.0;
	JS_ToFloat64 (ctx, &number, val);
	const auto value = static_cast<float> (number);

	switch (kind) {
	    case ValueKind::Any:
	    case ValueKind::Number:
		dst.update (value, source);
		break;
	    case ValueKind::Vector2:
		dst.update (glm::vec2 (value), source);
		break;
	    case ValueKind::Vector3:
		dst.update (glm::vec3 (value), source);
		break;
	    case ValueKind::Color:
		dst.update (glm::vec4 (glm::vec3 (value), dst.getVec4 ().a), source);
		break;
	    case ValueKind::Angles:
		dst.update (glm::vec3 (glm::radians (value)), source);
		break;
	    default:
		break;
	}
	return;
    }

    if (!JS_IsObject (val) || kind == ValueKind::Boolean || kind == ValueKind::Number) {
	return;
    }

    glm::vec4 vector (0.0f);
    const int count = readComponents (ctx, val, vector);

    if (kind == ValueKind::Vector2 ? count >= 2 : kind == ValueKind::Any && count == 2) {
	dst.update (glm::vec2 (vector), source);
    } else if (count >= 3) {
	switch (kind) {
	    case ValueKind::Angles:
		dst.update (glm::radians (glm::vec3 (vector)), source);
		break;
	    case ValueKind::Color:
		dst.update (glm::vec4 (glm::vec3 (vector), dst.getVec4 ().a), source);
		break;
	    case ValueKind::Any:
		if (count == 4) {
		    dst.update (vector, source);
		    break;
		}
		[[fallthrough]];
	    default:
		dst.update (glm::vec3 (vector), source);
		break;
	}
    }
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
	.object = std::unique_ptr<Adapters::ScriptableObjectAdapter> (new Adapters::ScriptableObjectAdapter (*this)),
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
    this->m_adapters.vec4->loadClass ();
    this->m_adapters.vec3->loadClass ();
    this->m_adapters.vec2->loadClass ();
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
	this->m_context, this->m_globalThis, "console", this->m_consoleObject->getInstance (), JS_PROP_C_W_E
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "shared", JS_NewObject (this->m_context), JS_PROP_C_W_E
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

    for (const auto& ended : this->m_endedCallbacks) {
	JS_FreeValue (this->m_context, ended.callback);
    }

    for (const auto& part : this->m_parts | std::views::values) {
	JS_FreeValue (this->m_context, part);
    }
    this->m_adapters.object->releaseBeforeRuntimeShutdown ();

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

    this->m_builtinsInstalled = true;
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

int ScriptEngine::getOrder (const ScriptableObject& object) {
    const auto& objects = this->m_scene.getScene ().objects;
    const auto it
	= std::ranges::find_if (objects, [&object] (const auto& other) { return other->id == object.getId (); });

    if (it != objects.end ()) {
	return static_cast<int> (it - objects.begin ());
    }

    // layers made by scripts come last
    const auto [entry, added] = this->m_dynamicOrder.try_emplace (object.getId ());
    if (added) {
	entry->second = static_cast<int> (objects.size ()) + this->m_lastDynamicOrder++;
    }
    return entry->second;
}

void ScriptEngine::queueScript (
    const std::string& name, DynamicValue& value, const Owner& owner, const ValueKind kind
) {
    if (!value.getScriptSource ().has_value ()) {
	return;
    }

    ScriptKey key {
	.order = this->getOrder (*owner.object), .effect = owner.effect, .material = owner.material, .name = name
    };

    if (!this->m_scriptModules.contains (key)) {
	this->m_pendingScripts.try_emplace (
	    std::move (key), PendingScript { .value = value, .owner = owner, .kind = kind }
	);
    }
}

void ScriptEngine::queueSceneScripts () {
    for (const auto& setting : SceneObject::getSettings ()) {
	auto& value = *setting.get (this->m_scene.getScene ()).value;

	// measured in the real program: these go before all layers
	if (value.getScriptSource ().has_value ()) {
	    this->m_pendingScripts.try_emplace (
		ScriptKey { .order = -1, .effect = -1, .material = -1, .name = setting.name },
		PendingScript { .value = value, .owner = {}, .kind = setting.kind }
	    );
	}
    }
}

void ScriptEngine::enterModule (const ScriptKey& key, LoadedModule& module) {
    this->m_runningModule = &module;
    this->m_runningKey = key;

    // the settings of a scene have no layer. The real program gives their scripts an object with the settings
    // under both names, and the scene has all of those too
    const auto layer = [this, &module] {
	return module.owner.object != nullptr ? this->m_adapters.object->instantiate (*module.owner.object)
					      : JS_DupValue (this->m_context, this->m_sceneObject->getInstance ());
    };
    JS_SetPropertyStr (this->m_context, this->m_globalThis, "thisLayer", layer ());
    JS_SetPropertyStr (
	this->m_context, this->m_globalThis, "thisObject",
	module.owner.effect >= 0 || module.owner.animationLayer >= 0
	    ? JS_DupValue (this->m_context, this->getPart (module.owner))
	    : layer ()
    );
}

void ScriptEngine::leaveModule () {
    this->m_runningModule = nullptr;
    this->m_runningKey.reset ();
}

bool ScriptEngine::resumeScript (const std::optional<ScriptKey>& key) {
    const auto it = key.has_value () ? this->m_scriptModules.find (*key) : this->m_scriptModules.end ();

    if (it == this->m_scriptModules.end ()) {
	return false;
    }

    this->enterModule (it->first, it->second);
    return true;
}

void ScriptEngine::runCallback (const std::optional<ScriptKey>& key, JSValueConst callback) {
    if (key.has_value () && !this->resumeScript (key)) {
	return;
    }

    const JSValue result = JS_Call (this->m_context, callback, JS_UNDEFINED, 0, nullptr);

    if (JS_IsException (result)) {
	logJSException (this->m_context, key.has_value () ? key->name.c_str () : "callback");
    }

    JS_FreeValue (this->m_context, result);
    this->leaveModule ();
}

void ScriptEngine::addEndedCallback (
    const ScriptableObject& object, const size_t animationLayer, JSValueConst callback
) {
    this->m_endedCallbacks.push_back (
	{
	    .layer = object.getId (),
	    .animationLayer = animationLayer,
	    .script = this->m_runningKey,
	    .callback = JS_DupValue (this->m_context, callback),
	    .ends = object.getSkeleton ()->getEnds (animationLayer),
	}
    );
}

void ScriptEngine::runEndedCallbacks () {
    std::vector<std::pair<std::optional<ScriptKey>, JSValue>> due;

    for (auto& ended : this->m_endedCallbacks) {
	const int ends = this->m_scene.getObject (ended.layer)->getSkeleton ()->getEnds (ended.animationLayer);
	if (ends > ended.ends) {
	    due.emplace_back (ended.script, JS_DupValue (this->m_context, ended.callback));
	}
	ended.ends = ends;
    }

    // they can add more of them
    for (const auto& [script, callback] : due) {
	this->runCallback (script, callback);
	JS_FreeValue (this->m_context, callback);
    }
}

JSValue
ScriptEngine::getTimeline (const ScriptableObject& object, const int id, const std::function<JSValue ()>& make) {
    // no effect has the number -2
    const auto [it, added] = this->m_parts.try_emplace ({ object.getId (), -2, id, -1 }, JS_UNDEFINED);

    if (added) {
	it->second = make ();
    }
    return it->second;
}

JSValue ScriptEngine::getPart (const Owner& owner) {
    const auto [it, added] = this->m_parts.try_emplace (
	{ owner.object->getId (), owner.effect, owner.material, owner.animationLayer }, JS_UNDEFINED
    );

    if (added) {
	const JSValue layer = this->m_adapters.object->instantiate (*owner.object);
	it->second = owner.animationLayer >= 0
	    ? Adapters::create_animation_layer (this->m_context, layer, owner.animationLayer)
	    : owner.material >= 0 ? Adapters::create_material (this->m_context, layer, owner.effect, owner.material)
				  : Adapters::create_effect (this->m_context, layer, owner.effect);
	JS_FreeValue (this->m_context, layer);
    }

    return it->second;
}

void ScriptEngine::loadScript (const ScriptKey& key, const PendingScript& script) {
    const auto& source = *script.value.getScriptSource ();

    // Compile the module without running it (JS_EVAL_FLAG_COMPILE_ONLY) so we keep a handle to its JSModuleDef: JS_Eval
    // itself only gives a promise for modules, not what they export
    const JSValue function = JS_Eval (
	this->m_context, source.c_str (), source.size (), key.name.c_str (),
	JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY
    );

    if (JS_IsException (function)) {
	logJSException (this->m_context, key.name.c_str ());
	JS_FreeValue (this->m_context, function);
	return;
    }

    auto* definition = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (function));

    // scripts use thisLayer and createScriptProperties () while the module runs, but what it exports is only there
    // after that. JS_EvalFunction frees the function
    LoadedModule module { .value = script.value, .module = JS_UNDEFINED, .owner = script.owner, .kind = script.kind };
    this->enterModule (key, module);
    const JSValue result = JS_EvalFunction (this->m_context, function);
    this->leaveModule ();

    // errors while the module runs reject the promise
    if (JS_PromiseState (this->m_context, result) == JS_PROMISE_REJECTED) {
	const JSValue reason = JS_PromiseResult (this->m_context, result);
	const char* text = JS_ToCString (this->m_context, reason);
	sLog.error ("ScriptEngine [", key.name, "]: ", text ? text : "<unknown error>");
	JS_FreeCString (this->m_context, text);
	JS_FreeValue (this->m_context, reason);
	JS_FreeValue (this->m_context, result);
	return;
    }

    if (JS_IsException (result)) {
	logJSException (this->m_context, key.name.c_str ());
	return;
    }

    JS_FreeValue (this->m_context, result);
    module.module = JS_GetModuleNamespace (this->m_context, definition);
    for (const char* name : { "cursorEnter", "cursorLeave", "cursorMove", "cursorDown", "cursorUp", "cursorClick" }) {
	const JSValue handler = JS_GetPropertyStr (this->m_context, module.module, name);
	module.wantsCursor |= JS_IsFunction (this->m_context, handler);
	JS_FreeValue (this->m_context, handler);
    }
    this->m_scriptModules.emplace (key, module);
}

JSValue ScriptEngine::run (
    const ScriptKey& key, LoadedModule& module, const char* name, const std::initializer_list<JSValue> arguments
) {
    this->enterModule (key, module);

    const JSValue result = this->call (
	module.module, static_cast<int> (arguments.size ()), const_cast<JSValue*> (arguments.begin ()), name
    );

    for (const JSValue argument : arguments) {
	JS_FreeValue (this->m_context, argument);
    }
    this->leaveModule ();

    if (JS_IsException (result)) {
	logJSException (this->m_context, key.name.c_str ());
	return JS_UNDEFINED;
    }

    return result;
}

void ScriptEngine::runForValue (const ScriptKey& key, LoadedModule& module, const char* name) {
    this->setValue (module, this->run (key, module, name, { this->dynamicToJs (module.value, module.kind) }));
}

void ScriptEngine::runForValue (const ScriptKey& key, LoadedModule& module, const char* name, const JSValue event) {
    this->setValue (module, this->run (key, module, name, { event, this->dynamicToJs (module.value, module.kind) }));
}

void ScriptEngine::setValue (LoadedModule& module, const JSValue result) {
    this->jsToDynamic (result, module.value, module.kind);
    JS_FreeValue (this->m_context, result);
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

    for (auto& [key, module] : this->m_scriptModules) {
	JS_FreeValue (
	    this->m_context, this->run (key, module, "applyUserProperties", this->buildUserPropertiesObject (changed))
	);
    }
}

void ScriptEngine::forgetObject (const ScriptableObject& object) {
    std::erase_if (this->m_pendingScripts, [&object] (const auto& entry) {
	return entry.second.owner.object == &object;
    });
    std::erase_if (this->m_scriptModules, [this, &object] (const auto& entry) {
	if (entry.second.owner.object != &object) {
	    return false;
	}
	JS_FreeValue (this->m_context, entry.second.module);
	return true;
    });
    std::erase_if (this->m_parts, [this, &object] (const auto& entry) {
	if (std::get<0> (entry.first) != object.getId ()) {
	    return false;
	}
	JS_FreeValue (this->m_context, entry.second);
	return true;
    });
    std::erase_if (this->m_endedCallbacks, [this, &object] (const EndedCallback& ended) {
	if (ended.layer != object.getId ()) {
	    return false;
	}
	JS_FreeValue (this->m_context, ended.callback);
	return true;
    });
    this->m_dynamicOrder.erase (object.getId ());
    this->m_adapters.object->forget (object.getId ());
}

void ScriptEngine::runPendingInits () {
    // scripts can make layers with scripts of their own while they start
    while (!this->m_pendingScripts.empty ()) {
	const auto pending = std::exchange (this->m_pendingScripts, {});
	std::vector<ScriptKey> keys;

	for (const auto& [key, script] : pending) {
	    this->loadScript (key, script);
	    if (this->m_scriptModules.contains (key)) {
		keys.push_back (key);
	    }
	}

	for (const auto& key : keys) {
	    this->runForValue (key, this->m_scriptModules.at (key), "init");
	}
	for (const auto& key : keys) {
	    JS_FreeValue (
		this->m_context,
		this->run (
		    key, this->m_scriptModules.at (key), "applyUserProperties", this->buildUserPropertiesObject ()
		)
	    );
	}
	for (const auto& key : keys) {
	    const JSValue event = JS_NewObject (this->m_context);
	    JS_SetPropertyStr (this->m_context, event, "enabled", JS_TRUE);
	    JS_FreeValue (
		this->m_context, this->run (key, this->m_scriptModules.at (key), "mediaStatusChanged", event)
	    );
	}
    }

    // music that plays already. The real program is silent if there is none
    if (const auto& media = this->m_mediaSource.getMediaInfo (); !this->m_lastMedia.has_value ()
	&& (media.playbackState != Media::MediaSource::Stopped || !media.title.empty ())) {
	this->notifyMediaUpdate (media);
    }
}

void ScriptEngine::tick () {
    // layers that scripts made in the last frame
    this->runPendingInits ();

    this->m_engineObject->tick ();
    this->runEndedCallbacks ();
    this->sendAnimationEvents ();

    for (auto& [key, module] : this->m_scriptModules) {
	this->runForValue (key, module, "update");
    }

    this->dispatchCursorEvents ();
}

// measured in the real program: every script on the layer gets these, also those of its effects, whatever the animation
// belongs to. What they return is the new value of theirs
void ScriptEngine::sendAnimationEvents () {
    for (const auto& [object, event] : this->m_scene.takePassedEvents ()) {
	for (auto& [key, module] : this->m_scriptModules) {
	    if (module.owner.object != object) {
		continue;
	    }

	    const JSValue data = JS_NewObject (this->m_context);
	    JS_SetPropertyStr (this->m_context, data, "frame", JS_NewFloat64 (this->m_context, event.frame));
	    JS_SetPropertyStr (this->m_context, data, "name", JS_NewString (this->m_context, event.name.c_str ()));
	    this->runForValue (key, module, "animationEvent", data);
	}
    }
}

void ScriptEngine::dispatchCursorEvents () {
    const bool leftDown = this->m_scene.isCursorLeftDown ();
    const glm::vec3 position = this->m_scene.getCursorWorldPosition ();
    const bool moved = position != this->m_cursorWorldPositionLast;
    const bool pressed = leftDown && !this->m_cursorLeftDownLast;
    const bool released = !leftDown && this->m_cursorLeftDownLast;

    this->m_cursorLeftDownLast = leftDown;
    this->m_cursorWorldPositionLast = position;

    bool mayOpenShortcut = released;

    // measured in the real program: every layer under the pointer gets these, even if it's covered or hidden. Layers
    // can also move away from a pointer that stands still
    for (auto& [key, module] : this->m_scriptModules) {
	if (!module.wantsCursor) {
	    continue;
	}

	// without a mouse there's nothing over any layer, and those it was over are told that it left
	const auto local = module.owner.object != nullptr && this->m_scene.reactsToMouse ()
	    ? module.owner.object->findLocalPosition (glm::vec2 (position))
	    : std::nullopt;
	const auto send = [&, this] (const char* name) {
	    const JSValue event = JS_NewObject (this->m_context);
	    JS_SetPropertyStr (
		this->m_context, event, "worldPosition", this->m_adapters.vec3->instantiate (DynamicValue (position))
	    );
	    JS_SetPropertyStr (
		this->m_context, event, "localPosition",
		this->m_adapters.vec3->instantiate (DynamicValue (glm::vec3 (local.value_or (glm::vec2 (0.0f)), 0.0f)))
	    );
	    JS_SetPropertyStr (this->m_context, event, "button", JS_NewInt32 (this->m_context, 0));
	    JS_FreeValue (this->m_context, this->run (key, module, name, event));
	};

	if (local.has_value () != module.hovered) {
	    module.hovered = local.has_value ();
	    send (module.hovered ? "cursorEnter" : "cursorLeave");
	}
	if (!local.has_value ()) {
	    continue;
	}
	if (moved) {
	    send ("cursorMove");
	}
	if (pressed) {
	    send ("cursorDown");
	}
	if (released) {
	    send ("cursorUp");
	    this->m_mayOpenShortcut = mayOpenShortcut;
	    send ("cursorClick");
	    // layers can cover each other, but it's still only one click
	    mayOpenShortcut = std::exchange (this->m_mayOpenShortcut, false);
	}
    }
}

bool ScriptEngine::openUserShortcut (const std::string& name) {
    if (!std::exchange (this->m_mayOpenShortcut, false)) {
	return false;
    }

    this->m_openedShortcuts.push_back (name);
    return true;
}

void ScriptEngine::notifyMediaUpdate (const Media::MediaSource::MediaInfo& media) {
    JSContext* ctx = this->m_context;

    DynamicValue primaryColorValue (glm::vec3 (0.12f, 0.12f, 0.12f));
    DynamicValue secondaryColorValue (glm::vec3 (0.0f, 0.0f, 0.0f));
    DynamicValue tertiaryColorValue (glm::vec3 (0.25f, 0.25f, 0.25f));
    DynamicValue highContrastColorValue (glm::vec3 (1.0f, 1.0f, 1.0f));

    // TODO: PROCESS THESE COLORS INSTEAD OF HARDCODING THEM
    JSValue primaryColor = this->m_adapters.vec3->instantiate (primaryColorValue);
    JSValue secondaryColor = this->m_adapters.vec3->instantiate (secondaryColorValue);
    JSValue tertiaryColor = this->m_adapters.vec3->instantiate (tertiaryColorValue);
    JSValue highContrastColor = this->m_adapters.vec3->instantiate (highContrastColorValue);

    JSValue propertiesEvent = JS_NewObject (ctx);

    // set properties
    JS_SetPropertyStr (ctx, propertiesEvent, "title", JS_NewString (ctx, media.title.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "artist", JS_NewString (ctx, media.artist.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "subTitle", JS_NewString (ctx, ""));
    JS_SetPropertyStr (ctx, propertiesEvent, "albumTitle", JS_NewString (ctx, media.album.c_str ()));
    JS_SetPropertyStr (
	ctx, propertiesEvent, "albumArtist",
	JS_NewString (ctx, (media.albumArtist.empty () ? media.artist : media.albumArtist).c_str ())
    );
    JS_SetPropertyStr (ctx, propertiesEvent, "genres", JS_NewString (ctx, media.genres.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "contentType", JS_NewString (ctx, "audio"));

    JSValue playbackEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, playbackEvent, "state", JS_NewInt32 (ctx, media.playbackState));

    JSValue mediaTimelineEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, mediaTimelineEvent, "position", JS_NewFloat64 (ctx, media.position / 1e6));
    JS_SetPropertyStr (ctx, mediaTimelineEvent, "duration", JS_NewFloat64 (ctx, media.duration / 1e6));

    JSValue mediaThumbnailEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "hasThumbnail", JS_NewBool (ctx, media.url.has_value ()));
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "primaryColor", primaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "secondaryColor", secondaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "tertiaryColor", tertiaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "textColor", JS_DupValue (ctx, highContrastColor));
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "highContrastColor", highContrastColor);

    // only what changed, scripts start transitions when they get one of these
    const auto& last = this->m_lastMedia;
    const auto changed = [&] (auto... fields) {
	return !last.has_value () || ((std::invoke (fields, *last) != std::invoke (fields, media)) || ...);
    };
    using Info = Media::MediaSource::MediaInfo;
    const std::tuple<const char*, JSValue, bool> events[] = {
	{ "mediaPropertiesChanged", propertiesEvent,
	  changed (&Info::title, &Info::artist, &Info::album, &Info::albumArtist, &Info::genres) },
	{ "mediaPlaybackChanged", playbackEvent, changed (&Info::playbackState) },
	{ "mediaTimelineChanged", mediaTimelineEvent, changed (&Info::position, &Info::duration) },
	{ "mediaThumbnailChanged", mediaThumbnailEvent, changed (&Info::url) },
    };

    for (auto& [key, module] : this->m_scriptModules) {
	for (const auto& [name, event, wanted] : events) {
	    if (wanted) {
		JS_FreeValue (ctx, this->run (key, module, name, JS_DupValue (ctx, event)));
	    }
	}
    }
    this->m_lastMedia = media;

    // free all created objects as we don't keep a ref to them anymore
    JS_FreeValue (ctx, propertiesEvent);
    JS_FreeValue (ctx, playbackEvent);
    JS_FreeValue (ctx, mediaTimelineEvent);
    JS_FreeValue (ctx, mediaThumbnailEvent);
}