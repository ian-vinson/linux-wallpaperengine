#include "PlaybackAdapter.h"

#include "ScriptableObjectAdapter.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/Skeleton.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

#include <cmath>
#include <memory>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Scripting::Adapters;

namespace {
/** Something that plays and that scripts can control. Positions are frames, or seconds for videos */
class Playback {
public:
    virtual ~Playback () = default;

    virtual void play () = 0;
    virtual void pause () = 0;
    [[nodiscard]] virtual bool isPlaying () const = 0;
    [[nodiscard]] virtual double getPosition () const = 0;
    virtual void setPosition (double position) = 0;
    [[nodiscard]] virtual double getRate () const = 0;
    virtual void setRate (double rate) = 0;
    [[nodiscard]] virtual double getDuration () const = 0;
    [[nodiscard]] virtual double getFrameCount () const { return 0.0; }
    [[nodiscard]] virtual double getFps () const { return 0.0; }
};

class TimelinePlayback final : public Playback {
public:
    explicit TimelinePlayback (Wallpapers::CScene::Timeline& timeline) :
	m_timeline (timeline), m_animation (*timeline.value->getAnimation ()) { }

    void play () override {
	if (m_animation.mode == AnimationMode::Single && m_timeline.position.frame >= m_animation.length) {
	    m_timeline.position.jump (0.0);
	}
	m_timeline.position.playing = true;
    }
    void pause () override { m_timeline.position.playing = false; }
    [[nodiscard]] bool isPlaying () const override { return m_timeline.position.playing; }
    [[nodiscard]] double getPosition () const override { return m_timeline.position.frame; }
    void setPosition (const double position) override { m_timeline.position.jump (position); }
    [[nodiscard]] double getRate () const override { return m_timeline.rate; }
    void setRate (const double rate) override { m_timeline.rate = rate; }
    [[nodiscard]] double getDuration () const override { return m_animation.durationSeconds (); }
    [[nodiscard]] double getFrameCount () const override { return m_animation.length; }
    [[nodiscard]] double getFps () const override { return m_animation.fps; }

private:
    Wallpapers::CScene::Timeline& m_timeline;
    const AnimationTimeline& m_animation;
};

class TexturePlayback final : public Playback {
public:
    explicit TexturePlayback (CRenderable& renderable) : m_renderable (renderable) { }

    void play () override { m_renderable.setAnimationPaused (false); }
    void pause () override { m_renderable.setAnimationPaused (true); }
    [[nodiscard]] bool isPlaying () const override { return !m_renderable.isAnimationPaused (); }
    [[nodiscard]] double getPosition () const override { return m_renderable.getAnimationFrame (); }
    void setPosition (const double position) override {
	m_renderable.setAnimationFrame (static_cast<uint32_t> (std::max (0.0, position)));
    }
    [[nodiscard]] double getRate () const override { return m_renderable.getAnimationRate (); }
    void setRate (const double rate) override { m_renderable.setAnimationRate (static_cast<float> (rate)); }
    [[nodiscard]] double getDuration () const override { return m_renderable.getAnimationTime (); }
    [[nodiscard]] double getFrameCount () const override { return m_renderable.getTexture ()->getFrames ().size (); }

private:
    CRenderable& m_renderable;
};

class PuppetLayerPlayback final : public Playback {
public:
    PuppetLayerPlayback (Skeleton& skeleton, const size_t index) : m_skeleton (skeleton), m_index (index) { }

    void play () override { m_skeleton.play (m_index); }
    void pause () override { m_skeleton.pause (m_index); }
    [[nodiscard]] bool isPlaying () const override { return m_skeleton.isPlaying (m_index); }
    [[nodiscard]] double getPosition () const override { return m_skeleton.getFrame (m_index); }
    void setPosition (const double position) override { m_skeleton.setFrame (m_index, static_cast<float> (position)); }
    [[nodiscard]] double getRate () const override {
	return m_skeleton.getLayers ()[m_index]->rate->value->getFloat ();
    }
    void setRate (const double rate) override {
	m_skeleton.getLayers ()[m_index]->rate->value->update (
	    static_cast<float> (rate), DynamicValue::UpdateSource::Script
	);
    }
    [[nodiscard]] double getDuration () const override {
	const double fps = this->getFps ();
	return fps > 0.0 ? this->getFrameCount () / fps : 0.0;
    }
    [[nodiscard]] double getFrameCount () const override {
	const auto* animation = m_skeleton.findAnimation (m_index);
	return animation != nullptr ? static_cast<double> (animation->tracks.front ().size () - 1) : 0.0;
    }
    [[nodiscard]] double getFps () const override {
	const auto* animation = m_skeleton.findAnimation (m_index);
	return animation != nullptr ? animation->fps : 0.0;
    }

private:
    Skeleton& m_skeleton;
    size_t m_index;
};

class VideoPlayback final : public Playback {
public:
    explicit VideoPlayback (WallpaperEngine::VideoPlayback::MPV::GLPlayer& player) : m_player (player) { }

    void play () override { m_player.clearPaused (); }
    void pause () override { m_player.setPaused (); }
    [[nodiscard]] bool isPlaying () const override { return !m_player.isPaused (); }
    [[nodiscard]] double getPosition () const override { return m_player.getTime (); }
    void setPosition (const double position) override { m_player.setTime (position); }
    [[nodiscard]] double getRate () const override { return m_player.getSpeed (); }
    void setRate (const double rate) override { m_player.setSpeed (rate); }
    [[nodiscard]] double getDuration () const override { return m_player.getDuration (); }

private:
    WallpaperEngine::VideoPlayback::MPV::GLPlayer& m_player;
};

enum Source { TimelineSource, TextureSource, PuppetSource, VideoSource };
// what everything given to scripts remembers. Objects are looked up again each time, scripts can keep these for longer
enum Bound { BoundLayer, BoundSource, BoundIndex, BoundCount };

WallpaperEngine::VideoPlayback::MPV::GLPlayer* videoOf (const CRenderable& renderable) {
    return renderable.getTexture () != nullptr ? renderable.getTexture ()->getPlayer () : nullptr;
}

std::unique_ptr<Playback> resolve (JSValueConst* bound) {
    auto* object = ScriptableObjectAdapter::extract (bound[BoundLayer]);
    const auto index = static_cast<size_t> (JS_VALUE_GET_INT (bound[BoundIndex]));

    if (object == nullptr) {
	return nullptr;
    }

    switch (JS_VALUE_GET_INT (bound[BoundSource])) {
	case TimelineSource:
	    {
		auto* timeline = object->getScene ().findTimeline (static_cast<int> (index));
		return timeline != nullptr ? std::make_unique<TimelinePlayback> (*timeline) : nullptr;
	    }
	case TextureSource:
	    return std::make_unique<TexturePlayback> (*object->as<CRenderable> ());
	case PuppetSource:
	    return std::make_unique<PuppetLayerPlayback> (*object->getSkeleton (), index);
	default:
	    {
		auto* player = videoOf (*object->as<CRenderable> ());
		return player != nullptr ? std::make_unique<VideoPlayback> (*player) : nullptr;
	    }
    }
}

enum Action {
    Play,
    Pause,
    Stop,
    IsPlaying,
    GetPosition,
    SetPosition,
    Ignore,
    GetRate,
    SetRate,
    Duration,
    FrameCount,
    Fps
};

JSValue control (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int action, JSValueConst* bound) {
    const auto playback = resolve (bound);
    double number = 0.0;

    // the layer is gone
    if (playback == nullptr) {
	return JS_UNDEFINED;
    }

    if (argc > 0 && JS_IsNumber (argv[0])) {
	JS_ToFloat64 (ctx, &number, argv[0]);
    }

    switch (action) {
	case Play:
	    playback->play ();
	    break;
	case Pause:
	    playback->pause ();
	    break;
	case Stop:
	    playback->pause ();
	    playback->setPosition (0.0);
	    break;
	case IsPlaying:
	    return JS_NewBool (ctx, playback->isPlaying ());
	case GetPosition:
	    return JS_NewFloat64 (ctx, playback->getPosition ());
	case SetPosition:
	    if (std::isfinite (number)) {
		playback->setPosition (number);
	    }
	    break;
	case GetRate:
	    return JS_NewFloat64 (ctx, playback->getRate ());
	case SetRate:
	    if (std::isfinite (number)) {
		playback->setRate (number);
	    }
	    break;
	case Duration:
	    return JS_NewFloat64 (ctx, playback->getDuration ());
	case FrameCount:
	    return JS_NewFloat64 (ctx, playback->getFrameCount ());
	case Fps:
	    return JS_NewFloat64 (ctx, playback->getFps ());
	default:
	    break;
    }

    return JS_UNDEFINED;
}

JSValue video_get_loop (JSContext* ctx, JSValueConst, int, JSValueConst*, int, JSValueConst* bound) {
    const auto* object = ScriptableObjectAdapter::extract (bound[BoundLayer]);
    const auto* player = object != nullptr ? videoOf (*object->as<CRenderable> ()) : nullptr;
    return JS_NewBool (ctx, player != nullptr && player->isRepeating ());
}

JSValue video_set_loop (JSContext* ctx, JSValueConst, int, JSValueConst* argv, int, JSValueConst* bound) {
    const auto* object = ScriptableObjectAdapter::extract (bound[BoundLayer]);
    if (auto* player = object != nullptr ? videoOf (*object->as<CRenderable> ()) : nullptr; player != nullptr) {
	player->setRepeat (JS_ToBool (ctx, argv[0]) != 0);
    }
    return JS_UNDEFINED;
}

void accessor (
    JSContext* ctx, JSValueConst object, const char* name, JSCFunctionData* get, JSCFunctionData* set,
    const int getMagic, const int setMagic, JSValueConst* bound
) {
    const JSAtom atom = JS_NewAtom (ctx, name);
    JS_DefinePropertyGetSet (
	ctx, object, atom, JS_NewCFunctionData (ctx, get, 0, getMagic, BoundCount, bound),
	JS_NewCFunctionData (ctx, set, 1, setMagic, BoundCount, bound), JS_PROP_ENUMERABLE
    );
    JS_FreeAtom (ctx, atom);
}

JSValue create (JSContext* ctx, JSValueConst layer, const Source source, const int index = 0) {
    const JSValue result = JS_NewObject (ctx);
    JSValueConst bound[] = { layer, JS_NewInt32 (ctx, source), JS_NewInt32 (ctx, index) };
    const auto method = [&] (const char* name, const Action action, const int length = 0) {
	JS_SetPropertyStr (ctx, result, name, JS_NewCFunctionData (ctx, control, length, action, BoundCount, bound));
    };
    const auto property = [&] (const char* name, const Action get, const Action set = Ignore) {
	accessor (ctx, result, name, control, control, get, set, bound);
    };

    method ("play", Play);
    method ("pause", Pause);
    method ("stop", Stop);
    method ("isPlaying", IsPlaying);
    property ("rate", GetRate, SetRate);
    property ("duration", Duration);

    if (source == VideoSource) {
	method ("getCurrentTime", GetPosition);
	method ("setCurrentTime", SetPosition, 1);
	accessor (ctx, result, "loop", video_get_loop, video_set_loop, 0, 0, bound);
	return result;
    }

    method ("getFrame", GetPosition);
    method ("setFrame", SetPosition, 1);
    property ("frameCount", FrameCount);

    if (source == TextureSource) {
	// continues together with the others that show the same texture, which is what they always do here
	method ("join", Ignore);
    } else {
	property ("fps", Fps);
    }

    return result;
}

JSValue
animation_layer_value (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic, JSValueConst* bound) {
    const auto* object = ScriptableObjectAdapter::extract (bound[BoundLayer]);

    if (object == nullptr) {
	return JS_UNDEFINED;
    }

    const auto& layer = *object->getSkeleton ()->getLayers ()[JS_VALUE_GET_INT (bound[BoundIndex])];
    const auto& engine = object->getScene ().getScriptEngine ();
    const bool blend = magic % 2 != 0;
    auto& value = *(blend ? layer.blend : layer.visible)->value;
    const auto kind
	= blend ? WallpaperEngine::Scripting::ValueKind::Number : WallpaperEngine::Scripting::ValueKind::Boolean;

    if (magic < 2) {
	return engine.dynamicToJs (value, kind);
    }
    if (argc > 0) {
	engine.jsToDynamic (argv[0], value, kind);
    }
    return JS_UNDEFINED;
}

JSValue animation_layer_ended (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* bound) {
    if (const auto* object = ScriptableObjectAdapter::extract (bound[BoundLayer]);
	object != nullptr && argc > 0 && JS_IsFunction (ctx, argv[0])) {
	object->getScene ().getScriptEngine ().addEndedCallback (
	    *object, JS_VALUE_GET_INT (bound[BoundIndex]), argv[0]
	);
    }
    return JS_UNDEFINED;
}

JSValue
animation_layer_timeline (JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* bound) {
    return find_timeline (
	ctx, bound[BoundLayer], argc, argv, { .animationLayer = JS_VALUE_GET_INT (bound[BoundIndex]) }
    );
}
}

JSValue WallpaperEngine::Scripting::Adapters::find_timeline (
    JSContext* ctx, JSValueConst layer, int argc, JSValueConst* argv, const Wallpapers::TimelinePlace& place
) {
    const auto* object = ScriptableObjectAdapter::extract (layer);

    if (object == nullptr) {
	return JS_NULL;
    }

    auto& scene = object->getScene ();
    Wallpapers::CScene::Timeline* timeline = nullptr;

    if (argc > 0 && JS_IsString (argv[0])) {
	const char* name = JS_ToCString (ctx, argv[0]);
	timeline = scene.findTimeline (*object, place, name != nullptr ? name : "");
	JS_FreeCString (ctx, name);
    } else if (
	const auto* module = scene.getScriptEngine ().getRunningModule ();
	module != nullptr && module->owner.object == object
    ) {
	timeline = scene.findTimeline (module->value);
    }

    if (timeline == nullptr) {
	return JS_NULL;
    }

    return give_timeline (ctx, layer, *timeline);
}

JSValue WallpaperEngine::Scripting::Adapters::give_timeline (
    JSContext* ctx, JSValueConst layer, Wallpapers::CScene::Timeline& timeline
) {
    const auto* object = ScriptableObjectAdapter::extract (layer);
    // those that share their pace are one for scripts
    const auto& leader = object->getScene ().getLeader (timeline);

    return JS_DupValue (ctx, object->getScene ().getScriptEngine ().getTimeline (*object, leader.id, [&] {
	const JSValue result = create (ctx, layer, TimelineSource, leader.id);
	JS_SetPropertyStr (ctx, result, "name", JS_NewString (ctx, leader.value->getAnimation ()->name.c_str ()));
	return result;
    }));
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_animation (
    JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv
) {
    return find_timeline (ctx, this_val, argc, argv);
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_texture_animation (
    JSContext* ctx, JSValueConst this_val, int, JSValueConst*
) {
    const auto* object = ScriptableObjectAdapter::extract (this_val);
    const auto texture = object != nullptr ? object->as<CRenderable> ()->getTexture () : nullptr;
    return texture != nullptr && texture->getFrames ().size () > 1 ? create (ctx, this_val, TextureSource) : JS_NULL;
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_video_texture (
    JSContext* ctx, JSValueConst this_val, int, JSValueConst*
) {
    const auto* object = ScriptableObjectAdapter::extract (this_val);
    return object != nullptr && videoOf (*object->as<CRenderable> ()) != nullptr ? create (ctx, this_val, VideoSource)
										 : JS_NULL;
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_animation_layer_count (
    JSContext* ctx, JSValueConst this_val, int, JSValueConst*
) {
    const auto* object = ScriptableObjectAdapter::extract (this_val);
    return JS_NewUint32 (
	ctx,
	object != nullptr && object->getSkeleton () != nullptr
	    ? static_cast<uint32_t> (object->getSkeleton ()->getLayers ().size ())
	    : 0
    );
}

JSValue WallpaperEngine::Scripting::Adapters::layer_get_animation_layer (
    JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv
) {
    const auto* object = ScriptableObjectAdapter::extract (this_val);

    if (object == nullptr || object->getSkeleton () == nullptr || argc < 1) {
	return JS_NULL;
    }

    const auto& layers = object->getSkeleton ()->getLayers ();
    int index = -1;

    if (JS_IsNumber (argv[0])) {
	JS_ToInt32 (ctx, &index, argv[0]);
    } else if (const char* name = JS_ToCString (ctx, argv[0]); name != nullptr) {
	for (size_t i = 0; index < 0 && i < layers.size (); i++) {
	    if (layers[i]->name == name) {
		index = static_cast<int> (i);
	    }
	}
	JS_FreeCString (ctx, name);
    }

    if (index < 0 || static_cast<size_t> (index) >= layers.size ()) {
	return JS_NULL;
    }

    return JS_DupValue (
	ctx,
	object->getScene ().getScriptEngine ().getPart (
	    { .object = const_cast<ScriptableObject*> (object), .animationLayer = index }
	)
    );
}

JSValue
WallpaperEngine::Scripting::Adapters::create_animation_layer (JSContext* ctx, JSValueConst layer, const int index) {
    const auto& layers = ScriptableObjectAdapter::extract (layer)->getSkeleton ()->getLayers ();
    const JSValue result = create (ctx, layer, PuppetSource, index);
    JSValueConst bound[] = { layer, JS_NewInt32 (ctx, PuppetSource), JS_NewInt32 (ctx, index) };
    JS_SetPropertyStr (ctx, result, "name", JS_NewString (ctx, layers[index]->name.c_str ()));
    accessor (ctx, result, "visible", animation_layer_value, animation_layer_value, 0, 2, bound);
    accessor (ctx, result, "blend", animation_layer_value, animation_layer_value, 1, 3, bound);
    JS_SetPropertyStr (
	ctx, result, "addEndedCallback", JS_NewCFunctionData (ctx, animation_layer_ended, 1, 0, BoundCount, bound)
    );
    JS_SetPropertyStr (
	ctx, result, "getAnimation", JS_NewCFunctionData (ctx, animation_layer_timeline, 1, 0, BoundCount, bound)
    );
    return result;
}
