#include "WallpaperApplication.h"

#include "Steam/FileSystem/FileSystem.h"
#include "WallpaperEngine/Application/ApplicationState.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Audio/Drivers/Detectors/PulseAudioPlayingDetector.h"
#include "WallpaperEngine/Audio/Drivers/NullAudioDriver.h"
#include "WallpaperEngine/Audio/Drivers/SDLAudioDriver.h"
#include "WallpaperEngine/Data/Parsers/CreationParser.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CTexture.h"
#include "WallpaperEngine/Render/Drivers/VideoFactories.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Data/Dumpers/JsonPrinter.h"
#include "WallpaperEngine/Data/Dumpers/StringPrinter.h"
#include "WallpaperEngine/Data/Parsers/ProjectParser.h"

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Debugging/CallStack.h"
#include "WallpaperEngine/FileSystem/Adapters/MediaCover.h"
#include "WallpaperEngine/Media/DBusMediaSource.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"

#if DEMOMODE
#include "recording.h"
#endif /* DEMOMODE */

#include <algorithm>
#include <climits>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <fstream>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <numeric>
#include <unistd.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <thread>

// frames drawn before pausing, so there is always something on screen
#define FRAMES_BEFORE_PAUSE 3
// long enough for a video or a web page to show its first picture
#define DRAW_WHILE_PAUSED_TIME std::chrono::seconds (1)

float g_Time;
float g_TimeLast;
float g_Daytime;

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Application;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::FileSystem;
using WallpaperEngine::Data::JSON::JSON;

void CustomGLDebugCallback (
    GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar* message, const void* userParam
) {
    if (severity != GL_DEBUG_SEVERITY_HIGH) {
	return;
    }

    sLog.error ("OpenGL error: ", message, ", type: ", type, ", id: ", id);

    std::vector<WallpaperEngine::Debugging::CallStack::CallInfo> callInfo;

    WallpaperEngine::Debugging::CallStack::GetCalls (callInfo);

    for (std::vector<WallpaperEngine::Debugging::CallStack::CallInfo>::size_type i = 0; i < callInfo.size (); ++i) {
	fprintf (
	    stderr, "[%3lu] %15lu: %s in %s\n", callInfo.size () - i, callInfo[i].offset, callInfo[i].function.c_str (),
	    callInfo[i].module.c_str ()
	);
    }
}

WallpaperApplication::WallpaperApplication (ApplicationContext& context) : m_context (context) {
    this->initializeSubsystems ();
    this->loadBackgrounds ();
    this->setupProperties ();
    this->setupBrowser ();
    this->initializePlaylists ();
}

void WallpaperApplication::initializeSubsystems () {
    // initialize player dbus (update every 2 seconds)
    m_mediaSource = std::make_unique<WallpaperEngine::Media::DBusMediaSource> (std::chrono::milliseconds (2000));
}

namespace {
/** @return The background's project.json, or one that fits if it's only a video, a picture or a page */
JSON readProject (const std::filesystem::path& bg, const AssetLocator& container) {
    const auto simple = [&bg] (const std::string& type, const std::string& file) -> JSON {
	return {
	    { "title", bg.stem ().string () }, { "type", type }, { "file", file }, { "general", JSON::object () }
	};
    };

    // pictures are shown by the video player
    if (std::filesystem::is_regular_file (bg)) {
	return simple ("video", bg.filename ().string ());
    }

    // one made with Mural is never a page, whatever else is in its folder
    if (!WallpaperEngine::Data::Parsers::CreationParser::isCreation (bg)
	&& !std::filesystem::exists (bg / "project.json") && std::filesystem::exists (bg / "index.html")) {
	return simple ("web", "index.html");
    }

    return WallpaperEngine::Data::JSON::parseLenient (container.readString ("project.json"));
}
} // namespace

AssetLocatorUniquePtr WallpaperApplication::setupAssetLocator (const std::string& bg) const {
    auto container = std::make_unique<Container> ();

    std::filesystem::path path = bg;

    // a file of its own, without a project around it
    if (std::filesystem::is_regular_file (path)) {
	path = std::filesystem::absolute (path).parent_path ();
    }

    container->registerAdapterFactory (std::make_unique<MediaCoverFactory> (*this->m_mediaSource));
    container->mount ("$mediaThumbnail", "$mediaThumbnail");
    container->mount (path, "/");

    try {
	container->mount (path / "scene.pkg", "/");
    } catch (std::runtime_error&) { }

    try {
	container->mount (path / "gifscene.pkg", "/");
    } catch (std::runtime_error&) { }

    try {
	container->mount (this->m_context.settings.general.assets, "/");
    } catch (std::runtime_error&) {
	sLog.exception ("Cannot find a valid assets folder, resolved to ", this->m_context.settings.general.assets);
    }

    // Also mount the bundled assets directory (next to the binary) as a supplemental fallback.
    // This provides stub particle materials and util assets for installations without a full
    // Steam assets directory, even when --assets-dir is provided.
    try {
	const auto bundled = std::filesystem::canonical ("/proc/self/exe").parent_path () / "assets";
	if (bundled != this->m_context.settings.general.assets && std::filesystem::is_directory (bundled)) {
	    container->mount (bundled, "/");
	}
    } catch (...) { }

    auto& vfs = container->getVFS ();

    vfs.add (
	"shaders/commands/copy.frag",
	"uniform sampler2D g_Texture0;\n"
	"in vec2 v_TexCoord;\n"
	"void main () {\n"
	"out_FragColor = texture (g_Texture0, v_TexCoord);\n"
	"}"
    );
    vfs.add (
	"shaders/commands/copy.vert",
	"in vec3 a_Position;\n"
	"in vec2 a_TexCoord;\n"
	"out vec2 v_TexCoord;\n"
	"void main () {\n"
	"gl_Position = vec4 (a_Position, 1.0);\n"
	"v_TexCoord = a_TexCoord;\n"
	"}"
    );

    if (WallpaperEngine::Data::Parsers::CreationParser::isCreation (path)) {
	WallpaperEngine::Data::Parsers::CreationParser::load (path, vfs);
    }

    return std::make_unique<AssetLocator> (std::move (container), path.lexically_normal ().string ());
}

void WallpaperApplication::loadBackgrounds () {
    if (this->m_context.settings.render.mode == ApplicationContext::NORMAL_WINDOW
	|| this->m_context.settings.render.mode == ApplicationContext::EXPLICIT_WINDOW) {
	auto path = this->m_context.settings.general.defaultBackground;

	if (this->m_context.settings.general.defaultPlaylist.has_value ()
	    && !this->m_context.settings.general.defaultPlaylist->items.empty ()) {
	    path = this->m_context.settings.general.defaultPlaylist->items.front ();
	}

	this->m_backgrounds["default"] = this->loadBackground (path);
	return;
    }

    for (const auto& [screen, path] : this->m_context.settings.general.screenBackgrounds) {
	// skip span group synthetic keys here, they're handled below
	if (screen.rfind ("span:", 0) == 0) {
	    continue;
	}
	// screens with no path should use the default
	if (path.empty ()) {
	    this->m_backgrounds[screen] = this->loadBackground (this->m_context.settings.general.defaultBackground);
	} else {
	    this->m_backgrounds[screen] = this->loadBackground (path);
	}
    }

    // Load one background per span group
    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	if (spanGroup.screens.empty ()) {
	    continue;
	}

	std::filesystem::path bgPath = spanGroup.background;
	if (bgPath.empty ()) {
	    bgPath = this->m_context.settings.general.defaultBackground;
	}

	// use the first screen's name as the group key for the loaded project
	const std::string groupKey = "span:" + spanGroup.screens.front ();
	this->m_backgrounds[groupKey] = this->loadBackground (bgPath);
    }
}

ProjectUniquePtr WallpaperApplication::loadBackground (const std::string& bg) {
    auto container = this->setupAssetLocator (bg);
    auto json = readProject (bg, *container);

    // when a background is loaded, reset the screenshot variables
    // this allows taking screenshots after a background changes
    // useful for playlists
    if (this->m_context.settings.screenshot.take) {
	this->m_nextFrameScreenshot = this->m_context.settings.screenshot.delay;

	if (this->m_videoDriver != nullptr) {
	    this->m_nextFrameScreenshot += this->m_videoDriver->getFrameCounter ();
	}

	this->m_screenShotTaken = false;
	this->m_webWallpapersLoadedAtFrame = 0;
    }

    return WallpaperEngine::Data::Parsers::ProjectParser::parse (json, std::move (container));
}

std::vector<std::size_t>
WallpaperApplication::buildPlaylistOrder (const ApplicationContext::PlaylistDefinition& definition) {
    std::vector<std::size_t> order (definition.items.size ());
    std::iota (order.begin (), order.end (), 0);

    if (definition.settings.order == "random") {
	std::shuffle (order.begin (), order.end (), this->m_playlistRng);
    }

    return order;
}

void WallpaperApplication::initializePlaylists () {
    const bool hasDefaultPlaylist = this->m_context.settings.general.defaultPlaylist.has_value ();
    const bool hasScreenPlaylists = !this->m_context.settings.general.screenPlaylists.empty ();

    if (!hasDefaultPlaylist && !hasScreenPlaylists) {
	return;
    }

    const auto now = std::chrono::steady_clock::now ();

    auto registerPlaylist = [this, now] (
				const std::string& key, const ApplicationContext::PlaylistDefinition& playlist,
				std::optional<std::filesystem::path> currentPath
			    ) {
	if (playlist.items.empty ()) {
	    return;
	}

	ActivePlaylist state;

	state.definition = playlist;
	state.order = this->buildPlaylistOrder (playlist);

	if (state.order.empty ()) {
	    return;
	}

	if (currentPath.has_value ()) {
	    state.orderIndex = 0;

	    for (std::size_t i = 0; i < state.order.size (); i++) {
		if (playlist.items[state.order[i]] == currentPath.value ()) {
		    state.orderIndex = i;
		    break;
		}
	    }
	}

	const uint32_t delayMinutes = std::max<uint32_t> (1, state.definition.settings.delayMinutes);
	state.nextSwitch = now + std::chrono::minutes (delayMinutes);
	state.lastUpdate = now;

	this->m_activePlaylists.insert_or_assign (key, std::move (state));
    };

    if (hasDefaultPlaylist
	&& (this->m_context.settings.render.mode == ApplicationContext::NORMAL_WINDOW
	    || this->m_context.settings.render.mode == ApplicationContext::EXPLICIT_WINDOW)) {
	const auto& playlist = this->m_context.settings.general.defaultPlaylist.value ();
	const auto currentPath = playlist.items.empty ()
	    ? std::optional<std::filesystem::path> { this->m_context.settings.general.defaultBackground }
	    : std::optional<std::filesystem::path> { playlist.items.front () };
	registerPlaylist ("default", playlist, currentPath);
    }

    for (const auto& [screen, playlist] : this->m_context.settings.general.screenPlaylists) {
	const auto current = this->m_context.settings.general.screenBackgrounds.find (screen);
	const auto currentPath = current != this->m_context.settings.general.screenBackgrounds.end ()
	    ? std::optional<std::filesystem::path> { current->second }
	    : std::nullopt;
	registerPlaylist (screen, playlist, currentPath);
    }
}

void WallpaperApplication::ensureBrowserForProject (const Project& project) {
    if (!project.wallpaper->is<Web> ()) {
	return;
    }

    if (!this->m_browserContext) {
	this->m_browserContext = std::make_unique<WebBrowser::WebBrowserContext> (*this);
    }
}

void WallpaperApplication::ensureAudioForProject (const Project& project) {
    if (!this->m_context.settings.audio.enabled) {
	return;
    }

    if (!project.wallpaper->is<Scene> ()) {
	return;
    }

    const bool hasSound = std::ranges::any_of (project.wallpaper->as<Scene> ()->objects, [] (const auto& object) {
	return object->template is<Sound> ();
    });

    if (!hasSound) {
	return;
    }

    if (dynamic_cast<WallpaperEngine::Audio::Drivers::SDLAudioDriver*> (this->m_audioDriver.get ()) != nullptr) {
	return;
    }

    this->m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::SDLAudioDriver> (
	this->m_context, *this->m_audioDetector, *this->m_audioRecorder
    );
    this->m_audioContext->setDriver (*this->m_audioDriver);
}

bool WallpaperApplication::makeAnyViewportCurrent () const {
    if (!this->m_renderContext) {
	return false;
    }

    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();

    if (viewports.empty ()) {
	return false;
    }

    viewports.begin ()->second->makeCurrent ();
    return true;
}

bool WallpaperApplication::preflightWallpaper (const std::string& path) {
    try {
	// avoid mutating state, just ensure project.json parses
	auto container = this->setupAssetLocator (path);
	const auto json = readProject (path, *container);
	if (!json.contains ("type") || !json.contains ("file")) {
	    sLog.error ("Preflight failed for ", path, ": missing required fields");
	    return false;
	}
	return true;
    } catch (const std::exception& e) {
	sLog.error ("Preflight failed for ", path, ": ", e.what ());
	return false;
    }
}

bool WallpaperApplication::selectNextCandidate (ActivePlaylist& playlist, std::size_t& outOrderIndex) {
    if (playlist.order.empty ()) {
	return false;
    }

    std::size_t attempts = 0;
    std::size_t candidateOrderIndex = outOrderIndex;

    while (attempts < playlist.order.size ()) {
	const auto candidateIndex = playlist.order[candidateOrderIndex];

	if (!playlist.failedIndices.contains (candidateIndex)) {
	    outOrderIndex = candidateOrderIndex;
	    return true;
	}

	attempts++;
	candidateOrderIndex = (candidateOrderIndex + 1) % playlist.order.size ();
    }

    return false;
}

std::unique_ptr<WallpaperEngine::Render::CWallpaper>
WallpaperApplication::createWallpaper (const std::string& screen, const Project& project) {
    const auto& general = this->m_context.settings.general;
    const auto& window = this->m_context.settings.render.window;
    const auto forScreen = [&screen] (const auto& values, const auto& fallback) {
	const auto it = values.find (screen);

	return it != values.end () ? it->second : fallback;
    };

    const auto size = this->screenSize (screen);

    auto wallpaper = WallpaperEngine::Render::CWallpaper::fromWallpaper (
	*project.wallpaper, *this->m_renderContext, *this->m_audioContext, this->m_browserContext.get (), size,
	forScreen (general.screenScalings, window.scalingMode), forScreen (general.screenClamps, window.clamp),
	forScreen (general.screenOffsetsX, window.offsetX), forScreen (general.screenOffsetsY, window.offsetY),
	forScreen (general.screenContrasts, window.contrast), forScreen (general.screenSaturations, window.saturation),
	forScreen (general.screenBorderColours, window.borderColour)
    );

    // without a screen it's the window
    const auto display = general.screenDisplays.contains (screen) ? general.screenDisplays.find (screen)
								  : general.screenDisplays.find ("");

    if (display != general.screenDisplays.end ()) {
	wallpaper->setDisplay (display->second);
    }

    this->m_madeFor[screen] = size;

    return wallpaper;
}

void WallpaperApplication::showWallpaper (
    const std::string& screen, const std::filesystem::path& path, const std::map<std::string, std::string>& properties,
    const std::optional<Render::Transition::Settings>& transition
) {
    if (!this->makeAnyViewportCurrent ()) {
	throw std::runtime_error ("No viewport available");
    }

    auto project = this->loadBackground (path.string ());

    this->setupPropertiesForProject (*project, properties);
    this->ensureBrowserForProject (*project);
    this->ensureAudioForProject (*project);

    // the current wallpaper stays until the new one is completely loaded, so there's nothing to restore if this fails
    auto wallpaper = this->createWallpaper (screen, *project);

    this->m_renderContext->startTransition (screen, transition, *project->assetLocator);
    this->m_renderContext->setWallpaper (screen, std::move (wallpaper));

    // the old wallpaper uses the old project, which means the project has to go last
    this->m_backgrounds[screen] = std::move (project);
    this->m_context.settings.general.screenBackgrounds[screen] = path;
    this->m_chosenProperties[screen] = properties;
    this->releaseOldTextures ();
}

void WallpaperApplication::releaseOldTextures () {
    std::set<std::string> scopes;

    for (const auto& background : this->m_backgrounds | std::views::values) {
	scopes.insert (background->assetLocator->scope ());
    }

    this->m_renderContext->releaseTexturesExcept (scopes);
#ifdef __GLIBC__
    // models and fonts can have hundreds of MB, and the C library keeps most of it for later
    malloc_trim (0);
#endif
}

void WallpaperApplication::setupControlSocket () {
    const auto& path = this->m_context.settings.general.controlSocket;

    if (path.empty ()) {
	return;
    }

    // the wallpaper is more important than being able to control it
    try {
	this->m_controlSocket = std::make_unique<ControlSocket> (path, [this] (const nlohmann::json& request) {
	    return this->handleControlRequest (request);
	});
	this->m_videoDriver->setWakeDescriptor (this->m_controlSocket->fd ());
    } catch (const std::exception& e) {
	sLog.error (e.what ());
    }
}

static nlohmann::json describeScreens (const std::map<std::string, glm::ivec4>& screens) {
    nlohmann::json result = nlohmann::json::object ();

    for (const auto& [name, area] : screens) {
	result[name] = { { "x", area.x }, { "y", area.y }, { "width", area.z }, { "height", area.w } };
    }

    return result;
}

void WallpaperApplication::announceScreens () {
    auto screens = this->m_videoDriver->getConnectedScreens ();

    if (screens == this->m_announcedScreens) {
	return;
    }

    this->m_announcedScreens = std::move (screens);
    // a monitor that is new, or has a new size, needs a picture
    this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME;
    this->m_controlSocket->broadcast (
	{ { "event", "connected" }, { "connected", describeScreens (this->m_announcedScreens) } }
    );
}

void WallpaperApplication::announceShortcuts () {
    for (const auto& [screen, wallpaper] : this->m_renderContext->getWallpapers ()) {
	if (!wallpaper->is<Render::Wallpapers::CScene> ()) {
	    continue;
	}

	for (const auto& name :
	     wallpaper->as<Render::Wallpapers::CScene> ()->getScriptEngine ().takeOpenedShortcuts ()) {
	    this->m_controlSocket->broadcast ({ { "event", "shortcut" }, { "screen", screen }, { "name", name } });
	}
    }
}

std::optional<nlohmann::json> WallpaperApplication::handleControlRequest (const nlohmann::json& request) {
    const auto failure = [] (const std::string& code, const std::string& message) -> nlohmann::json {
	return { { "ok", false }, { "code", code }, { "error", message } };
    };
    const auto command = request["cmd"].get<std::string> ();

    if (command == "pointer") {
	const auto position = glm::dvec2 { request.at ("x").get<double> (), request.at ("y").get<double> () };

	this->m_videoDriver->setPointer (
	    request.at ("screen").get<std::string> (), glm::clamp (position, 0.0, 1.0), request.value ("left", false),
	    request.value ("right", false)
	);
	return std::nullopt;
    }

    if (command == "subscribe") {
	return nlohmann::json {
	    { "ok", true },
	    { "connected", describeScreens (this->m_videoDriver->getConnectedScreens ()) },
	};
    }

    const auto active = this->m_videoDriver->getActiveScreens ();
    // a monitor that is off keeps its wallpaper, and shows it again once it's back
    std::set<std::string> screens (active.begin (), active.end ());

    for (const auto& screen : this->m_context.settings.general.screenBackgrounds | std::views::keys) {
	if (this->m_backgrounds.contains (screen)) {
	    screens.insert (screen);
	}
    }

    if (command == "status") {
	nlohmann::json wallpapers = nlohmann::json::object ();
	nlohmann::json sizes = nlohmann::json::object ();

	for (const auto& screen : screens) {
	    const auto it = this->m_context.settings.general.screenBackgrounds.find (screen);

	    wallpapers[screen]
		= it != this->m_context.settings.general.screenBackgrounds.end () ? it->second.string () : "";
	}

	for (const auto& [screen, wallpaper] : this->m_renderContext->getWallpapers ()) {
	    sizes[screen] = { { "width", wallpaper->getWidth () }, { "height", wallpaper->getHeight () } };
	}

	return nlohmann::json {
	    { "ok", true },
	    { "protocol", CONTROL_PROTOCOL },
	    { "commands", CONTROL_COMMANDS },
	    { "screens", wallpapers },
	    { "active", active },
	    { "sizes", sizes },
	    { "playback",
	      { { "paused", this->m_pauseRequested },
		{ "volume", std::lround (this->m_context.settings.audio.volume * 100.0 / 128.0) },
		{ "muted", !this->m_context.settings.audio.enabled },
		{ "fps", this->m_context.settings.render.maximumFPS } } },
	    { "ready", this->m_videoDriver->getFrameCounter () > 2 && !this->m_renderContext->isWaitingForPictures () },
	};
    }

    if (command == "set-playback") {
	auto& settings = this->m_context.settings;
	// read everything first, a request with a mistake changes nothing
	const bool paused = request.value ("paused", this->m_pauseRequested);
	const bool muted = request.value ("muted", !settings.audio.enabled);
	const int fps = request.value ("fps", settings.render.maximumFPS);
	const int volume = request.contains ("volume")
	    ? static_cast<int> (std::lround (std::clamp (request["volume"].get<double> (), 0.0, 100.0) * 1.28))
	    : settings.audio.volume;

	this->m_pauseRequested = paused;
	settings.render.maximumFPS = std::max (fps, 0);
	settings.audio.enabled = !muted;
	settings.audio.volume = volume;
	this->applyAudio ();

	return nlohmann::json { { "ok", true } };
    }

    if (command == "set-display") {
	const auto screen = request.at ("screen").get<std::string> ();
	const auto& wallpapers = this->m_renderContext->getWallpapers ();
	const auto wallpaper = wallpapers.find (screen);

	if (wallpaper == wallpapers.end ()) {
	    return failure ("unknown-screen", "There's no wallpaper on screen " + screen);
	}

	const auto display = Render::DisplaySettings::parse (request.at ("display"));

	// a new wallpaper brings its own, but one that is loaded again keeps them
	this->m_context.settings.general.screenDisplays[screen] = display;
	wallpaper->second->setDisplay (display);
	this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME;

	return nlohmann::json { { "ok", true } };
    }

    if (command == "set-preview") {
	const auto& size = request.at ("size");

	if (!this->m_renderContext->resizePreview ({ size.at (0).get<int> (), size.at (1).get<int> () })) {
	    return failure ("bad-request", "There's no preview, or it can't have this size");
	}

	this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME;
	return nlohmann::json { { "ok", true } };
    }

    if (command == "paint") {
	return this->paintMask (request);
    }

    if (command != "set-wallpaper" && command != "set-properties") {
	return failure ("unknown-command", "Unknown command: " + command);
    }

    const auto screen = request.at ("screen").get<std::string> ();
    const auto current = this->m_backgrounds.find (screen);

    if (!screens.contains (screen) || current == this->m_backgrounds.end ()) {
	return failure ("unknown-screen", "There's no wallpaper on screen " + screen);
    }

    if (command == "set-properties") {
	const auto& changes = request.at ("properties");
	const auto known = this->m_chosenProperties.find (screen);
	auto properties
	    = known != this->m_chosenProperties.end () ? known->second : this->m_context.settings.general.properties;
	bool reload = false;

	for (const auto& [key, value] : changes.items ()) {
	    const auto text = value.is_string () ? value.get<std::string> () : value.dump ();
	    const auto property = current->second->properties.find (key);

	    // pictures are only read while loading
	    reload |= property != current->second->properties.end () && property->second->toString () != text
		&& dynamic_cast<const PropertySceneTexture*> (property->second.get ()) != nullptr;
	    properties[key] = text;
	}

	if (reload && !active.empty ()) {
	    try {
		// a copy, because loading replaces it
		const auto path = this->m_context.settings.general.screenBackgrounds[screen];

		this->showWallpaper (screen, path, properties);
		this->applyAudio ();
		this->m_renderContext->setPause (this->m_isPaused);
	    } catch (const std::exception& e) {
		return failure ("load-failed", e.what ());
	    }
	} else {
	    this->applyProperties (screen, *current->second, changes);
	    this->m_chosenProperties[screen] = properties;
	}

	this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME;
	return nlohmann::json { { "ok", true } };
    }

    // nothing can be loaded without a window to draw in
    if (active.empty ()) {
	return failure ("screens-off", "Every screen is off");
    }

    const std::filesystem::path path = request.at ("path").get<std::string> ();
    std::map<std::string, std::string> properties;

    if (request.contains ("properties")) {
	for (const auto& [key, value] : request["properties"].items ()) {
	    properties[key] = value.is_string () ? value.get<std::string> () : value.dump ();
	}
    }

    auto& scalings = this->m_context.settings.general.screenScalings;
    const auto previousScaling = scalings.find (screen) != scalings.end ()
	? scalings[screen]
	: this->m_context.settings.render.window.scalingMode;
    auto& displays = this->m_context.settings.general.screenDisplays;
    const auto previousDisplay = displays.contains (screen) ? displays[screen] : Render::DisplaySettings {};
    // a mistake in here is one in the request, not in the wallpaper
    const auto display = Render::DisplaySettings::parse (request.value ("display", nlohmann::json::object ()));
    const auto transition
	= request.contains ("transition") ? Render::Transition::Settings::parse (request["transition"]) : std::nullopt;

    try {
	const auto type = readProject (path, *this->setupAssetLocator (path.string ())).value ("type", std::string ());

	// the browser only knows the wallpapers there were when it started
	if (strcasecmp (type.c_str (), "web") == 0 || current->second->wallpaper->is<Web> ()) {
	    return failure ("restart-required", "Web wallpapers can't be changed while running");
	}

	scalings[screen] = ApplicationContext::parseScalingMode (request.value ("scaling", std::string ("default")));
	displays[screen] = display;
	this->showWallpaper (screen, path, properties, transition);
	this->applyAudio ();
	this->m_renderContext->setPause (this->m_isPaused);
	this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME
	    + (transition.has_value () ? transition->duration : std::chrono::milliseconds (0));
    } catch (const std::exception& e) {
	scalings[screen] = previousScaling;
	displays[screen] = previousDisplay;
	sLog.error ("Cannot change the wallpaper on ", screen, " to ", path.string (), ": ", e.what ());
	return failure ("load-failed", e.what ());
    }

    // whoever chose this wallpaper wants to keep it
    this->m_activePlaylists.erase (screen);

    return nlohmann::json { { "ok", true } };
}

nlohmann::json WallpaperApplication::paintMask (const nlohmann::json& request) {
    const auto failure = [] (const std::string& code, const std::string& message) {
	return nlohmann::json { { "ok", false }, { "code", code }, { "error", message } };
    };
    const auto screen = request.at ("screen").get<std::string> ();
    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();
    const auto viewport = viewports.find (screen);
    const auto project = this->m_backgrounds.find (screen);

    if (viewport == viewports.end () || project == this->m_backgrounds.end ()) {
	return failure ("unknown-screen", "There's no wallpaper on screen " + screen);
    }

    const auto& sides = request.at ("size");
    const auto& place = request.at ("area");
    const glm::ivec2 size (sides.at (0).get<int> (), sides.at (1).get<int> ());
    const glm::ivec4 area (
	place.at (0).get<int> (), place.at (1).get<int> (), place.at (2).get<int> (), place.at (3).get<int> ()
    );
    std::ifstream file (request.at ("file").get<std::string> (), std::ios::binary);
    const std::string mask { std::istreambuf_iterator<char> (file), {} };

    if (size.x <= 0 || size.y <= 0 || mask.size () != static_cast<std::size_t> (size.x) * size.y) {
	return failure ("bad-request", "The file doesn't have this size");
    }

    viewport->second->makeCurrent ();

    const auto& files = *project->second->assetLocator;
    const auto name = files.readString (
	WallpaperEngine::Data::Parsers::CreationParser::maskFile (
	    request.at ("layer").get<std::size_t> (), request.at ("effect").get<std::size_t> ()
	)
    );
    const auto texture
	= std::dynamic_pointer_cast<const Render::CTexture> (this->m_renderContext->resolveTexture (name, files));

    if (texture == nullptr || !texture->paint (size, area, reinterpret_cast<const unsigned char*> (mask.data ()))) {
	return failure ("bad-request", "This can't be painted on");
    }

    this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME;
    return nlohmann::json { { "ok", true } };
}

void WallpaperApplication::advancePlaylist (
    const std::string& screen, ActivePlaylist& playlist, const std::chrono::steady_clock::time_point& now
) {
    if (playlist.order.empty ()) {
	return;
    }

    playlist.orderIndex = (playlist.orderIndex + 1) % playlist.order.size ();

    if (playlist.orderIndex == 0 && playlist.definition.settings.order == "random") {
	std::shuffle (playlist.order.begin (), playlist.order.end (), this->m_playlistRng);
    }

    std::size_t candidateOrderIndex = playlist.orderIndex;

    if (!this->selectNextCandidate (playlist, candidateOrderIndex)) {
	sLog.error ("All playlist items failed for ", screen, ", keeping current wallpaper");
	const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
	playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
	return;
    }

    const auto candidateIndex = playlist.order[candidateOrderIndex];
    const auto& candidatePath = playlist.definition.items[candidateIndex];

    if (!this->preflightWallpaper (candidatePath.string ())) {
	playlist.failedIndices.insert (candidateIndex);

	if (!this->selectNextCandidate (playlist, candidateOrderIndex)) {
	    sLog.error ("All playlist items failed for ", screen, ", keeping current wallpaper");
	    const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
	    playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
	    return;
	}
    }

    playlist.orderIndex = candidateOrderIndex;
    const auto& nextPath = playlist.definition.items[playlist.order[playlist.orderIndex]];

    bool loaded = false;

    try {
	this->showWallpaper (screen, nextPath, this->m_context.settings.general.properties);
	loaded = true;
    } catch (const std::exception& e) {
	sLog.error ("Failed to advance playlist on ", screen, ": ", e.what ());
    }

    if (!loaded) {
	playlist.failedIndices.insert (playlist.order[playlist.orderIndex]);

	// Keep current position; next timer tick will retry advancement
	sLog.error ("Failed to load wallpaper for ", screen, ", will retry on next cycle");
    }

    const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
    playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
}

void WallpaperApplication::updatePlaylists () {
    if (this->m_activePlaylists.empty ()) {
	return;
    }

    const auto now = std::chrono::steady_clock::now ();

    for (auto& [screen, playlist] : this->m_activePlaylists) {
	playlist.lastUpdate = now;

	if (playlist.definition.settings.mode != "timer") {
	    continue;
	}

	if (playlist.definition.items.size () <= 1) {
	    continue;
	}

	if (now < playlist.nextSwitch) {
	    continue;
	}

	this->advancePlaylist (screen, playlist, now);
    }
}

std::string WallpaperApplication::resolveWallpaperLookupKey (const std::string& backgroundKey) const {
    if (backgroundKey.rfind ("span:", 0) != 0) {
	return backgroundKey;
    }

    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	if (spanGroup.screens.empty ()) {
	    continue;
	}

	if ("span:" + spanGroup.screens.front () == backgroundKey) {
	    return spanGroup.screens.front ();
	}
    }

    return backgroundKey;
}

void WallpaperApplication::checkPropertyReload () {
    if (!this->m_reloadPropertiesRequested.exchange (false)) {
	return;
    }

    if (this->m_context.settings.general.propertiesFile.empty ()) {
	sLog.error ("Property reload signaled but no --properties-file was set, ignoring");
	return;
    }

    std::ifstream file (this->m_context.settings.general.propertiesFile);

    if (!file.is_open ()) {
	sLog.error ("Could not open properties file for reload: ", this->m_context.settings.general.propertiesFile);
	return;
    }

    JSON overrides;

    try {
	file >> overrides;
    } catch (const std::exception& e) {
	sLog.error ("Failed to parse properties file: ", e.what ());
	return;
    }

    for (const auto& [screen, project] : this->m_backgrounds) {
	if (!overrides.contains (screen)) {
	    continue;
	}

	this->applyProperties (screen, *project, overrides[screen]);

	// whatever loads it again needs them, too
	for (const auto& [key, value] : overrides[screen].items ()) {
	    this->m_chosenProperties[screen][key] = value.is_string () ? value.get<std::string> () : value.dump ();
	}
    }
}

void WallpaperApplication::applyProperties (
    const std::string& screen, const Project& project, const nlohmann::json& overrides
) {
    std::map<std::string, PropertySharedPtr> changed;

    for (const auto& [key, property] : project.properties) {
	if (!overrides.contains (key)) {
	    continue;
	}

	const std::string newValue
	    = overrides[key].is_string () ? overrides[key].get<std::string> () : overrides[key].dump ();

	if (newValue == property->toString ()) {
	    continue;
	}

	try {
	    property->update (newValue, DynamicValue::UpdateSource::User);
	    changed.emplace (key, property);
	} catch (const std::exception& e) {
	    sLog.error ("Ignoring invalid value \"", newValue, "\" for property ", key, ": ", e.what ());
	}
    }

    if (changed.empty ()) {
	return;
    }

    const auto wallpaperIt = this->m_renderContext->getWallpapers ().find (this->resolveWallpaperLookupKey (screen));

    if (wallpaperIt == this->m_renderContext->getWallpapers ().end ()) {
	return;
    }

    if (auto* scene = dynamic_cast<Render::Wallpapers::CScene*> (wallpaperIt->second.get ())) {
	scene->getScriptEngine ().notifyUserPropertiesChanged (changed);
    } else if (auto* web = dynamic_cast<Render::Wallpapers::CWeb*> (wallpaperIt->second.get ())) {
	web->propertiesChanged (changed);
    }
}

nlohmann::json WallpaperApplication::setupPropertiesForProject (
    const Project& project, const std::map<std::string, std::string>& overrides
) {
    nlohmann::json properties = nlohmann::json::object ();

    // show properties if required
    for (const auto& [key, cur] : project.properties) {
	// update the value of the property
	auto override = overrides.find (key);

	if (override != overrides.end ()) {
	    sLog.out ("Applying override value for ", key);

	    // a value that doesn't fit the property's type (e.g. "red" for a color)
	    // would otherwise end the whole program; keep the default instead
	    try {
		cur->update (override->second, DynamicValue::UpdateSource::User);
	    } catch (const std::exception& e) {
		sLog.error ("Ignoring invalid value \"", override->second, "\" for property ", key, ": ", e.what ());
	    }
	}

	if (this->m_context.settings.general.onlyListProperties) {
	    if (this->m_context.settings.general.introspectionJson) {
		properties[key] = cur->dumpJson ();
	    } else {
		sLog.out (cur->dump ());
	    }
	}
    }

    return properties;
}

void WallpaperApplication::setupProperties () {
    const bool jsonMode
	= this->m_context.settings.general.onlyListProperties && this->m_context.settings.general.introspectionJson;
    nlohmann::json result = nlohmann::json::object ();

    for (const auto& [background, info] : this->m_backgrounds) {
	auto chosen = this->m_context.settings.general.properties;

	if (const auto own = this->m_context.settings.general.screenProperties.find (background);
	    own != this->m_context.settings.general.screenProperties.end ()) {
	    for (const auto& [key, value] : own->second) {
		chosen[key] = value;
	    }
	}

	this->m_chosenProperties[background] = chosen;
	auto properties = this->setupPropertiesForProject (*info, chosen);

	if (jsonMode) {
	    result[background] = properties;
	}
    }

    if (jsonMode) {
	std::cout << result.dump (2) << std::endl;
    }
}

void WallpaperApplication::setupBrowser () {
    bool anyWebProject = std::any_of (
	this->m_backgrounds.begin (), this->m_backgrounds.end (),
	[] (const std::pair<const std::string, ProjectUniquePtr>& pair) -> bool {
	    return pair.second->wallpaper->is<Web> ();
	}
    );

    // do not perform any initialization if no web background is present
    if (!anyWebProject || this->m_browserContext) {
	return;
    }

    this->m_browserContext = std::make_unique<WebBrowser::WebBrowserContext> (*this);
}

bool WallpaperApplication::allWebWallpapersLoaded () const {
    for (const auto& wallpaper : this->m_renderContext->getWallpapers () | std::views::values) {
	if (wallpaper->is<Render::Wallpapers::CWeb> ()
	    && !wallpaper->as<Render::Wallpapers::CWeb> ()->isPageLoaded ()) {
	    return false;
	}
    }

    return true;
}

void WallpaperApplication::takeScreenshot (const std::filesystem::path& filename) const {
    const int width = this->m_renderContext->getOutput ().getFullWidth ();
    const int height = this->m_renderContext->getOutput ().getFullHeight ();
    const bool vflip = this->m_renderContext->getOutput ().renderVFlip ();
    const auto& wallpapers = this->m_renderContext->getWallpapers ();

    struct ViewportCapture {
	uint8_t* buffer;
	int readWidth;
	int readHeight;
	int vpWidth;
	int vpHeight;
	int xoffset;
	float ustart, uend, vstart, vend;
    };

    std::vector<ViewportCapture> captures;
    int currentXOffset = 0;

    for (const auto& [screen, viewport] : this->m_renderContext->getOutput ().getViewports ()) {
	// activate opengl context so we can read from the framebuffer
	viewport->makeCurrent ();

	// find the wallpaper for this screen to read from its FBO
	const auto wallpaperIt = wallpapers.find (screen);
	if (wallpaperIt == wallpapers.end ()) {
	    sLog.error ("Cannot find wallpaper for screen ", screen);
	    continue;
	}

	const auto& wallpaper = wallpaperIt->second;
	const int vpWidth = viewport->viewport.z - viewport->viewport.x;
	const int vpHeight = viewport->viewport.w - viewport->viewport.y;

	// bind the wallpaper's FBO to read from it directly
	// this is more reliable than the default framebuffer on some drivers (NVIDIA/Wayland)
	glBindFramebuffer (GL_FRAMEBUFFER, wallpaper->getWallpaperFramebuffer ());

	// ensure rendering is complete before reading
	glFinish ();

	// make room for storing the pixel of this viewport
	const int readWidth = wallpaper->getWidth ();
	const int readHeight = wallpaper->getHeight ();
	const auto bufferSize = readWidth * readHeight * 3;
	auto* buffer = new uint8_t[bufferSize];

	// read the FBO data into the pixel buffer
	glPixelStorei (GL_PACK_ALIGNMENT, 1);
	if (GLEW_VERSION_4_5) {
	    glReadnPixels (0, 0, readWidth, readHeight, GL_RGB, GL_UNSIGNED_BYTE, bufferSize, buffer);
	} else {
	    glReadPixels (0, 0, readWidth, readHeight, GL_RGB, GL_UNSIGNED_BYTE, buffer);
	}

	// restore default framebuffer
	glBindFramebuffer (GL_FRAMEBUFFER, 0);

	if (const GLenum error = glGetError (); error != GL_NO_ERROR) {
	    sLog.error ("Cannot obtain pixel data for screen ", screen, ". OpenGL error: ", error);
	    delete[] buffer;
	    continue;
	}

	// Get the UV coordinates which define the visible portion based on scaling mode
	const auto [ustart, uend, vstart, vend] = wallpaper->getState ().getTextureUVs ();

	captures.push_back (
	    { buffer, readWidth, readHeight, vpWidth, vpHeight, currentXOffset, ustart, uend, vstart, vend }
	);

	if (viewport->single) {
	    currentXOffset += vpWidth;
	}
    }

    const auto extension = filename.extension ();
    const std::string extStr = extension.string ();

    // Offload pixel processing and saving to a background thread to avoid hitches
    std::thread ([captures, width, height, vflip, extStr, filename] () {
	auto* bitmap = new uint8_t[width * height * 3] { 0 };

	for (const auto& capture : captures) {
	    // copy pixels to bitmap, sampling from the UV-defined region
	    for (int y = 0; y < capture.vpHeight; y++) {
		for (int x = 0; x < capture.vpWidth; x++) {
		    // interpolate within the UV range to get source coordinates
		    const float u
			= capture.ustart + (static_cast<float> (x) / capture.vpWidth) * (capture.uend - capture.ustart);
		    const float v = capture.vstart
			+ (static_cast<float> (y) / capture.vpHeight) * (capture.vend - capture.vstart);

		    // convert UV to pixel coordinates in the source buffer
		    const int srcX = std::clamp (static_cast<int> (u * capture.readWidth), 0, capture.readWidth - 1);
		    const int srcY = std::clamp (static_cast<int> (v * capture.readHeight), 0, capture.readHeight - 1);
		    const int srcIdx = (srcY * capture.readWidth + srcX) * 3;

		    const int xfinal = x + capture.xoffset;
		    // FBO content is not flipped like default framebuffer, so invert vflip logic
		    const int yfinal = vflip ? y : (capture.vpHeight - y - 1);

		    if (yfinal >= 0 && yfinal < height && xfinal >= 0 && xfinal < width) {
			bitmap[yfinal * width * 3 + xfinal * 3] = capture.buffer[srcIdx];
			bitmap[yfinal * width * 3 + xfinal * 3 + 1] = capture.buffer[srcIdx + 1];
			bitmap[yfinal * width * 3 + xfinal * 3 + 2] = capture.buffer[srcIdx + 2];
		    }
		}
	    }
	    delete[] capture.buffer;
	}

	// whoever waits for the picture must not find half of it
	auto unfinished = filename;
	unfinished += ".part";

	if (extStr == ".bmp") {
	    stbi_write_bmp (unfinished.c_str (), width, height, 3, bitmap);
	} else if (extStr == ".png") {
	    stbi_write_png (unfinished.c_str (), width, height, 3, bitmap, width * 3);
	} else if (extStr == ".jpg" || extStr == ".jpeg") {
	    stbi_write_jpg (unfinished.c_str (), width, height, 3, bitmap, 100);
	}

	std::error_code error;
	std::filesystem::rename (unfinished, filename, error);

	if (error) {
	    sLog.error ("Cannot save the screenshot: ", error.message ());
	}

	delete[] bitmap;
    }).detach ();
}

void WallpaperApplication::setupOutput () {
    const char* XDG_SESSION_TYPE = getenv ("XDG_SESSION_TYPE");

    if (!XDG_SESSION_TYPE) {
	sLog.exception (
	    "Cannot read environment variable XDG_SESSION_TYPE, window server detection failed. Please ensure proper "
	    "values are set"
	);
    }

    sLog.debug ("Checking for window servers: ");

    for (const auto& windowServer : sVideoFactories.getRegisteredDrivers ()) {
	sLog.debug ("\t", windowServer);
    }

    this->m_videoDriver = sVideoFactories.createVideoDriver (
	this->m_context.settings.render.mode, XDG_SESSION_TYPE, this->m_context, *this
    );
    this->m_fullScreenDetector
	= sVideoFactories.createFullscreenDetector (XDG_SESSION_TYPE, this->m_context, *this->m_videoDriver);
}

void WallpaperApplication::setupAudio () {
    // ensure audioprocessing is required by any background, and we have it enabled
    const bool audioProcessingRequired = std::ranges::any_of (
	this->m_backgrounds, [] (const std::pair<const std::string, ProjectUniquePtr>& pair) -> bool {
	    return pair.second->supportsAudioProcessing;
	}
    );

    if (audioProcessingRequired && this->m_context.settings.audio.audioprocessing) {
	this->m_audioRecorder
	    = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PulseAudioPlaybackRecorder> ();
    } else {
	this->m_audioRecorder = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> ();
    }

    if (this->m_context.settings.audio.automute) {
	m_audioDetector = std::make_unique<WallpaperEngine::Audio::Drivers::Detectors::PulseAudioPlayingDetector> (
	    this->m_context, *this->m_fullScreenDetector
	);
    } else {
	m_audioDetector = std::make_unique<WallpaperEngine::Audio::Drivers::Detectors::AudioPlayingDetector> (
	    this->m_context, *this->m_fullScreenDetector
	);
    }

    // only open a real SDL audio device (and its backend connection) if audio is enabled and some
    // loaded background actually has a sound object to play -- otherwise an idle, unused audio
    // client would show up for every session regardless of content (e.g. video-only wallpapers,
    // whose audio is handled entirely by mpv, or scenes with no sound object at all)
    const bool playbackRequired = this->m_context.settings.audio.enabled
	&& std::ranges::any_of (this->m_backgrounds,
				[] (const std::pair<const std::string, ProjectUniquePtr>& pair) -> bool {
				    return pair.second->wallpaper->is<Scene> ()
					&& std::ranges::any_of (
					       pair.second->wallpaper->as<Scene> ()->objects,
					       [] (const auto& object) { return object->template is<Sound> (); }
					);
				});

    if (playbackRequired) {
	m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::SDLAudioDriver> (
	    this->m_context, *this->m_audioDetector, *this->m_audioRecorder
	);
    } else {
	m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::NullAudioDriver> (
	    this->m_context, *this->m_audioDetector, *this->m_audioRecorder
	);
    }
    // initialize audio context
    m_audioContext = std::make_unique<WallpaperEngine::Audio::AudioContext> (*m_audioDriver);
}

std::optional<glm::ivec4>
WallpaperApplication::spanBounds (const ApplicationContext::SpanGroup& spanGroup, bool logMissing) const {
    const auto& viewports = m_renderContext->getOutput ().getViewports ();
    int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
    bool anyFound = false;

    for (const auto& screenName : spanGroup.screens) {
	const auto vpIt = viewports.find (screenName);
	if (vpIt == viewports.end ()) {
	    if (logMissing) {
		sLog.error ("Span group screen not found: ", screenName);
	    }
	    continue;
	}
	anyFound = true;
	const auto& vp = vpIt->second;
	const int x = vp->globalPosition.x;
	const int y = vp->globalPosition.y;
	const int w = vp->logicalSize.x;
	const int h = vp->logicalSize.y;
	// not for every frame
	if (logMissing) {
	    sLog.debug (
		"SPAN DEBUG spanBounds: screen '", screenName, "' globalPos=(", x, ",", y, ") logicalSize=", w, "x", h
	    );
	}
	minX = std::min (minX, x);
	minY = std::min (minY, y);
	maxX = std::max (maxX, x + w);
	maxY = std::max (maxY, y + h);
    }

    if (!anyFound) {
	return std::nullopt;
    }

    if (logMissing) {
	sLog.debug ("SPAN DEBUG spanBounds: bounding box=(", minX, ",", minY, ",", maxX - minX, ",", maxY - minY, ")");
    }

    return glm::ivec4 { minX, minY, maxX - minX, maxY - minY };
}

void WallpaperApplication::updateSpanBounds () {
    if (!m_renderContext) {
	return;
    }

    const auto& wallpapers = m_renderContext->getWallpapers ();

    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	if (spanGroup.screens.empty ()) {
	    continue;
	}

	// prepareOutputs registers the group's shared wallpaper for every screen in it
	const auto it = wallpapers.find (spanGroup.screens.front ());

	if (it == wallpapers.end () || it->second->getSpanInfo () == nullptr) {
	    continue;
	}

	// only the members present now count. This runs when an output (re)appears, not when one goes away,
	// so a member going away leaves the others as they are until another output is set up
	if (const auto bounds = this->spanBounds (spanGroup, false); bounds.has_value ()) {
	    it->second->setSpanInfo ({ .totalBounds = *bounds });
	}
    }
}

void WallpaperApplication::prepareOutputs () {
    // initialize render context
    m_renderContext
	= std::make_unique<WallpaperEngine::Render::RenderContext> (*m_videoDriver, *this, *this->m_mediaSource);
    // create a new background for each screen

    // set all the specific wallpapers required (skip span group synthetic keys)
    for (const auto& [background, info] : this->m_backgrounds) {
	if (background.rfind ("span:", 0) == 0) {
	    continue;
	}
	m_renderContext->setWallpaper (background, this->createWallpaper (background, *info));
    }

    // Set up span groups: one shared wallpaper per group, registered for each viewport
    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	if (spanGroup.screens.empty ()) {
	    continue;
	}

	const std::string groupKey = "span:" + spanGroup.screens.front ();
	const auto bgIt = this->m_backgrounds.find (groupKey);
	if (bgIt == this->m_backgrounds.end ()) {
	    continue;
	}

	const auto bounds = this->spanBounds (spanGroup, true);

	if (!bounds.has_value ()) {
	    sLog.error ("No viewports found for span group, skipping");
	    continue;
	}

	this->showSpan (spanGroup, *bgIt->second, *bounds);
    }
}

void WallpaperApplication::showSpan (
    const ApplicationContext::SpanGroup& spanGroup, const Project& project, const glm::ivec4& bounds
) {
    // Create one shared wallpaper with the span group's scaling mode, so it can be registered for multiple viewports
    const std::shared_ptr<Render::CWallpaper> shared = Render::CWallpaper::fromWallpaper (
	*project.wallpaper, *m_renderContext, *m_audioContext, m_browserContext.get (),
	this->spanSize (spanGroup, bounds), spanGroup.scaling, spanGroup.clamp, spanGroup.offsetX, spanGroup.offsetY,
	spanGroup.contrast, spanGroup.saturation, spanGroup.borderColour
    );

    shared->setSpanInfo ({ .totalBounds = bounds });
    shared->setDisplay (spanGroup.display);
    this->m_madeFor["span:" + spanGroup.screens.front ()] = { bounds.z, bounds.w };

    // Register the same wallpaper for each screen in the span group
    for (const auto& screenName : spanGroup.screens) {
	m_renderContext->setWallpaper (screenName, shared);
    }
}

glm::ivec2 WallpaperApplication::screenSize (const std::string& screen) const {
    const auto& output = this->m_renderContext->getOutput ();
    const auto viewport = output.getViewports ().find (screen);

    if (viewport != output.getViewports ().end () && viewport->second->viewport.z > 0
	&& viewport->second->viewport.w > 0) {
	return { viewport->second->viewport.z, viewport->second->viewport.w };
    }

    return { output.getFullWidth (), output.getFullHeight () };
}

glm::ivec2
WallpaperApplication::spanSize (const ApplicationContext::SpanGroup& spanGroup, const glm::ivec4& bounds) const {
    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();
    float scale = 1.0f;

    for (const auto& screen : spanGroup.screens) {
	if (const auto it = viewports.find (screen); it != viewports.end () && it->second->logicalSize.x > 0) {
	    scale = std::max (
		scale, static_cast<float> (it->second->viewport.z) / static_cast<float> (it->second->logicalSize.x)
	    );
	}
    }

    return glm::round (glm::vec2 (bounds.z, bounds.w) * scale);
}

void WallpaperApplication::followSpanBounds () {
    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();
    const auto& wallpapers = this->m_renderContext->getWallpapers ();

    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	// the others keep their part while one is away
	if (spanGroup.screens.empty () || !std::ranges::all_of (spanGroup.screens, [&viewports] (const auto& screen) {
		return viewports.contains (screen);
	    })) {
	    continue;
	}

	const auto wallpaper = wallpapers.find (spanGroup.screens.front ());
	const auto bounds = this->spanBounds (spanGroup, false);

	if (wallpaper != wallpapers.end () && wallpaper->second->getSpanInfo () != nullptr && bounds.has_value ()
	    && wallpaper->second->getSpanInfo ()->totalBounds != *bounds) {
	    wallpaper->second->setSpanInfo ({ .totalBounds = *bounds });
	}
    }
}

std::optional<glm::ivec2> WallpaperApplication::wantedSize (const std::string& background) const {
    const auto screen = this->resolveWallpaperLookupKey (background);
    const auto& wallpapers = this->m_renderContext->getWallpapers ();
    const auto wallpaper = wallpapers.find (screen);

    if (wallpaper == wallpapers.end ()) {
	return std::nullopt;
    }

    const auto* span = wallpaper->second->getSpanInfo ();

    if (span == nullptr && !this->m_renderContext->getOutput ().getViewports ().contains (screen)) {
	return std::nullopt;
    }

    const auto size
	= span != nullptr ? glm::ivec2 (span->totalBounds.z, span->totalBounds.w) : this->screenSize (screen);

    return size.x > 0 && size.y > 0 ? std::optional (size) : std::nullopt;
}

bool WallpaperApplication::isCovered () const {
    // Plasma doesn't tell the engine about windows, but Mural pauses it
    return this->m_pauseRequested || this->m_fullScreenDetector->anythingFullscreen ();
}

void WallpaperApplication::followScreenSizes () {
    const auto now = std::chrono::steady_clock::now ();
    const auto& wallpapers = this->m_renderContext->getWallpapers ();
    std::vector<std::string> changed;

    this->followSpanBounds ();

    for (const auto& background : this->m_backgrounds | std::views::keys) {
	const auto wallpaper = wallpapers.find (this->resolveWallpaperLookupKey (background));

	if (wallpaper == wallpapers.end () || !wallpaper->second->isMadeForScreen ()) {
	    continue;
	}

	const auto size = this->wantedSize (background);

	if (!size.has_value () || *size == this->m_madeFor[background]) {
	    this->m_resized.erase (background);
	    continue;
	}

	const auto [resized, isNew] = this->m_resized.try_emplace (background, *size, now);

	// games change the size as well, and it's back when they end. That can take a moment, so the time starts again
	if (isNew || resized->second.first != *size || this->isCovered ()) {
	    resized->second = { *size, now };
	} else if (now - resized->second.second >= RESIZE_SETTLE_TIME) {
	    changed.push_back (background);
	}
    }

    if (changed.empty ()) {
	return;
    }

    for (const auto& background : changed) {
	const auto size = this->m_resized[background].first;

	this->m_resized.erase (background);
	this->m_loadingAgain = { background, size };

	try {
	    this->loadAgain (background);
	    sLog.out ("Loaded ", background, " again for ", size.x, "x", size.y);
	} catch (const LoadingStopped&) {
	    sLog.out ("Stopped loading ", background, " for ", size.x, "x", size.y);
	    break;
	} catch (const std::exception& e) {
	    // what is there still works, and trying all the time doesn't help
	    this->m_madeFor[background] = size;
	    sLog.error ("Cannot load ", background, " again for its new size: ", e.what ());
	}
    }

    this->m_loadingAgain.reset ();
    this->applyAudio ();
    this->m_renderContext->setPause (this->m_isPaused);
    // the screens were told to wait meanwhile
    this->m_videoDriver->setPaused (this->m_isPaused);
    this->m_drawUntil = std::chrono::steady_clock::now () + DRAW_WHILE_PAUSED_TIME;
}

void WallpaperApplication::whileLoading () {
    // everything else that loads has nothing to wait for
    if (!this->m_loadingAgain.has_value ()) {
	return;
    }

    this->m_videoDriver->showNewSizes ();
    this->followSpanBounds ();

    if (this->m_controlSocket) {
	this->m_controlSocket->poll (true);
    }

    const auto& [background, size] = *this->m_loadingAgain;

    if (!this->m_context.state.general.keepRunning || this->m_videoDriver->closeRequested () || this->isCovered ()
	|| this->wantedSize (background) != size) {
	throw LoadingStopped {};
    }
}

void WallpaperApplication::loadAgain (const std::string& background) {
    const auto& general = this->m_context.settings.general;
    const auto properties = this->m_chosenProperties[background];
    const auto span = std::ranges::find_if (general.spanGroups, [&background] (const auto& group) {
	return !group.screens.empty () && "span:" + group.screens.front () == background;
    });

    if (!this->makeAnyViewportCurrent ()) {
	throw std::runtime_error ("No viewport available");
    }

    const auto chosen = general.screenBackgrounds.find (background);
    std::filesystem::path path = span != general.spanGroups.end () ? span->background
	: chosen != general.screenBackgrounds.end ()               ? chosen->second
								   : std::filesystem::path ();

    if (path.empty ()) {
	path = general.defaultBackground;
    }

    auto project = this->loadBackground (path.string ());

    this->setupPropertiesForProject (*project, properties);

    if (span != general.spanGroups.end ()) {
	const auto* current = this->m_renderContext->getWallpapers ().at (span->screens.front ())->getSpanInfo ();
	this->showSpan (*span, *project, glm::ivec4 (current->totalBounds));
    } else {
	this->m_renderContext->setWallpaper (background, this->createWallpaper (background, *project));
    }

    // the old wallpaper uses the old project, which means the project has to go last
    this->m_backgrounds[background] = std::move (project);
    this->releaseOldTextures ();
}

void WallpaperApplication::setupOpenGLDebugging () {
#if !NDEBUG
    glDebugMessageCallback (CustomGLDebugCallback, nullptr);
    glEnable (GL_DEBUG_OUTPUT_SYNCHRONOUS);
#endif
}

void WallpaperApplication::setup () {
    this->setupOutput ();
    this->setupAudio ();
    this->prepareOutputs ();
    this->applyAudio ();
    this->setupOpenGLDebugging ();
    this->setupControlSocket ();

    if (this->m_context.settings.general.dumpStructure) {
	if (this->m_context.settings.general.introspectionJson) {
	    auto jsonPrinter = Data::Dumpers::JsonPrinter ();
	    nlohmann::json result = nlohmann::json::object ();

	    for (const auto& [background, info] : this->m_renderContext->getWallpapers ()) {
		result[background] = jsonPrinter.printWallpaper (info->getWallpaperData ());
	    }

	    std::cout << result.dump (2) << std::endl;
	} else {
	    auto prettyPrinter = Data::Dumpers::StringPrinter ();

	    for (const auto& [background, info] : this->m_renderContext->getWallpapers ()) {
		prettyPrinter.printWallpaper (info->getWallpaperData ());
	    }

	    std::cout << prettyPrinter.str () << std::endl;
	}

	// read-only introspection: exit cleanly right after printing, matching
	// --list-properties' early-exit behaviour, instead of falling through into
	// normal rendering/playback
	this->m_context.state.general.keepRunning = false;
    }

#if DEMOMODE
    // ensure only one background is running so everything can be properly caught
    if (this->m_renderContext->getWallpapers ().size () > 1) {
	sLog.exception ("Demo mode only supports one background");
    }

    int width = this->m_renderContext->getWallpapers ().begin ()->second->getWidth ();
    int height = this->m_renderContext->getWallpapers ().begin ()->second->getHeight ();
    std::vector<uint8_t> pixels (width * height * 3);
    bool initialized = false;
    int frame = 0;
#endif /* DEMOMODE */
}

void WallpaperApplication::updatePause () {
    const auto now = std::chrono::steady_clock::now ();
    const bool pause = this->m_context.state.general.keepRunning
	&& this->m_videoDriver->getFrameCounter () >= FRAMES_BEFORE_PAUSE
	&& !this->m_renderContext->isWaitingForPictures ()
	&& ((this->m_pauseRequested && now >= this->m_drawUntil) || this->m_fullScreenDetector->anythingFullscreen ());

    if (pause == this->m_isPaused) {
	return;
    }

    this->m_isPaused = pause;

    if (pause) {
	this->m_pauseStart = now;
    } else {
	const auto duration = now - this->m_pauseStart;

	this->m_timePaused += std::chrono::duration<float> (duration).count ();

	// account for paused duration in playlist timers
	for (auto& playlist : this->m_activePlaylists | std::views::values) {
	    if (!playlist.definition.settings.updateOnPause) {
		playlist.nextSwitch += duration;
		playlist.lastUpdate += duration;
	    }
	}
    }

    this->m_renderContext->setPause (pause);
    this->m_videoDriver->setPaused (pause);
}

void WallpaperApplication::applyAudio () {
    const auto& settings = this->m_context.settings.audio;
    const int volume = settings.enabled && !this->m_pauseRequested ? settings.volume : 0;

    this->m_context.state.audio.enabled = settings.enabled;
    this->m_context.state.audio.volume = volume;

    if (settings.enabled) {
	// no device was opened if there was no sound until now
	for (const auto& project : this->m_backgrounds | std::views::values) {
	    this->ensureAudioForProject (*project);
	}
    }

    this->m_audioDriver->setPaused (volume == 0);
    this->m_renderContext->setVolume (volume / 128.0);
}

void WallpaperApplication::render () {
    this->checkPropertyReload ();

    if (this->m_controlSocket) {
	this->m_controlSocket->poll ();
	this->announceScreens ();
	this->announceShortcuts ();
    }

    this->followScreenSizes ();

    static time_t seconds;
    static struct tm* timeinfo;

    this->updatePause ();

    if (this->m_isPaused) {
	this->m_videoDriver->dispatchWhilePaused ();

	// the browser has more to do than drawing
	if (this->m_browserContext) {
	    CefDoMessageLoopWork ();
	}

	if (this->m_videoDriver->closeRequested ()) {
	    sLog.out ("Stop requested by driver");
	    this->m_context.state.general.keepRunning = false;
	}

	return;
    } else {
	// update g_Daytime
	time (&seconds);
	timeinfo = localtime (&seconds);
	g_Daytime = static_cast<float> ((timeinfo->tm_hour * 60) + timeinfo->tm_min) / (24.0f * 60.0f);

	// keep track of the previous frame's time
	g_TimeLast = g_Time;
	// calculate the current time value
	const float now = m_videoDriver->getRenderTime () - this->m_timePaused;
	if (!this->m_timeStarted.has_value ()) {
	    this->m_timeStarted = now;
	}
	g_Time = now - *this->m_timeStarted;
	// update audio recorder
	m_audioDriver->update ();
	// update the media source
	m_mediaSource->update ();
	// update input information
	m_videoDriver->getInputContext ().update ();
	// process driver events
	m_videoDriver->dispatchEventQueue ();

	if (m_videoDriver->closeRequested ()) {
	    sLog.out ("Stop requested by driver");
	    this->m_context.state.general.keepRunning = false;
	}

#if DEMOMODE
	// wait for a full render cycle before actually starting
	// this gives some extra time for video and web decoders to set themselves up
	// because of size changes
	if (m_videoDriver->getFrameCounter () > (uint32_t)this->m_context.settings.render.maximumFPS) {
	    if (!initialized) {
		width = this->m_renderContext->getWallpapers ().begin ()->second->getWidth ();
		height = this->m_renderContext->getWallpapers ().begin ()->second->getHeight ();
		pixels.reserve (width * height * 3);
		init_encoder ("output.webm", width, height);
		initialized = true;
	    }

	    glBindFramebuffer (
		GL_FRAMEBUFFER, this->m_renderContext->getWallpapers ().begin ()->second->getWallpaperFramebuffer ()
	    );

	    glPixelStorei (GL_PACK_ALIGNMENT, 1);
	    glReadPixels (0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data ());
	    write_video_frame (pixels.data ());
	    frame++;

	    // stop after the given framecount
	    if (frame >= FRAME_COUNT) {
		this->m_context.state.general.keepRunning = false;
	    }
	}
#endif /* DEMOMODE */
    }

    this->updatePlaylists ();

    const auto& screenshot = this->m_context.settings.screenshot;

    if (!screenshot.take) {
	return;
    }

    if (this->m_screenShotTaken) {
	const std::chrono::duration<float> passed = std::chrono::steady_clock::now () - this->m_screenShotTime;

	if (screenshot.every > 0.0f && passed.count () >= screenshot.every) {
	    this->m_screenShotTime = std::chrono::steady_clock::now ();
	    this->takeScreenshot (screenshot.path);
	}

	return;
    }

    if (this->m_videoDriver->getFrameCounter () < this->m_nextFrameScreenshot) {
	return;
    }

    // The configured delay only guarantees enough of THIS app's own render frames have passed —
    // for web wallpapers that says nothing about whether CEF's async page load (subprocess
    // spin-up, network fetches) has actually finished, since the two aren't tied together. Wait
    // for real completion instead, bounded so a wallpaper that never fires OnLoadEnd can't stall
    // the screenshot forever.
    const uint32_t frameCounter = this->m_videoDriver->getFrameCounter ();

    if (!this->allWebWallpapersLoaded ()) {
	if (frameCounter < this->m_nextFrameScreenshot + MAX_WEB_LOAD_WAIT_FRAMES) {
	    return;
	}
	// Timed out waiting for a page to finish loading — capture whatever's there rather than
	// stalling forever on a broken/never-resolving wallpaper.
    } else {
	// OnLoadEnd firing only means the document itself loaded — pages commonly do further
	// async work afterward (fetching a 3D model, initializing WebGL) before anything is
	// actually visible, so give it a settle window measured from real load completion.
	if (this->m_webWallpapersLoadedAtFrame == 0) {
	    this->m_webWallpapersLoadedAtFrame = frameCounter;
	}
	if (frameCounter < this->m_webWallpapersLoadedAtFrame + WEB_SETTLE_FRAMES) {
	    return;
	}
    }

    this->takeScreenshot (screenshot.path);
    this->m_screenShotTaken = true;
    this->m_screenShotTime = std::chrono::steady_clock::now ();
}

void WallpaperApplication::cleanup () {
    sLog.out ("Stopping");

#if DEMOMODE
    close_encoder ();
#endif /* DEMOMODE */

    SDL_Quit ();
}

void WallpaperApplication::show () {
    setup ();
    while (this->m_context.state.general.keepRunning) {
	render ();
    }

    // Explicitly tear down the render context (and everything it owns --
    // CScene -> CSound -> AudioStream) here, before cleanup()'s SDL_Quit().
    // AudioStream's destructor joins its SDL-created audio_read_thread
    // (SDL_WaitThread), but that would otherwise only happen later, inside
    // ~WallpaperApplication() when `delete app` runs back in main() -- i.e.
    // AFTER SDL_Quit(). SDL_Quit() tearing down SDL's thread/audio subsystems
    // while that thread is still alive and running is what caused a
    // confirmed, reproducible SIGSEGV (audio_read_thread mid-loop when
    // SDL_Quit() invalidated state out from under it -- see #37). Resetting
    // the unique_ptr here is safe: the later implicit destructor just sees a
    // null pointer and no-ops.
    this->m_controlSocket.reset ();
    this->m_renderContext.reset ();

    cleanup ();
}

void WallpaperApplication::update (Render::Drivers::Output::OutputViewport* viewport) {
    // render the scene
    m_renderContext->render (viewport);
}

void WallpaperApplication::signal (int signal) {
    if (signal == SIGUSR1) {
	sLog.out ("Property reload requested by signal");
	this->m_reloadPropertiesRequested = true;
	return;
    }

    sLog.out ("Stop requested by signal ", signal);
    this->m_context.state.general.keepRunning = false;
}

const std::map<std::string, ProjectUniquePtr>& WallpaperApplication::getBackgrounds () const {
    return this->m_backgrounds;
}

ApplicationContext& WallpaperApplication::getContext () const { return this->m_context; }

const WallpaperEngine::Render::Drivers::Output::Output& WallpaperApplication::getOutput () const {
    return this->m_renderContext->getOutput ();
}

void WallpaperApplication::setDestinationFramebuffer (GLuint framebuffer) {
    this->m_destinationFramebuffer = framebuffer;
    // Update all wallpapers with the new destination framebuffer
    for (const auto& [screen, wallpaper] : this->m_renderContext->getWallpapers ()) {
	wallpaper->setDestinationFramebuffer (framebuffer);
    };
}

GLuint WallpaperApplication::getDestinationFramebuffer () const { return this->m_destinationFramebuffer; }