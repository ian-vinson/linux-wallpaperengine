#include "MathModule.h"

#include "WallpaperEngine/Scripting/ScriptEngine.h"

#include <string_view>

using namespace WallpaperEngine::Scripting::Modules;

static uint32_t MathModuleInstanceId = 0;
std::map<uint32_t, MathModule&> mathModules;

// Measured in the real program: they calculate with whatever they get, like any script
constexpr std::string_view SMOOTH_STEP = "(min, max, value) => {"
					 "const part = Math.min(Math.max((value - min) / (max - min), 0), 1);"
					 "return part * part * (3 - 2 * part); }";
constexpr std::string_view MIX = "(a, b, amount) => a + (b - a) * amount";

JSValue compile (JSContext* ctx, const std::string_view source) {
    return JS_Eval (ctx, source.data (), source.size (), "<WEMath>", JS_EVAL_TYPE_GLOBAL);
}

// Called lazily by QuickJS the first time this module is evaluated (not at JS_NewCModule time),
// so this is where the actual export VALUES must be bound — JS_SetModuleExport() only succeeds
// once the corresponding JS_AddModuleExport() name declaration exists, and those are registered
// eagerly in the constructor below, immediately after JS_NewCModule().
int wemath_init (JSContext* ctx, JSModuleDef* m) {
    for (const auto& [id, mod] : mathModules) {
	if (mod.getDefinition () != m) {
	    continue;
	}

	JS_SetModuleExport (ctx, m, "smoothStep", compile (ctx, SMOOTH_STEP));
	JS_SetModuleExport (ctx, m, "mix", compile (ctx, MIX));
	JS_SetModuleExport (ctx, m, "deg2rad", JS_NewFloat64 (ctx, 0.01745329251994329576923690768489));
	JS_SetModuleExport (ctx, m, "rad2deg", JS_NewFloat64 (ctx, 57.295779513082320876798154814105));

	break;
    }

    return 0;
}

MathModule::MathModule (ScriptEngine& engine) : ScriptModule (engine, "WEMath", wemath_init) {
    this->m_instanceId = ++MathModuleInstanceId;

    mathModules.emplace (this->m_instanceId, *this);

    // Declare the export names now, eagerly — QuickJS needs these known during module linking,
    // well before wemath_init() is invoked lazily at evaluation time to bind the actual values.
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "smoothStep");
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "mix");
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "deg2rad");
    JS_AddModuleExport (this->getEngine ().getContext (), this->getDefinition (), "rad2deg");
}

MathModule::~MathModule () { mathModules.erase (this->m_instanceId); }
