#pragma once

#include <utility>

#include <map>
#include <unordered_set>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Render/Beams.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Glow.h"
#include "WallpaperEngine/Render/Shadows.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Render/Lights.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

namespace WallpaperEngine::Render {
class Camera;
class CObject;
}

namespace WallpaperEngine::Render::Wallpapers {
using namespace WallpaperEngine::Data::Model;

/** Where on a layer the value of a timeline is, -1 is none. Scripts only find those of their own place by name */
struct TimelinePlace {
    int effect = -1;
    int material = -1;
    int animationLayer = -1;
    bool operator== (const TimelinePlace&) const = default;
};

class CScene final : public CWallpaper {
public:
    CScene (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext, const glm::ivec2& screenSize,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX = 0.0f,
	const float& offsetY = 0.0f, const float& contrast = 1.0f, const float& saturation = 1.0f,
	const glm::vec3& borderColour = { 0.0f, 0.0f, 0.0f }
    );

    ~CScene () override;

    [[nodiscard]] Scripting::ScriptEngine& getScriptEngine () const;
    [[nodiscard]] Camera& getCamera () const;

    [[nodiscard]] const Scene& getScene () const;

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] int getHeight () const override;
    [[nodiscard]] bool isMadeForScreen () const override;

    // Time accessors used by dynamic text layers (CText + ScriptEngine).
    // Read from the application-wide g_Time/g_TimeLast globals that other
    // renderers already consume via extern (e.g. CParticle).
    [[nodiscard]] float getTime () const;
    [[nodiscard]] float getDeltaTime () const;
    [[nodiscard]] float getFps () const;

    const glm::vec2* getMousePosition () const;
    const glm::vec2* getMousePositionLast () const;
    const glm::vec2* getMousePositionNormalized () const;
    [[nodiscard]] bool isParallaxEnabled () const;
    /** Where the parallax thinks the mouse is: the middle of the screen is 0, 0 and the lower right corner 0.5, 0.5 */
    [[nodiscard]] const glm::vec2& getParallaxMouse () const;
    /** The same for effects, with the influence of the mouse in it: from the lower left corner to the upper right one
     */
    [[nodiscard]] const glm::vec2* getParallaxPosition () const;
    /** What shines in this frame. Stays at the same address */
    [[nodiscard]] const Lights& getLights () const;
    /** From places in the scene to its framebuffer, for everything that has a depth */
    [[nodiscard]] glm::mat4 getViewProjection () const;
    /** Draws what can be seen of the light itself over everything that is there so far */
    void drawBeams (const LightState& light);
    void drawGlow ();
    /** @return Whether the glow is the one for what is brighter than white */
    [[nodiscard]] bool hasBrightGlow () const;

    /** What shaders get to know about the fog: where it starts, how far it goes, and the same for how dense it is */
    struct Fog {
	glm::vec4 distanceParams = {};
	glm::vec4 heightParams = {};
    };
    [[nodiscard]] const Fog& getFog () const { return this->m_fog; }

    /** Cursor position in WE world-space (top-left origin, Y-down), accounting for any active camera zoom/pan. */
    [[nodiscard]] glm::vec3 getCursorWorldPosition () const;
    /** Cursor position in WE scene-pixel space (top-left origin, Y-down), ignoring camera zoom/pan. */
    /** In pixels of the screen, from the upper left corner */
    [[nodiscard]] glm::vec2 getCursorScreenPosition () const;
    [[nodiscard]] glm::vec2 getScreenSize () const;
    [[nodiscard]] bool isCursorLeftDown () const;

    [[nodiscard]] const std::vector<CObject*>& getObjectsByRenderOrder () const;
    /** Draws the layers inside of a composition layer into its picture. The place turns the screen into that picture */
    void drawInside (const CObject& layer, const std::shared_ptr<const CFBO>& picture, const glm::mat4& place);
    /** @return Whether there's anything to draw for that */
    [[nodiscard]] bool hasInside (const CObject& layer) const;
    /** @return The picture of the composition layer that is drawn into at the moment, nullptr if it's the scene */
    [[nodiscard]] std::shared_ptr<const CFBO> getPicture () const;
    void setVolume (double volume) override;
    [[nodiscard]] const CObject* getObject (int id) const;

    /**
     * Adds a layer while the scene runs, on top of all others
     *
     * @param definition What scene.json would have for it, an id isn't needed
     * @return nullptr if it can't be made
     */
    Render::CObject* createLayer (Data::JSON::JSON definition);
    /** @return What the scene file or the script that made the layer has for it, null if there's nothing */
    [[nodiscard]] Data::JSON::JSON getDefinition (int id) const;

    /** @return the layer's current index in render order, or -1 if it isn't part of this scene. */
    [[nodiscard]] int getRenderOrderIndex (const CObject& object) const;

    /** Moves the layer to the given index in render order, clamping to the valid range. */
    void setRenderOrderIndex (CObject& object, int index);

    /**
     * Marks the given object id for deferred destruction — matches real Wallpaper Engine's own
     * documented removeLayer() semantics ("the layer will actually be removed in a deferred
     * manner"). The object remains fully alive/functional for the rest of the current tick();
     * actual teardown happens once, in processPendingDestructions(), right after tick() returns.
     * Internal name deliberately NOT "destroyLayer" — ScriptEngine::destroyLayer(ScriptLayerHandle)
     * already exists as a wholly unrelated mechanism (CText's per-object text-script sandboxes).
     * @return true if `id` resolved to a live object (and was marked); false if not found.
     */
    bool destroyObject (int id);
    /** @return Whether it's about to go, scripts don't find it anymore then */
    [[nodiscard]] bool isDestroyed (int id) const { return this->m_pendingDestruction.contains (id); }

    /**
     * Lets the timeline of a value run from now on, does nothing if it has none
     *
     * @param key What the value is called where it is
     */
    void queueAnimation (
	Data::Model::DynamicValue& value, CObject& object, const std::string& key, const TimelinePlace& place = {}
    );

    /** How far the timeline of a value is. Scripts can control it */
    struct Timeline {
	int id = 0;
	Data::Model::DynamicValue* value = nullptr;
	CObject* object = nullptr;
	std::string key = {};
	TimelinePlace place = {};
	Data::Model::AnimationPosition position = {};
	double rate = 1.0;
	/** The first frame shows where it begins, however long loading took */
	bool started = false;
    };

    /** These give nullptr if there is none */
    [[nodiscard]] Timeline* findTimeline (int id);
    /** By the name of the timeline or of the value */
    [[nodiscard]] Timeline* findTimeline (const CObject& object, const TimelinePlace& place, const std::string& name);
    [[nodiscard]] Timeline* findTimeline (const Data::Model::DynamicValue& value);
    /** By the name of the timeline, anywhere in the scene */
    [[nodiscard]] Timeline* findTimeline (const std::string& name);
    /** @return The timeline that sets the pace for this one, which is the same one unless it shares it with another */
    [[nodiscard]] Timeline& getLeader (Timeline& timeline);

    /** An event that an animation of a layer has passed */
    struct PassedEvent {
	const CObject* object = nullptr;
	Data::Model::AnimationEvent event;
    };
    /** @return The events since the last call */
    [[nodiscard]] std::vector<PassedEvent> takePassedEvents () { return std::exchange (this->m_passedEvents, {}); }

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    void updateMouse (const glm::ivec4& viewport);
    void updateParallax ();
    /** Looks through the camera placed in the scene, if there is one and it is switched on */
    void updateCamera ();
    void updateLights ();

    friend class CWallpaper;

private:
    Render::CObject* createObject (const Object& object);
    Render::CObject* dispatchObjectType (const Object& object);
    void addObjectToRenderOrder (const Object& object);
    void deleteObjects ();

    /** Drains m_pendingDestruction, actually tearing down each marked object. Called once per
     * frame from renderFrame(), immediately after tick() returns. */
    void processPendingDestructions ();

    /** Advances every registered single-mode Timeline Animation by this frame's delta time and
     * pushes the interpolated value via DynamicValue::update(..., UpdateSource::Animation).
     * Called once per frame from renderFrame(), alongside the existing scriptEngine tick(). */
    void tickAnimations ();

    /** Removes every animation entry belonging to the given object -- tickAnimations() derefs
     * every entry's object pointer unconditionally, every frame, so this must happen before the
     * object is deleted (same reasoning as ScriptEngine::forgetObject, called from the same
     * processPendingDestructions() cleanup step). */
    void forgetObjectAnimations (const CObject& object);

    std::unique_ptr<Scripting::ScriptEngine> m_scriptEngine;
    std::unique_ptr<Camera> m_camera;
    bool m_isMadeForScreen = false;
    std::vector<ObjectUniquePtr> m_dynamicObjectsData = {};
    int m_nextDynamicObjectId = -1000000;
    std::map<int, CObject*> m_objects = {};
    /** Object ids currently partway through createObject()'s dependency/parent walk -- lets a
     * scene-graph cycle (which closes before any of the recursive calls involved has returned,
     * so isn't yet in m_objects) be detected and broken instead of recursing forever. */
    std::unordered_set<int> m_objectsBeingResolved = {};
    std::vector<CObject*> m_objectsByRenderOrder = {};
    /** Everything that can be seen through from back to front, for 3D scenes that want that */
    std::vector<CObject*> m_objectsByDepth = {};
    void sortByDepth ();
    /** The layers inside of composition layers, which draw them into their own picture */
    std::map<const CObject*, std::vector<CObject*>> m_inside = {};
    void findInside ();
    /** Where everything meant for the scene ends up at the moment, empty for the scene itself */
    std::vector<std::shared_ptr<const CFBO>> m_pictures = {};
    std::unordered_set<int> m_pendingDestruction = {};
    std::vector<DynamicValue*> m_scriptedValues = {};
    std::vector<Timeline> m_timelines = {};
    int m_lastTimeline = 0;
    std::vector<PassedEvent> m_passedEvents = {};
    /** What scripts gave for the layers they made */
    std::map<int, Data::JSON::JSON> m_dynamicDefinitions = {};
    glm::vec2 m_mousePosition = {};
    glm::vec2 m_mousePositionLast = {};
    glm::vec2 m_mousePositionNormalized = {};
    glm::vec2 m_mouseFromMiddle = {};
    glm::vec2 m_mouseOnScreen = {};
    /** Whether the last picture was allowed to know where the mouse is */
    bool m_knewMouse = true;
    glm::vec2 m_parallaxMouse = {};
    glm::vec2 m_parallaxPosition = glm::vec2 (0.5f);
    Lights m_lights;
    /** Only there once a light needs it */
    std::unique_ptr<Beams> m_beams = nullptr;
    /** Only for scenes with bloom */
    std::unique_ptr<Glow> m_glow = nullptr;
    std::unique_ptr<Shadows> m_shadows = nullptr;
    /** How many points of every pixel are drawn */
    int m_samples = 1;
    void drawShadows ();
    Fog m_fog = {};
    void updateFog ();
    std::shared_ptr<const CFBO> _rt_4FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_8FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_Bloom = nullptr;
    std::shared_ptr<const CFBO> _rt_shadowAtlas = nullptr;
};
} // namespace WallpaperEngine::Render::Wallpaper
