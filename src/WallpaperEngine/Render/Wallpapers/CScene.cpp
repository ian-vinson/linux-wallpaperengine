#include "WallpaperEngine/Render/Objects/CCamera.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CLight.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CText.h"

#include "WallpaperEngine/Render/WallpaperState.h"

#include "CScene.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Maths.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"

#include <algorithm>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <map>
#include <ranges>
#include <set>

#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"

extern float g_Time;
extern float g_TimeLast;

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Render::Wallpapers;

CScene::CScene (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext, const glm::ivec2& screenSize,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX,
    const float& offsetY, const float& contrast, const float& saturation, const glm::vec3& borderColour
) :
    CWallpaper (
	wallpaper, context, audioContext, scalingMode, clampMode, offsetX, offsetY, contrast, saturation, borderColour
    ) {
    // caller should check this, if not a std::bad_cast is good to throw
    auto scene = wallpaper.as<Scene> ();

    // setup scripting engine
    this->m_scriptEngine = std::make_unique<Scripting::ScriptEngine> (*this, context.getMediaSource ());
    // setup the scene camera
    this->m_camera = std::make_unique<Camera> (*this, scene->camera);

    float width = scene->camera.projection.width;
    float height = scene->camera.projection.height;

    // detect size if the orthogonal project is auto
    if (scene->camera.projection.isAuto) {
	glm::vec2 maxExtent = { 0.0f, 0.0f };

	for (const auto& object : scene->objects) {
	    if (!object->is<Image> ()) {
		continue;
	    }

	    const auto* image = object->as<Image> ();
	    if (!image->origin || !image->origin->value) {
		continue;
	    }

	    // the lower left corner of the scene is 0, 0
	    const glm::vec2 corner = glm::vec2 (image->origin->value->getVec3 ()) + image->size / 2.0f;
	    maxExtent = glm::max (maxExtent, corner);
	}

	if (maxExtent.x > 0.0f && maxExtent.y > 0.0f) {
	    width = maxExtent.x;
	    height = maxExtent.y;
	} else {
	    width = screenSize.x;
	    height = screenSize.y;
	    this->m_isMadeForScreen = true;
	    sLog.debug ("Auto projection: falling back to screen resolution ", width, "x", height);
	}
    }

    // TODO: CONVERSION
    if (scene->camera.projection.hasOrthogonal) {
	this->m_camera->setOrthogonalProjection (width, height);
	// Only fall back to "cover" scaling when the user didn't explicitly
	// request a --scaling mode (i.e. it's still at the untouched CLI
	// default). Some fallback is genuinely needed here -- DefaultUVs's
	// own generic aspect-mismatch handling caused black screens/distortion
	// for ortho scenes on non-native resolutions (commit 1a8b7a9, e.g.
	// #3448290956, Subaru on 3440x1440) -- but forcing it unconditionally
	// (the bug this replaces) silently overrode every explicit
	// --scaling request for any orthogonal-projection scene.
	if (this->getState ().getTextureUVsScaling () == WallpaperState::TextureUVsScaling::DefaultUVs) {
	    this->setScalingMode (WallpaperState::TextureUVsScaling::ZoomFillUVs);
	}
    } else {
	// No orthogonalprojection block at all -- a genuinely 3D scene (Issue #55). Corpus-wide
	// scan (440/440 scene wallpapers) found perspectiveOverrideFov is never the deciding
	// signal in practice: every wallpaper that sets it also has orthogonalprojection present,
	// so the branch this replaces (gating perspective on perspectiveOverrideFov > 0) was dead
	// code -- real 3D scenes instead just use the scene's normal fov/nearz/farz fields, same
	// as every other camera-driven computation in this codebase. Confirmed zero regression
	// across the other 435 wallpapers (line-by-line pass/fail diff against baseline, not just
	// aggregate counts).
	const float fov = scene->camera.projection.fov->value->getFloat ();
	const float nearz = scene->camera.projection.nearz->value->getFloat ();
	const float farz = scene->camera.projection.farz->value->getFloat ();
	this->m_camera->setPerspectiveProjection (screenSize.x, screenSize.y, fov, nearz, farz);
	this->m_isMadeForScreen = true;
    }

    // it always fits, until the screen has another size. Then it covers that until it's loaded again
    if (this->m_isMadeForScreen) {
	this->setScalingMode (WallpaperState::TextureUVsScaling::ZoomFillUVs);
    }

    // measured: only both together keep what is brighter than white
    if (this->hasBrightGlow () && scene->camera.bloom.enabled->value->getBool ()) {
	this->setScreenFormat (TextureFormat_RGBA16161616f);
    }

    // setup framebuffers here as they're required for the scene setup
    this->setupFramebuffers ();
    const bool models
	= std::ranges::any_of (scene->objects, [] (const auto& object) { return object->template is<Model3D> (); });
    // measured: models make everything smooth, even hidden ones, and nothing is without them
    this->m_samples = models ? this->getContext ().getApp ().getContext ().settings.render.quality.samples : 1;
    if (!this->m_camera->isOrthogonal () || models) {
	std::const_pointer_cast<CFBO> (this->m_sceneFBO)->addDepthbuffer ();
    }

    const uint32_t sceneWidth = this->m_camera->getWidth ();
    const uint32_t sceneHeight = this->m_camera->getHeight ();

    this->_rt_shadowAtlas = this->create (
	"_rt_shadowAtlas", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth, sceneHeight },
	{ sceneWidth, sceneHeight }
    );
    this->alias ("_alias_lightCookie", "_rt_shadowAtlas");

    // measured: the scripts on the settings of a scene go before those of its layers
    this->m_scriptEngine->queueSceneScripts ();

    // create all objects based off their dependencies
    try {
	for (const auto& object : scene->objects) {
	    context.whileLoading ();
	    this->createObject (*object);
	}
    } catch (...) {
	// there's no destructor for what was never finished
	this->deleteObjects ();
	throw;
    }

    // copy over objects by render order
    for (const auto& object : scene->objects) {
	this->addObjectToRenderOrder (*object);
    }

    // Every object now exists AND is registered in render order — safe to run their scripts'
    // deferred init()/update() priming calls. Must happen after both loops above, not per-object
    // inside either: scripts commonly resolve other layers by name via
    // thisScene.getLayer("someName") in init(), and that lookup searches
    // getObjectsByRenderOrder() (SceneObject.cpp's get_layer), not the construction-order object
    // map — so this has to wait for the render-order loop too, not just construction.
    // measured: what is there from the start doesn't know what scripts are going to change
    for (auto* object : this->m_objectsByRenderOrder) {
	if (object->is<Objects::CParticle> ()
	    && object->as<Objects::CParticle> ()->getParticle ().visible->value->getBool ()) {
	    object->as<Objects::CParticle> ()->start ();
	}
    }

    this->m_scriptEngine->runPendingInits ();

    // shaders can ask for these, but no wallpaper is known to. See Glow for the real ones
    this->_rt_4FrameBuffer = this->create (
	"_rt_4FrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth / 4, sceneHeight / 4 },
	{ sceneWidth / 4, sceneHeight / 4 }
    );
    this->_rt_8FrameBuffer = this->create (
	"_rt_8FrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth / 8, sceneHeight / 8 },
	{ sceneWidth / 8, sceneHeight / 8 }
    );
    this->_rt_Bloom = this->create (
	"_rt_Bloom", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth / 8, sceneHeight / 8 },
	{ sceneWidth / 8, sceneHeight / 8 }
    );
}

CScene::~CScene () { this->deleteObjects (); }

void CScene::deleteObjects () {
    for (const auto& val : this->m_objects | std::views::values) {
	delete val;
    }

    this->m_objectsByRenderOrder.clear ();
    this->m_objects.clear ();
}

Render::CObject* CScene::createObject (const Object& object) {
    Render::CObject* renderObject = nullptr;

    // ensure the item is not loaded already
    if (const auto current = this->m_objects.find (object.id); current != this->m_objects.end ()) {
	return current->second;
    }

    // A cycle across dependency/parent links (e.g. object A depends on B, B's parent is A) would
    // otherwise recurse forever: an object is only added to m_objects (the check above) once its
    // ENTIRE dependency+parent chain has already resolved, so re-entering a cycle that closes
    // before any of those calls returns is invisible to that check. Track in-progress ids
    // separately to catch it here instead.
    if (!this->m_objectsBeingResolved.insert (object.id).second) {
	std::string resolving;
	for (const int id : this->m_objectsBeingResolved) {
	    resolving += std::to_string (id) + " ";
	}
	sLog.error (
	    "Scene graph cycle detected: object ", object.id,
	    " is already being resolved (dependency/parent cycle) -- currently resolving: [", resolving,
	    "] -- skipping this edge to break the cycle"
	);
	return nullptr;
    }

    struct ResolvingGuard {
	std::unordered_set<int>& set;
	int id;
	~ResolvingGuard () { set.erase (id); }
    } resolvingGuard { this->m_objectsBeingResolved, object.id };

    // check dependencies too!
    for (const auto& cur : object.dependencies) {
	// self-dependency is a possibility...
	if (cur == object.id) {
	    continue;
	}

	const auto dep
	    = std::ranges::find_if (this->getScene ().objects, [&cur] (const auto& o) { return o->id == cur; });

	if (dep != this->getScene ().objects.end ()) {
	    if (auto* created = this->createObject (**dep); created != nullptr && created->is<Objects::CImage> ()) {
		created->as<Objects::CImage> ()->setUsedByOthers ();
	    }
	}
    }

    // check if the item has any parent and also create it first
    if (object.parent.has_value ()) {
	int parentId = object.parent.value ();

	const auto dep = std::ranges::find_if (this->getScene ().objects, [&parentId] (const auto& o) {
	    return o->id == parentId;
	});

	if (dep == this->getScene ().objects.end ()) {
	    sLog.exception ("Cannot find parent ", parentId, " for object ", object.id);
	}

	this->createObject (**dep);
    }

    renderObject = this->dispatchObjectType (object);

    if (renderObject != nullptr) {
	this->m_objects.emplace (renderObject->getId (), renderObject);
    }

    return renderObject;
}

Render::CObject* CScene::dispatchObjectType (const Object& object) {
    Render::CObject* renderObject = nullptr;

    // the setup already has to know, and it can come before the layers that use this one
    const auto isUsedByOthers = [this, &object] {
	return std::ranges::any_of (this->getScene ().objects, [&object] (const auto& other) {
	    return other->id != object.id
		&& std::ranges::find (other->dependencies, object.id) != other->dependencies.end ();
	});
    };

    if (object.is<Image> ()) {
	auto* image = new Objects::CImage (*this, *object.as<Image> ());

	if (isUsedByOthers ()) {
	    image->setUsedByOthers ();
	}

	renderObject = image;
    } else if (object.is<Sound> ()) {
	renderObject = new Objects::CSound (*this, *object.as<Sound> ());
    } else if (object.is<Text> ()) {
	auto* text = new Objects::CText (*this, *object.as<Text> ());

	if (isUsedByOthers ()) {
	    text->setUsedByOthers ();
	}

	renderObject = text;
    } else if (object.is<Particle> ()) {
	const auto& particleData = *object.as<Particle> ();

	if (this->getContext ().getApp ().getContext ().settings.general.disableParticles == true) {
	    sLog.debug ("Ignoring particle system (disabled in settings): ", particleData.name);
	    return nullptr;
	}

	// CParticle's constructor unconditionally dereferences *particleData.material->material in
	// its member-initializer list (to build CRenderable's base), which can't contain a null
	// check of its own. A particle definition with a missing/malformed "material" reference
	// (e.g. MaterialParser::load() throwing, caught upstream in ObjectParser::parseParticle()
	// leaving this null) must be rejected here, before ever reaching that constructor.
	if (particleData.material == nullptr || particleData.material->material == nullptr) {
	    sLog.error ("Particle system has no valid material, skipping: ", particleData.name);
	    return nullptr;
	}

	renderObject = new Objects::CParticle (*this, particleData);
    } else if (object.is<Model3D> ()) {
	renderObject = new Objects::CModel (*this, *object.as<Model3D> ());
    } else if (object.is<CameraObject> ()) {
	renderObject = new Objects::CCamera (*this, *object.as<CameraObject> ());
    } else if (object.is<LightObject> ()) {
	renderObject = new Objects::CLight (*this, *object.as<LightObject> ());
    } else {
	// groups and everything not supported yet: their scripts and timelines still have to run
	renderObject = new Scripting::ScriptableObject (*this, object);
    }

    // Every registerProperty() call across this object's full constructor chain (base
    // ScriptableObject ctor, then the derived class's own ctor body) has now run, so whichever
    // registration won each property name is final -- safe to queue scripts now, before this
    // object's own setup() runs.
    if (renderObject->is<Scripting::ScriptableObject> ()) {
	renderObject->as<Scripting::ScriptableObject> ()->finalizeProperties ();
    }

    try {
	renderObject->setup ();
    } catch (const std::exception& e) {
	sLog.error ("Failed to setup object ", object.id, ": ", e.what ());
	if (renderObject->is<Scripting::ScriptableObject> ()) {
	    this->getScriptEngine ().forgetObject (*renderObject->as<Scripting::ScriptableObject> ());
	}
	this->forgetObjectAnimations (*renderObject);
	delete renderObject;
	renderObject = nullptr;
    }

    return renderObject;
}

void CScene::addObjectToRenderOrder (const Object& object) {
    const auto obj = this->m_objects.find (object.id);

    // ignores not created objects like particle systems
    if (obj == this->m_objects.end ()) {
	return;
    }

    // take into account any dependency first
    for (const auto& dep : object.dependencies) {
	// self-dependency is possible
	if (dep == object.id) {
	    continue;
	}

	// add the dependency to the list if it's created
	auto depIt = std::ranges::find_if (this->getScene ().objects, [&dep] (const auto& o) { return o->id == dep; });

	if (depIt != this->getScene ().objects.end ()) {
	    // visible ones stay where they are, or they'd be hidden by layers that belong behind them. The one that
	    // uses the picture has the one of the last frame then
	    const auto& dependency = **depIt;
	    const bool isVisibleImage = dependency.is<Image> () && dependency.as<Image> ()->visible->value->getBool ();
	    const bool isVisibleText = dependency.is<Text> () && dependency.as<Text> ()->visible->value->getBool ();

	    if (!isVisibleImage && !isVisibleText) {
		this->addObjectToRenderOrder (dependency);
	    }
	} else {
	    sLog.error ("Cannot find dependency ", dep, " for object ", object.id);
	}
    }

    // ensure we're added only once to the render list
    const auto renderIt = std::ranges::find_if (this->m_objectsByRenderOrder, [&object] (const auto& o) {
	return o->getId () == object.id;
    });

    if (renderIt == this->m_objectsByRenderOrder.end ()) {
	this->m_objectsByRenderOrder.emplace_back (obj->second);
    }
}

Render::CObject* CScene::createLayer (Data::JSON::JSON definition) {
    const int id = this->m_nextDynamicObjectId--;

    this->m_dynamicDefinitions.emplace (id, definition);
    definition["id"] = id;
    if (!definition.contains ("name") || !definition["name"].is_string ()) {
	definition["name"] = "";
    }

    ObjectUniquePtr data;

    try {
	data = ObjectParser::parse (definition, this->getScene ().project);

	// the real program gives an empty layer for a missing model
	if (data == nullptr) {
	    definition.erase ("image");
	    definition.erase ("particle");
	    definition.erase ("text");
	    data = ObjectParser::parse (definition, this->getScene ().project);
	}
    } catch (const std::exception& e) {
	sLog.error ("Cannot create the layer a script wants: ", e.what ());
	return nullptr;
    }

    // measured in the real program, a solid layer would fill the scene otherwise
    if (auto* image = data->is<Image> () ? data->as<Image> () : nullptr;
	image != nullptr && image->model->solidlayer && !image->isEmpty && image->size == glm::vec2 (0.0f)) {
	image->size = glm::vec2 (1.0f);
    }

    Render::CObject* object = this->createObject (*data);

    if (object == nullptr) {
	return nullptr;
    }

    this->m_dynamicObjectsData.push_back (std::move (data));
    this->m_objectsByRenderOrder.push_back (object);

    return object;
}

Data::JSON::JSON CScene::getDefinition (const int id) const {
    if (const auto it = this->m_dynamicDefinitions.find (id); it != this->m_dynamicDefinitions.end ()) {
	return it->second;
    }

    // hardly any script wants these, so they aren't kept
    const auto& scene = this->getScene ();
    const auto file = Data::JSON::parseLenient (scene.project.assetLocator->readString (scene.filename));

    for (const auto& object : file.at ("objects")) {
	if (const auto it = object.find ("id"); it != object.end () && it->is_number () && it->get<int> () == id) {
	    return object;
	}
    }

    return nullptr;
}

int CScene::getRenderOrderIndex (const CObject& object) const {
    const auto it = std::ranges::find (this->m_objectsByRenderOrder, &object);

    if (it == this->m_objectsByRenderOrder.end ()) {
	return -1;
    }

    return static_cast<int> (std::distance (this->m_objectsByRenderOrder.begin (), it));
}

void CScene::setRenderOrderIndex (CObject& object, int index) {
    const auto it = std::ranges::find (this->m_objectsByRenderOrder, &object);

    if (it == this->m_objectsByRenderOrder.end ()) {
	return;
    }

    this->m_objectsByRenderOrder.erase (it);

    index = std::clamp (index, 0, static_cast<int> (this->m_objectsByRenderOrder.size ()));
    this->m_objectsByRenderOrder.insert (this->m_objectsByRenderOrder.begin () + index, &object);
}

bool CScene::destroyObject (int id) {
    if (this->m_pendingDestruction.contains (id)) {
	return true; // already marked, dedupe repeat calls in the same frame
    }

    if (!this->m_objects.contains (id)) {
	return false;
    }

    this->m_pendingDestruction.insert (id);
    return true;
}

void CScene::processPendingDestructions () {
    if (this->m_pendingDestruction.empty ()) {
	return;
    }

    // Snapshot-and-clear rather than iterate m_pendingDestruction directly: nothing currently
    // marks further objects for destruction from within this loop, but this keeps the same
    // "drain what's here, don't get confused by concurrent mutation" shape as
    // ScriptEngine::runPendingInits()'s own snapshot-and-clear, for the same reason (defensive
    // against a future destructor path that itself calls destroyObject() on something else).
    const auto ids = std::move (this->m_pendingDestruction);
    this->m_pendingDestruction.clear ();

    for (const int id : ids) {
	const auto it = this->m_objects.find (id);

	if (it == this->m_objects.end ()) {
	    continue; // already gone somehow — nothing to do
	}

	CObject* object = it->second;

	// (b) Forget this object's property-scripts BEFORE deleting it — tick() dereferences
	// every m_scriptModules entry's object reference unconditionally, every frame, so a
	// stale entry left behind would crash/UB on the very next tick(), independent of any
	// JS-side reference to the object.
	if (object->is<Scripting::ScriptableObject> ()) {
	    this->getScriptEngine ().forgetObject (*object->as<Scripting::ScriptableObject> ());
	}

	this->forgetObjectAnimations (*object);

	// (c) Remove from both containers that let anything else find this object by id or by
	// render-order scan (getLayer/getLayerByID/enumerateLayers/getChildren/getParent/
	// getObject all go through one of these two).
	this->m_objects.erase (it);
	this->m_dynamicDefinitions.erase (id);

	if (const auto renderIt = std::ranges::find (this->m_objectsByRenderOrder, object);
	    renderIt != this->m_objectsByRenderOrder.end ()) {
	    this->m_objectsByRenderOrder.erase (renderIt);
	}

	// (d) Drop this scene's own FBOProvider references to any scene-level FBOs this object
	// registered — currently only CImage does this (its own main/sub composite FBOs,
	// registered via scene.create() in its constructor as "_rt_imageLayerComposite_<id>_a"/
	// "_b"). Without this, this scene's own FBOProvider::m_fbos map would keep an
	// independent shared_ptr<CFBO> alive forever, leaking the GPU texture even after the
	// CImage itself is deleted below.
	if (object->is<Objects::CImage> () || object->is<Objects::CText> ()) {
	    const std::string base = "_rt_imageLayerComposite_" + std::to_string (object->getId ());
	    this->remove (base + "_a");
	    this->remove (base + "_b");
	}

	// (e) Finally, delete the object itself. Its own destructor cascade already does the
	// right thing (CText's script handle via ScriptEngine::destroyLayer(), CSound's
	// AudioStreams via stop(), CImage's VBOs/passes/own FBO shared_ptr members, GL cleanup)
	// — no changes needed there.
	delete object;
	std::erase_if (this->m_dynamicObjectsData, [id] (const auto& data) { return data->id == id; });
    }
}

void CScene::queueAnimation (DynamicValue& value, CObject& object, const std::string& key, const TimelinePlace& place) {
    const auto& animation = value.getAnimation ();

    // the same constant can be used by more than one pass
    if (!animation.has_value () || animation->mode == AnimationMode::Unknown || this->findTimeline (value) != nullptr) {
	return;
    }

    this->m_timelines.push_back (
	{ .id = ++this->m_lastTimeline,
	  .value = &value,
	  .object = &object,
	  .key = key,
	  .place = place,
	  .position = { .playing = !animation->startPaused } }
    );
}

CScene::Timeline* CScene::findTimeline (const int id) {
    const auto it = std::ranges::find (this->m_timelines, id, &Timeline::id);
    return it != this->m_timelines.end () ? &*it : nullptr;
}

CScene::Timeline* CScene::findTimeline (const CObject& object, const TimelinePlace& place, const std::string& name) {
    const auto find = [&] (const auto& isMeant) {
	const auto it = std::ranges::find_if (this->m_timelines, [&] (const Timeline& timeline) {
	    return timeline.object == &object && timeline.place == place && isMeant (timeline);
	});
	return it != this->m_timelines.end () ? &*it : nullptr;
    };

    auto* named = find ([&] (const Timeline& timeline) { return timeline.value->getAnimation ()->name == name; });
    return named != nullptr ? named : find ([&] (const Timeline& timeline) { return timeline.key == name; });
}

CScene::Timeline* CScene::findTimeline (const DynamicValue& value) {
    const auto it = std::ranges::find (this->m_timelines, &value, &Timeline::value);
    return it != this->m_timelines.end () ? &*it : nullptr;
}

CScene::Timeline* CScene::findTimeline (const std::string& name) {
    const auto it = std::ranges::find_if (this->m_timelines, [&] (const Timeline& timeline) {
	return timeline.value->getAnimation ()->name == name;
    });
    return it != this->m_timelines.end () ? &*it : nullptr;
}

CScene::Timeline& CScene::getLeader (Timeline& timeline) {
    const std::string& parent = timeline.value->getAnimation ()->parent;

    if (parent.empty ()) {
	return timeline;
    }

    const auto it = std::ranges::find_if (this->m_timelines, [&] (const Timeline& other) {
	return other.object == timeline.object && other.place == timeline.place && other.key == parent;
    });
    return it != this->m_timelines.end () ? *it : timeline;
}

void CScene::tickAnimations () {
    const auto delta = static_cast<double> (g_Time - g_TimeLast);

    for (auto& timeline : this->m_timelines) {
	if (&this->getLeader (timeline) != &timeline) {
	    continue;
	}

	const auto& animation = *timeline.value->getAnimation ();
	const double frames = std::exchange (timeline.started, true) ? delta * timeline.rate * animation.fps : 0.0;
	for (auto& event : timeline.position.advance (frames, animation.mode, animation.length, animation.events)) {
	    this->m_passedEvents.push_back ({ .object = timeline.object, .event = std::move (event) });
	}
    }

    for (const auto& [id, object] : this->m_objects) {
	auto* layer = dynamic_cast<Scripting::ScriptableObject*> (object);
	if (auto* skeleton = object->getSkeleton (); skeleton != nullptr && layer != nullptr) {
	    for (auto& event : skeleton->advance (static_cast<float> (delta))) {
		this->m_passedEvents.push_back ({ .object = layer, .event = std::move (event) });
	    }
	}
    }

    for (auto& timeline : this->m_timelines) {
	auto& value = *timeline.value;
	const auto& animation = *value.getAnimation ();
	auto& leader = this->getLeader (timeline);

	// measured in the real program: the value is set again in every frame, even after the end. What a script wrote
	// there only lasts for one frame
	const glm::vec4 result
	    = animation.evaluateFrame (leader.position.frame, leader.value->getAnimation ()->wrapAt ());

	// only as many components as there are, anything else would change the type of the value
	switch (animation.channels.size ()) {
	    case 0:
		break;
	    case 1:
		value.update (result.x, DynamicValue::UpdateSource::Animation);
		break;
	    case 2:
		value.update (glm::vec2 (result), DynamicValue::UpdateSource::Animation);
		break;
	    case 3:
		// colors have an alpha that isn't animated
		if (value.getType () == DynamicValue::Vec4) {
		    value.update (
			glm::vec4 (glm::vec3 (result), value.getVec4 ().a), DynamicValue::UpdateSource::Animation
		    );
		} else {
		    value.update (glm::vec3 (result), DynamicValue::UpdateSource::Animation);
		}
		break;
	    default:
		value.update (result, DynamicValue::UpdateSource::Animation);
		break;
	}
    }
}

void CScene::forgetObjectAnimations (const CObject& object) {
    std::erase_if (this->m_timelines, [&object] (const Timeline& timeline) { return timeline.object == &object; });
    std::erase_if (this->m_passedEvents, [&object] (const PassedEvent& passed) { return passed.object == &object; });
}

ScriptEngine& CScene::getScriptEngine () const { return *this->m_scriptEngine; }
Camera& CScene::getCamera () const { return *this->m_camera; }

glm::vec3 CScene::getCursorWorldPosition () const {
    const glm::mat4 mvp = this->m_camera->getProjection () * this->m_camera->getLookAt ();

    // measured: in 3D scenes it's as far away as anything can be seen
    if (!this->m_camera->isOrthogonal ()) {
	return Camera::seenAt (mvp, this->m_mousePositionNormalized);
    }

    const glm::mat4 inverseMvp = glm::inverse (mvp);

    // m_mousePositionNormalized is already 0..1 in OpenGL convention (0=bottom/left, 1=top/right),
    // matching the GL-centered, Y-up space the projection/lookAt matrices operate in.
    glm::vec4 clip (
	this->m_mousePositionNormalized.x * 2.0f - 1.0f, this->m_mousePositionNormalized.y * 2.0f - 1.0f, 0.0f, 1.0f
    );

    glm::vec4 world = inverseMvp * clip;

    if (world.w != 0.0f) {
	world /= world.w;
    }

    const float width = this->m_camera->getWidth ();
    const float height = this->m_camera->getHeight ();

    // GL-centered (Y-up) -> WE-space (top-left origin, Y-down), same convention as
    // Camera::applyObjectCamera and CImage::updateScenePosition.
    // measured: rounding keeps the real program from ever saying that the mouse is exactly in the middle. Scripts
    // divide by how far away something is, and what they move would be gone
    return { world.x + width / 2.0f, std::nextafter (height / 2.0f - world.y, 0.0f), 0.0f };
}

glm::vec2 CScene::getCursorScreenPosition () const { return this->m_mouseOnScreen * this->getScreenSize (); }

glm::vec2 CScene::getScreenSize () const {
    const auto& state = this->getState ();

    if (state.getViewportWidth () <= 0 || state.getViewportHeight () <= 0) {
	return { this->getWidth (), this->getHeight () };
    }
    return { state.getViewportWidth (), state.getViewportHeight () };
}

bool CScene::isCursorLeftDown () const {
    return this->reactsToMouse ()
	&& this->getContext ().getInputContext ().getMouseInput ().leftClick () == Input::MouseClickStatus::Clicked;
}

void CScene::renderFrame (const glm::ivec4& viewport) {
    // ensure the virtual mouse position is up to date
    this->updateMouse (viewport);

    this->updateParallax ();

    // scripts get what the timelines give, and have the last word
    this->tickAnimations ();
    this->getScriptEngine ().tick ();

    // Actually tear down anything thisScene.destroyLayer() marked during the tick just above —
    // deliberately after tick() (every script this frame, including the one that called
    // destroyLayer() on itself or another object, has already run against fully-alive state) and
    // before anything below that iterates m_objectsByRenderOrder.
    this->processPendingDestructions ();

    this->updateCamera ();
    this->updateLights ();
    this->updateFog ();

    // update main textures for images
    for (const auto& cur : this->m_objectsByRenderOrder) {
	if (!cur->is<Objects::CImage> ()) {
	    continue;
	}

	const Objects::CImage* image = cur->as<Objects::CImage> ();

#if !NDEBUG
	const std::string message = "Updating texture " + image->getImage ().model->filename;

	glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, message.c_str ());
#endif

	image->getTexture ()->update ();

#if !NDEBUG
	glPopDebugGroup ();
#endif
    }

    // Video-backed textures referenced only as effect/material inputs (e.g. day/night blend
    // textures) aren't anyone's "main" texture, so the per-object loop above never reaches them —
    // update() every cached texture too so they actually decode. Cheap no-op for anything that
    // isn't video-backed (CFBO/AlbumTexture's update() are empty), and harmless to call twice on
    // an object's own main texture (already updated above) since it just re-renders the current
    // frame.
    this->getContext ().updateAllTextures ();

    this->drawShadows ();

    // bind the vertex array
    glBindVertexArray (this->m_vaoBuffer);
    const auto scenePicture = std::const_pointer_cast<CFBO> (this->m_sceneFBO);
    scenePicture->beginSamples (this->m_samples);
    // use the scene's framebuffer by default
    glBindFramebuffer (GL_FRAMEBUFFER, this->getWallpaperFramebuffer ());
    // ensure we render over the whole framebuffer
    glViewport (0, 0, this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());

    // the color belongs to the whole context, which can have other wallpapers too
    const glm::vec3 clearColor = this->getScene ().colors.clear->value->getVec3 ();
    glClearColor (clearColor.r, clearColor.g, clearColor.b, 1.0f);
    // this is also what allows clearing the depth
    glDepthMask (true);
    glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
    const auto wanted = [&debug] (const CObject* object) {
	return (!debug.objectFilter.has_value () || object->getId () == debug.objectFilter.value ())
	    && std::ranges::find (debug.skipObjects, object->getId ()) == debug.skipObjects.end ();
    };

    const bool sorted = !this->m_camera->isOrthogonal () && this->getScene ().transparentSorting->value->getBool ();
    if (sorted) {
	// measured: only models can be opaque, they come first and in the usual order
	for (auto* object : this->m_objectsByRenderOrder | std::views::filter (wanted)) {
	    if (object->is<Objects::CModel> ()) {
		object->as<Objects::CModel> ()->renderOpaque ();
	    }
	}
	this->sortByDepth ();
	for (auto* object : this->m_objectsByDepth | std::views::filter (wanted)) {
	    if (object->is<Objects::CModel> ()) {
		object->as<Objects::CModel> ()->renderTransparent ();
	    } else {
		object->render ();
	    }
	}
    } else {
	this->findInside ();
	std::set<const CObject*> inside;
	for (const auto& [layer, objects] : this->m_inside) {
	    inside.insert (objects.begin (), objects.end ());
	}
	for (auto* object : this->m_objectsByRenderOrder | std::views::filter (wanted)) {
	    if (!inside.contains (object)) {
		object->render ();
	    }
	}
    }
    scenePicture->endSamples ();
    this->keepPreviousFrame ();
    // it counts as an object with this number, so it can be left out like all others
    constexpr int bloomId = -1;
    if (this->getContext ().getApp ().getContext ().settings.render.quality.glow != Application::GlowLevel::Off
	&& this->getScene ().camera.bloom.enabled->value->getBool ()
	&& (!debug.objectFilter.has_value () || debug.objectFilter.value () == bloomId)
	&& std::ranges::find (debug.skipObjects, bloomId) == debug.skipObjects.end ()) {
	this->drawGlow ();
    }
}

bool CScene::hasBrightGlow () const {
    return this->getScene ().camera.bloom.hdr
	&& this->getContext ().getApp ().getContext ().settings.render.quality.glow == Application::GlowLevel::Bright;
}

void CScene::drawGlow () {
    if (this->m_glow == nullptr) {
	this->m_glow = std::make_unique<Glow> ();
    }

    const auto& bloom = this->getScene ().camera.bloom;
    const glm::ivec2 screen = this->getSizeOnScreen ();
    const glm::vec3 tint = bloom.tint->value->getVec3 ();

    if (!this->hasBrightGlow ()) {
	this->m_glow->drawPlain (
	    bloom.strength->value->getFloat (), bloom.threshold->value->getFloat (), tint, *this->m_sceneFBO, screen
	);
	return;
    }
    this->m_glow->draw (
	{ .strength = bloom.hdrStrength->value->getFloat (),
	  .threshold = bloom.hdrThreshold->value->getFloat (),
	  .feather = bloom.hdrFeather->value->getFloat (),
	  .scatter = bloom.hdrScatter->value->getFloat (),
	  .iterations = bloom.hdrIterations->value->getInt (),
	  .tint = tint },
	*this->m_sceneFBO, screen
    );
}

glm::mat4 CScene::getViewProjection () const {
    const glm::mat4 view = this->m_camera->getProjection () * this->m_camera->getLookAt ();
    if (!this->m_camera->isOrthogonal ()) {
	return view;
    }
    // flat scenes count from the lower left corner, but are drawn from the middle and upside down
    return view
	* glm::translate (
	       glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f)),
	       glm::vec3 (-this->m_camera->getWidth () / 2.0f, -this->m_camera->getHeight () / 2.0f, 0.0f)
	);
}

void CScene::drawBeams (const LightState& light) {
    if (this->m_beams == nullptr) {
	this->m_beams = std::make_unique<Beams> ();
    }
    this->m_beams->draw (light, *this->m_sceneFBO, this->getViewProjection (), this->m_camera->isOrthogonal ());
}

void CScene::drawShadows () {
    // where they are in a flat scene wasn't measured
    if (this->m_lights.shadowCasters.empty () || this->m_camera->isOrthogonal ()) {
	return;
    }
    if (this->m_shadows == nullptr) {
	this->m_shadows = std::make_unique<Shadows> ();
    }

    std::vector<Objects::CModel*> models;
    for (auto* object : this->m_objectsByRenderOrder) {
	if (object->is<Objects::CModel> ()) {
	    models.push_back (object->as<Objects::CModel> ());
	    models.back ()->prepare ();
	}
    }

    this->m_shadows->begin (static_cast<int> (this->m_lights.shadowCasters.size ()) * Lights::Cascades);
    int square = 0;
    for (const auto& light : this->m_lights.shadowCasters) {
	for (const auto& projection : Shadows::project (light, this->m_camera->getLookAt ())) {
	    this->m_lights.shadowProjections[square] = projection;
	    this->m_shadows->aim (projection, square++);
	    for (const auto* model : models) {
		model->renderShadow (*this->m_shadows);
	    }
	}
    }
    this->m_shadows->end ();
}

void CScene::findInside () {
    this->m_inside.clear ();

    const auto holds = [] (const CObject* object) {
	return object->is<Objects::CImage> () && object->as<Objects::CImage> ()->canHoldLayers ();
    };
    if (!this->m_camera->isOrthogonal () || std::ranges::none_of (this->m_objectsByRenderOrder, holds)) {
	return;
    }

    constexpr int maxDepth = 32;
    for (auto* object : this->m_objectsByRenderOrder) {
	const CObject* outer = object;
	for (int depth = 0; depth < maxDepth && outer->getObject ().parent.has_value (); depth++) {
	    outer = this->getObject (*outer->getObject ().parent);
	    if (outer == nullptr) {
		break;
	    }
	    if (holds (outer)) {
		this->m_inside[outer].push_back (object);
		break;
	    }
	}
    }
}

bool CScene::hasInside (const CObject& layer) const { return this->m_inside.contains (&layer); }

std::shared_ptr<const CFBO> CScene::getPicture () const {
    return this->m_pictures.empty () ? nullptr : this->m_pictures.back ();
}

void CScene::drawInside (const CObject& layer, const std::shared_ptr<const CFBO>& picture, const glm::mat4& place) {
    const auto inside = this->m_inside.find (&layer);
    if (inside == this->m_inside.end ()) {
	return;
    }

    this->m_pictures.push_back (picture);
    this->m_camera->pushPicture (place);
    for (auto* object : inside->second) {
	// not everything chooses where it draws to by itself
	glBindFramebuffer (GL_FRAMEBUFFER, picture->getFramebuffer ());
	glViewport (0, 0, picture->getRealWidth (), picture->getRealHeight ());
	glColorMask (true, true, true, true);
	object->render ();
    }
    this->m_camera->popPicture ();
    this->m_pictures.pop_back ();
}

void CScene::sortByDepth () {
    this->m_objectsByDepth.clear ();
    std::map<const CObject*, float> depths;

    for (auto* object : this->m_objectsByRenderOrder) {
	if (object->is<Objects::CModel> () && !object->as<Objects::CModel> ()->hasTransparentParts ()) {
	    continue;
	}
	// those that cover the screen have no place, what they cover has to be there already
	const auto* image = object->is<Objects::CImage> () ? object->as<Objects::CImage> () : nullptr;
	const bool covers = image != nullptr && image->getImage ().model->fullscreen;
	const glm::vec4 place = this->m_camera->getLookAt () * glm::vec4 (object->getPlace (), 1.0f);
	depths.emplace (object, covers ? std::numeric_limits<float>::max () : place.z);
	this->m_objectsByDepth.push_back (object);
    }
    // the camera looks along the negative z axis
    std::ranges::stable_sort (this->m_objectsByDepth, {}, [&depths] (const CObject* object) {
	return depths.at (object);
    });
}

void CScene::updateCamera () {
    const auto uvs = this->getState ().getTextureUVs ();
    this->m_camera->setVisibleHeight (std::clamp (std::abs (uvs.vend - uvs.vstart), 0.01f, 1.0f));

    const auto& shake = this->getScene ().camera.shake;
    if (shake.enabled->value->getBool ()) {
	const bool flat = this->m_camera->isOrthogonal ();
	const glm::vec3 direction
	    = Maths::cameraShake (g_Time, shake.speed->value->getFloat (), shake.roughness->value->getFloat (), flat);
	// a percent of the height of a flat scene, a tenth of a unit in a 3D one
	this->m_camera->setShake (
	    direction * shake.amplitude->value->getFloat () * (flat ? 0.01f * this->m_camera->getHeight () : 0.1f)
	);
    } else {
	this->m_camera->setShake (glm::vec3 (0.0f));
    }

    // the last visible one counts, so a camera that's switched on goes before one that's always there
    for (auto* object : this->m_objectsByRenderOrder | std::views::reverse) {
	auto* camera = object->is<Objects::CCamera> () ? object->as<Objects::CCamera> () : nullptr;
	if (camera != nullptr && camera->isActive ()) {
	    camera->apply ();
	    return;
	}
    }
    this->m_camera->resetView ();
}

void CScene::updateLights () {
    this->m_lights.clear ();
    this->m_lights.directionalPlaces = this->getScene ().lights.directional;
    this->m_lights.directionalShadowPlaces = this->getScene ().lights.directionalShadow;

    for (const auto* object : this->m_objectsByRenderOrder) {
	if (object->is<Objects::CLight> ()) {
	    object->as<Objects::CLight> ()->collect (this->m_lights);
	}
    }
}

void CScene::updateFog () {
    const auto params = [] (const SceneData::Fog& fog) {
	const float start = fog.start->value->getFloat ();
	const float density = fog.startDensity->value->getFloat ();
	return glm::vec4 (
	    start, fog.end->value->getFloat () - start, density, fog.endDensity->value->getFloat () - density
	);
    };
    this->m_fog = { .distanceParams = params (this->getScene ().fogDistance),
		    .heightParams = params (this->getScene ().fogHeight) };
}

void CScene::updateMouse (const glm::ivec4& viewport) {
    // update virtual mouse position first
    const glm::dvec2 position = this->getContext ().getInputContext ().getMouseInput ().position ();

    // rollover the position to the last
    this->m_mousePositionLast = this->m_mousePosition;

    // calculate the current position of the mouse in viewport space [0, 1]
    double mouseX = glm::clamp ((position.x - viewport.x) / viewport.z, 0.0, 1.0);
    // Normalize Y coordinate (OpenGL convention: 0=bottom, 1=top)
    // Particle code expects this convention: 0=bottom results in negative Y (down), 1=top results in positive Y (up)
    double normalizedMouseY = glm::clamp ((position.y - viewport.y) / viewport.w, 0.0, 1.0);

    // in the middle nothing looks or leans to a side
    if (!this->reactsToMouse ()) {
	mouseX = normalizedMouseY = 0.5;
    }

    // Account for UV cropping when using fill/fit scaling modes
    // The scene may be rendered larger than viewport and cropped via UVs
    const auto uvs = this->getState ().getTextureUVs ();

    // Map mouse position from viewport space to scene UV space
    // UVs define what portion of the scene texture is visible
    this->m_mousePositionNormalized.x = uvs.ustart + mouseX * (uvs.uend - uvs.ustart);

    // Invert previous normalization of Y to match what the shader expects
    double mouseY = 1.0 - normalizedMouseY;

    this->m_mouseOnScreen = glm::vec2 (mouseX, mouseY);

    // the parallax goes by the screen, also when only a part of the scene fits on it
    this->m_mouseFromMiddle = glm::vec2 (mouseX - 0.5, mouseY - 0.5);

    this->m_mousePosition.x = this->m_mousePositionNormalized.x;
    this->m_mousePosition.y = uvs.vstart + mouseY * (uvs.vend - uvs.vstart);
    this->m_mousePositionNormalized.y = 1.0f - this->m_mousePosition.y;

    // going there or coming back isn't a movement that effects should draw
    if (const bool reacts = this->reactsToMouse (); !reacts || !this->m_knewMouse) {
	this->m_mousePositionLast = this->m_mousePosition;
	this->m_knewMouse = reacts;
    }
}

const Scene& CScene::getScene () const { return *this->getWallpaperData ().as<Scene> (); }

int CScene::getWidth () const { return this->m_camera->getWidth (); }

int CScene::getHeight () const { return this->m_camera->getHeight (); }

bool CScene::isMadeForScreen () const { return this->m_isMadeForScreen; }

void CScene::setVolume (const double volume) {
    // how loud it is gets decided while mixing
    if (volume <= 0.0) {
	return;
    }

    for (const auto& object : this->m_objects | std::views::values) {
	if (const auto sound = dynamic_cast<Objects::CSound*> (object); sound != nullptr) {
	    sound->soundEnabled ();
	}
    }
}

float CScene::getTime () const { return g_Time; }

float CScene::getDeltaTime () const { return g_Time - g_TimeLast; }

float CScene::getFps () const {
    const float dt = g_Time - g_TimeLast;
    // Guard against the first frame (where g_TimeLast is 0 so dt == g_Time)
    // and division by zero on the very first call.
    if (dt <= 1e-6f) {
	return 60.0f;
    }
    return 1.0f / dt;
}

const glm::vec2* CScene::getMousePosition () const { return &this->m_mousePosition; }

const glm::vec2* CScene::getMousePositionLast () const { return &this->m_mousePositionLast; }

const glm::vec2* CScene::getMousePositionNormalized () const { return &this->m_mousePositionNormalized; }

bool CScene::isParallaxEnabled () const {
    return this->m_camera->isOrthogonal () && this->getScene ().camera.parallax.enabled->value->getBool ()
	&& this->getDisplay ().parallax && !this->getContext ().getApp ().getContext ().settings.mouse.disableparallax;
}

const glm::vec2& CScene::getParallaxMouse () const { return this->m_parallaxMouse; }

const glm::vec2* CScene::getParallaxPosition () const { return &this->m_parallaxPosition; }

const Lights& CScene::getLights () const { return this->m_lights; }

void CScene::updateParallax () {
    if (!this->isParallaxEnabled ()) {
	this->m_parallaxPosition = glm::vec2 (0.5f);
	return;
    }

    // measured with scenes of our own, see docs/origin. At 0 there's no delay at all, at 3 it never gets there
    const auto& parallax = this->getScene ().camera.parallax;
    const float delay = parallax.delay->value->getFloat ();
    const float step
	= delay <= 0.0f ? 1.0f : glm::clamp (10.0f * (1.0f - delay / 3.0f) * (g_Time - g_TimeLast), 0.0f, 1.0f);

    this->m_parallaxMouse = glm::mix (this->m_parallaxMouse, this->m_mouseFromMiddle, step);
    this->m_parallaxPosition = glm::vec2 (0.5f)
	+ parallax.mouseInfluence->value->getFloat () * this->m_parallaxMouse * glm::vec2 (1.0f, -1.0f);
}

const std::vector<CObject*>& CScene::getObjectsByRenderOrder () const { return this->m_objectsByRenderOrder; }

const CObject* CScene::getObject (int id) const {
    const auto object = this->m_objects.find (id);
    return object == this->m_objects.end () ? nullptr : object->second;
}
