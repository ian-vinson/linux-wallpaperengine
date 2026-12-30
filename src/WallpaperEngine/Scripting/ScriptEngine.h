#pragma once

#include "Adapters/VectorAdapter.h"
#include "ConsoleObject.h"
#include "EngineObject.h"
#include "InputObject.h"
#include "LocalStorageObject.h"
#include "Modules/ScriptModule.h"
#include "SceneObject.h"

#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "ScriptTypes.h"
#include "WallpaperEngine/Media/MediaSource.h"

namespace WallpaperEngine::Media {
class MediaSource;
}
extern "C" {
#include "quickjs.h"
}

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Scripting {
class ScriptableObject;

class ScriptPropertiesObject;
namespace Adapters {
    class ScriptableObjectAdapter;
    class Mat4Adapter;
    class Mat3Adapter;
}
using namespace WallpaperEngine::Data::Model;

class ScriptEngine {
public:
    using Owner = ScriptOwner;

    struct LoadedModule {
	DynamicValue& value;
	JSValue module;
	Owner owner;
	ValueKind kind;
	/** Whether it has functions for the events of the mouse */
	bool wantsCursor = false;
	/** Whether the pointer is over the layer */
	bool hovered = false;
    };
    struct JSObjectAdapters {
	std::unique_ptr<Adapters::VectorAdapter<4>> vec4;
	std::unique_ptr<Adapters::VectorAdapter<3>> vec3;
	std::unique_ptr<Adapters::VectorAdapter<2>> vec2;
	std::unique_ptr<Adapters::ScriptableObjectAdapter> object;
	std::unique_ptr<Adapters::Mat4Adapter> mat4;
	std::unique_ptr<Adapters::Mat3Adapter> mat3;
    };

    ~ScriptEngine ();
    ScriptEngine (Render::Wallpapers::CScene& scene, Media::MediaSource& mediaSource);
    ScriptEngine (const ScriptEngine&) = delete;
    ScriptEngine& operator= (const ScriptEngine&) = delete;

    JSRuntime* getRuntime () const { return m_runtime; }
    JSContext* getContext () const { return m_context; }
    JSValue getGlobalThis () const { return m_globalThis; }
    LoadedModule* getRunningModule () const { return m_runningModule; }
    JSValue dynamicToJs (const DynamicValue& value, ValueKind kind = ValueKind::Any) const;
    /** Changes nothing if it isn't what this kind of value takes, that's what the real program does */
    void jsToDynamic (JSValueConst val, DynamicValue& dst, ValueKind kind = ValueKind::Any) const;

    /**
     * Remembers the script of a value, if it has one. It doesn't run before the next runPendingInits (), so that all
     * layers exist by then: scripts look for others by name.
     */
    void queueScript (const std::string& name, DynamicValue& value, const Owner& owner, ValueKind kind);

    /** Same for the scripts on the settings of the scene, which go before those of all layers */
    void queueSceneScripts ();

    /**
     * Starts everything queued so far, in rounds: first all scripts run once, then all init (), then all
     * applyUserProperties () and mediaStatusChanged ()
     */
    void runPendingInits ();

    /**
     * Dispatches applyUserProperties() to every loaded script module with ONLY the changed
     * properties (not the full set — unlike the load-time call in runPendingInits(), which
     * intentionally sends everything as "changed"). No-op for scripts that don't export
     * applyUserProperties.
     */
    void notifyUserPropertiesChanged (const std::map<std::string, PropertySharedPtr>& changed);

    /**
     * Erases every property-script entry belonging to the given object from m_scriptModules,
     * freeing each entry's JS module value first. Must be called before the object itself is
     * deleted (as part of CScene::destroyObject()'s teardown) — tick() dereferences every
     * m_scriptModules entry's object reference unconditionally, every frame, so a stale entry
     * left behind would crash/UB on the very next tick() regardless of any JS-side reference.
     */
    void forgetObject (const ScriptableObject& object);

    /**
     * Runs a frame tick in the javascript engine. Dispatches any pending events,
     * timeouts, intervals AND calls any update() functions.
     */
    void tick ();

    /** The script that is running, for things that go on later. Give it to resumeScript () then */
    std::optional<ScriptKey> getRunningKey () const { return m_runningKey; }
    /** @return Whether the script still exists, thisLayer and thisObject are its own again if so */
    bool resumeScript (const std::optional<ScriptKey>& key);
    void leaveScript () { this->leaveModule (); }
    /** Calls a function that a script gave us, as that script. Nothing happens if the script is gone */
    void runCallback (const std::optional<ScriptKey>& key, JSValueConst callback);

    /** All options of the wallpaper with what they are set to now */
    JSValue buildUserPropertiesObject () const;

    /** The effect, material or puppet animation scripts get, always the same one for the same place */
    JSValue getPart (const Owner& owner);
    /** Same for a timeline of a layer, made by the given function the first time */
    JSValue getTimeline (const ScriptableObject& object, int id, const std::function<JSValue ()>& make);

    /** Calls a function of the running script every time the animation of a puppet reaches its end */
    void addEndedCallback (const ScriptableObject& object, size_t animationLayer, JSValueConst callback);

    /**
     * Notes that a script wants to open what the user chose for one of the wallpaper's shortcuts. Never opens anything
     *
     * @param name of the option
     * @return false if no click is being handled, or it has opened one already
     */
    bool openUserShortcut (const std::string& name);
    /** The names since the last call */
    std::vector<std::string> takeOpenedShortcuts () { return std::exchange (this->m_openedShortcuts, {}); }

    const SceneObject& getSceneObject () const { return *m_sceneObject; }
    const JSObjectAdapters& getAdapters () const { return m_adapters; }
    const Render::Wallpapers::CScene& getScene () const { return m_scene; }
    const std::map<std::string, std::unique_ptr<Modules::ScriptModule>>& getModules () const { return m_modules; }

private:
    JSValue call (JSValue module, int argc, JSValueConst argv[], const char* name);

    struct PendingScript {
	DynamicValue& value;
	Owner owner;
	ValueKind kind;
    };

    void loadScript (const ScriptKey& key, const PendingScript& script);
    int getOrder (const ScriptableObject& object);

    /** Makes it the running script and sets what thisLayer and thisObject are for it */
    void enterModule (const ScriptKey& key, LoadedModule& module);
    void leaveModule ();

    /** Calls a function of the script and frees its arguments. @return What it gave, undefined for errors */
    JSValue run (
	const ScriptKey& key, LoadedModule& module, const char* name, std::initializer_list<JSValue> arguments
    );
    JSValue run (const ScriptKey& key, LoadedModule& module, const char* name, JSValue argument) {
	return this->run (key, module, name, { argument });
    }
    /** Same for functions that give the value of the script a new one */
    void runForValue (const ScriptKey& key, LoadedModule& module, const char* name);
    /** These get an event before the value */
    void runForValue (const ScriptKey& key, LoadedModule& module, const char* name, JSValue event);
    void setValue (LoadedModule& module, JSValue result);

    void installBuiltins ();

    void notifyMediaUpdate (const Media::MediaSource::MediaInfo& media);

    void sendAnimationEvents ();

    // Cursor event dispatch, called once per tick().
    void dispatchCursorEvents ();

    /** The same for some of them */
    JSValue buildUserPropertiesObject (const std::map<std::string, PropertySharedPtr>& changed) const;

    JSRuntime* m_runtime = nullptr;
    JSContext* m_context = nullptr;
    JSValue m_globalThis;
    Render::Wallpapers::CScene& m_scene;
    std::unique_ptr<EngineObject> m_engineObject;
    std::unique_ptr<InputObject> m_inputObject;
    std::unique_ptr<SceneObject> m_sceneObject;
    std::unique_ptr<ConsoleObject> m_consoleObject;
    std::unique_ptr<ScriptPropertiesObject> m_scriptPropertiesObject;
    std::unique_ptr<LocalStorageObject> m_localStorageObject;

    std::map<std::string, std::unique_ptr<Modules::ScriptModule>> m_modules = {};
    std::map<ScriptKey, LoadedModule> m_scriptModules = {};
    std::map<ScriptKey, PendingScript> m_pendingScripts = {};
    /** Where layers come that aren't in the scene file */
    std::map<int, int> m_dynamicOrder = {};
    int m_lastDynamicOrder = 0;
    std::map<std::tuple<int, int, int, int>, JSValue> m_parts = {};

    struct EndedCallback {
	int layer;
	size_t animationLayer;
	std::optional<ScriptKey> script;
	JSValue callback;
	/** How often it had come to its end when we last looked */
	int ends;
    };
    void runEndedCallbacks ();
    std::vector<EndedCallback> m_endedCallbacks = {};

    std::optional<ScriptKey> m_runningKey = std::nullopt;
    LoadedModule* m_runningModule = nullptr;

    bool m_builtinsInstalled = false;
    Media::MediaSource& m_mediaSource;
    /** What scripts know about it */
    std::optional<Media::MediaSource::MediaInfo> m_lastMedia = std::nullopt;
    std::function<void ()> m_unregisterMediaUpdateCallback;
    std::function<void ()> m_unregisterAlbumArtUpdateCallback;

    bool m_cursorLeftDownLast = false;
    /** While scripts are told about a click that hasn't opened a shortcut yet */
    bool m_mayOpenShortcut = false;
    std::vector<std::string> m_openedShortcuts = {};
    glm::vec3 m_cursorWorldPositionLast = {};

    JSObjectAdapters m_adapters;
};
} // namespace WallpaperEngine::Scripting
