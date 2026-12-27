#pragma once

#include "quickjs.h"

namespace WallpaperEngine::Scripting::Adapters {
/** getEffect() of a layer: an IEffect for the given index or name, null if there is none */
JSValue layer_get_effect (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
/** getEffectCount() of a layer */
JSValue layer_get_effect_count (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
}
