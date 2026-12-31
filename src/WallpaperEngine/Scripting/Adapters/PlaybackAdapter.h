#pragma once

#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include "quickjs.h"

namespace WallpaperEngine::Scripting::Adapters {
/** getAnimation() of a layer, an effect or a material: a timeline by its name, or the one of the running script's value
 */
JSValue layer_get_animation (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue find_timeline (
    JSContext* ctx, JSValueConst layer, int argc, JSValueConst* argv,
    const Render::Wallpapers::TimelinePlace& place = {}
);
JSValue give_timeline (JSContext* ctx, JSValueConst layer, Render::Wallpapers::CScene::Timeline& timeline);
/** The pictures of an animated texture, null if there is only one */
JSValue layer_get_texture_animation (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
/** The video of a layer, null if it has none */
JSValue layer_get_video_texture (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
/** One of the animations that play on a puppet, by index or name */
JSValue layer_get_animation_layer (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
/** The object itself, for ScriptEngine::getPart which keeps it */
JSValue create_animation_layer (JSContext* ctx, JSValueConst layer, int index);
JSValue layer_get_animation_layer_count (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
}
