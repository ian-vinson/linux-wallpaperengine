#pragma once

#include "quickjs.h"

namespace WallpaperEngine::Scripting::Adapters {
/** getEffect() of a layer: an IEffect for the given index or name, null if there is none */
JSValue layer_get_effect (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
/** The objects themselves, for ScriptEngine::getPart which keeps them */
JSValue create_effect (JSContext* ctx, JSValueConst layer, int index);
JSValue create_material (JSContext* ctx, JSValueConst layer, int effect, int index);
/** getEffectCount() of a layer */
JSValue layer_get_effect_count (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
}
