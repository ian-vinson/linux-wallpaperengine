#pragma once

#include <atomic>
#include <chrono>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/ControlSocket.h"
#include "WallpaperEngine/Assets/AssetLocator.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Render/Drivers/Detectors/FullScreenDetector.h"
#include "WallpaperEngine/Render/Drivers/GLFWOpenGLDriver.h"
#include "WallpaperEngine/Render/Drivers/Output/GLFWWindowOutput.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Audio/Drivers/AudioDriver.h"

#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/WebBrowser/WebBrowserContext.h"

#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Media/MediaSource.h"

#include <set>

namespace WallpaperEngine::Render {
class CWallpaper;
}

namespace WallpaperEngine::Application {

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Data::Model;
/** Ends loading a wallpaper that isn't needed any more. Not an error, so nothing that handles those stops it */
struct LoadingStopped { };

/**
 * Small wrapper class over the actual wallpaper's main application skeleton
 */
class WallpaperApplication {
public:
    explicit WallpaperApplication (ApplicationContext& context);

    /**
     * Prepares the application for rendering.
     */
    void setup ();
    /**
     * Renders a frame of the application.
     */
    void render ();
    /**
     * Cleans up all the resources used by the application.
     */
    static void cleanup ();
    /**
     * Shows the application until it's closed
     */
    void show ();
    /**
     * For wallpapers to call from time to time while they load. When one is loaded again for another size, this keeps
     * the old picture on the whole screen
     *
     * @throws LoadingStopped if the size changed once more, or something covers the wallpapers now
     */
    void whileLoading ();
    /**
     * Handles a OS signal sent to this PID
     *
     * @param signal
     */
    void signal (int signal);
    /**
     * @return Maps screens to loaded backgrounds
     */
    [[nodiscard]] const std::map<std::string, ProjectUniquePtr>& getBackgrounds () const;
    /**
     * @return The current application context
     */
    [[nodiscard]] ApplicationContext& getContext () const;
    /**
     * Renders a frame
     */
    void update (Render::Drivers::Output::OutputViewport* viewport);
    /**
     * Recomputes the area each span group covers from the outputs present now. Called when an output
     * (re)appears, as a span group member missing at startup or moved since then would otherwise get the
     * wrong part of the wallpaper.
     */
    void updateSpanBounds ();
    /**
     * Gets the output
     */
    [[nodiscard]] const WallpaperEngine::Render::Drivers::Output::Output& getOutput () const;
    /**
     * Sets the destination framebuffer for rendering. If not called, the default framebuffer will be used.
     */
    void setDestinationFramebuffer (GLuint framebuffer);

    /**
     * Gets the currently set destination framebuffer for rendering. If not set, returns 0 (the default framebuffer).
     */
    [[nodiscard]] GLuint getDestinationFramebuffer () const;

private:
    /**
     * Sets up an asset locator for the given background
     *
     * @param bg
     */
    AssetLocatorUniquePtr setupAssetLocator (const std::string& bg) const;
    /**
     * Initializes subsystems required for application operation
     */
    void initializeSubsystems ();

    /**
     * Loads projects based off the settings
     */
    void loadBackgrounds ();
    /**
     * Loads the given project
     *
     * @param bg
     * @return
     */
    [[nodiscard]] ProjectUniquePtr loadBackground (const std::string& bg);
    /**
     * Prepares all background's values and updates their properties if required
     */
    void setupProperties ();
    /**
     * Updates the properties for the given background based on the current context. When
     * --list-properties --format=json is active, returns the project's properties as JSON
     * (name -> Property::dumpJson()); the return value is otherwise an empty object and can
     * be ignored.
     *
     * @param project
     * @param overrides values by property name
     */
    nlohmann::json
    setupPropertiesForProject (const Project& project, const std::map<std::string, std::string>& overrides);
    /**
     * Changes properties of a wallpaper that's already running
     *
     * @param screen the key in m_backgrounds
     * @param project
     * @param overrides JSON object with the values by property name
     */
    void applyProperties (const std::string& screen, const Project& project, const nlohmann::json& overrides);
    /**
     * Creates the renderer for a project with the display settings of the given screen
     */
    std::unique_ptr<Render::CWallpaper> createWallpaper (const std::string& screen, const Project& project);
    /** Shows the loaded wallpaper of a span group on all of its screens */
    void showSpan (const ApplicationContext::SpanGroup& spanGroup, const Project& project, const glm::ivec4& bounds);
    /** @return How many pixels a screen has. If it's off, all the others together */
    [[nodiscard]] glm::ivec2 screenSize (const std::string& screen) const;
    /**
     * @return How many pixels a span group has. Its bounds don't count them if the desktop is scaled, so its sharpest
     *         screen decides
     */
    [[nodiscard]] glm::ivec2 spanSize (const ApplicationContext::SpanGroup& spanGroup, const glm::ivec4& bounds) const;
    /** Updates what span groups cover, and loads what was made for the size of its screen again once that changes */
    void followScreenSizes ();
    /** Updates what span groups cover */
    void followSpanBounds ();
    /** @return The size a wallpaper should be made for, by its key in m_backgrounds. Nothing if its screen is off */
    [[nodiscard]] std::optional<glm::ivec2> wantedSize (const std::string& background) const;
    /** @return Whether a game or something else covers the wallpapers, so nobody sees them */
    [[nodiscard]] bool isCovered () const;
    /** Loads the wallpaper of a screen or span group again, by its key in m_backgrounds */
    void loadAgain (const std::string& background);
    /** Lets go of the textures no wallpaper uses any more */
    void releaseOldTextures ();
    /**
     * Replaces the wallpaper of a screen. Throws and keeps the current one if the new one can't be loaded
     *
     * @param transition How the current one goes away, nothing for at once
     */
    void showWallpaper (
	const std::string& screen, const std::filesystem::path& path,
	const std::map<std::string, std::string>& properties,
	const std::optional<Render::Transition::Settings>& transition = std::nullopt
    );
    /**
     * Starts listening for control requests if --control-socket was used
     */
    void setupControlSocket ();
    /** Pauses if a client or a fullscreen window wants that, and goes on otherwise */
    void updatePause ();
    /** Applies the volume, and whether there is any sound, to everything that plays */
    void applyAudio ();
    /** Tells clients of the control socket when screens come, go, move or change size */
    void announceScreens ();
    /** Tells clients of the control socket which shortcuts were clicked. What they open is up to them */
    void announceShortcuts ();
    /**
     * @return The answer to the request, see docs/CONTROL_SOCKET.md
     */
    std::optional<nlohmann::json> handleControlRequest (const nlohmann::json& request);
    /** A brush changed a part of what was painted in a wallpaper made with Mural */
    nlohmann::json paintMask (const nlohmann::json& request);
    /**
     * Checks whether a SIGUSR1-triggered property reload is pending and, if so, re-reads
     * --properties-file, applies any changed values, and dispatches applyUserProperties()
     * to the affected scripts. No-op if no reload is pending.
     */
    void checkPropertyReload ();
    /**
     * Translates an m_backgrounds key into the key RenderContext::getWallpapers() actually uses.
     *
     * For a regular --screen-root background these are the same string. For a --screen-span group,
     * m_backgrounds keys the loaded Project as "span:<firstScreen>", but getWallpapers() registers
     * the group's single shared CWallpaper under each real screen name individually (never under the
     * "span:" key) — so this resolves the m_backgrounds key back to that first real screen name.
     * All screens in a span group point at the identical CWallpaper instance, so any one of them is a
     * valid lookup key.
     *
     * @param backgroundKey a key from m_backgrounds
     * @return the corresponding key to look up in RenderContext::getWallpapers()
     */
    [[nodiscard]] std::string resolveWallpaperLookupKey (const std::string& backgroundKey) const;
    /**
     * Prepares CEF browser to be used
     */
    void setupBrowser ();
    /**
     * Prepares desktop environment-related things (like render, window, fullscreen detector, etc)
     */
    void setupOutput ();
    /**
     * Prepares all audio-related things (like detector, output, etc)
     */
    void setupAudio ();
    /**
     * Prepares the render-context of all the backgrounds so they can be displayed on the screen
     */
    void prepareOutputs ();
    /**
     * @param logMissing Whether to log what is found, and the group's screens that have no output
     * @return The bounding box (x, y, width, height) of the span group's outputs that are present, if any
     */
    [[nodiscard]] std::optional<glm::ivec4>
    spanBounds (const ApplicationContext::SpanGroup& spanGroup, bool logMissing) const;
    /**
     * Prepares output debugging for all opengl errors
     */
    void setupOpenGLDebugging ();
    /**
     * Takes an screenshot of the background and saves it to the specified path
     *
     * @param filename
     */
    void takeScreenshot (const std::filesystem::path& filename) const;

    /**
     * Whether every currently-active CWeb wallpaper has finished loading its main frame
     * (CefLoadHandler::OnLoadEnd). Always true if there are no web wallpapers active. CEF's page
     * load is async and can take real wall-clock time with no fixed relationship to this app's
     * own render-loop frame count, so --screenshot must not assume a frame-count delay alone
     * means a web wallpaper's content actually exists yet — see m_nextFrameScreenshot's use.
     */
    [[nodiscard]] bool allWebWallpapersLoaded () const;

    struct ActivePlaylist {
	ApplicationContext::PlaylistDefinition definition;
	std::vector<std::size_t> order;
	std::size_t orderIndex = 0;
	std::chrono::steady_clock::time_point nextSwitch;
	std::chrono::steady_clock::time_point lastUpdate;
	std::set<std::size_t> failedIndices;
    };

    void initializePlaylists ();
    void updatePlaylists ();
    void advancePlaylist (
	const std::string& screen, ActivePlaylist& playlist, const std::chrono::steady_clock::time_point& now
    );
    bool selectNextCandidate (ActivePlaylist& playlist, std::size_t& outOrderIndex);
    bool preflightWallpaper (const std::string& path);
    std::vector<std::size_t> buildPlaylistOrder (const ApplicationContext::PlaylistDefinition& definition);
    void ensureBrowserForProject (const Project& project);
    /**
     * Upgrades the audio driver from the no-op driver to a real SDL-backed one the first time a
     * loaded background actually contains a sound object (e.g. a playlist rotating in a scene
     * wallpaper with sound after starting on a video-only/silent one). Never downgrades, to avoid
     * tearing down live streams.
     *
     * @param project
     */
    void ensureAudioForProject (const Project& project);
    bool makeAnyViewportCurrent () const;

    /** Version of the control protocol, goes up when something stops working the way it did */

    /** The application context that contains the current app settings */
    ApplicationContext& m_context;
    /** Maps screens to backgrounds */
    std::map<std::string, ProjectUniquePtr> m_backgrounds {};
    std::map<std::string, ActivePlaylist> m_activePlaylists {};

    std::unique_ptr<WallpaperEngine::Audio::Drivers::Detectors::AudioPlayingDetector> m_audioDetector = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::AudioContext> m_audioContext = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::Drivers::AudioDriver> m_audioDriver = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> m_audioRecorder = nullptr;
    std::unique_ptr<WallpaperEngine::Render::RenderContext> m_renderContext = nullptr;
    std::unique_ptr<WallpaperEngine::Render::Drivers::VideoDriver> m_videoDriver = nullptr;
    std::unique_ptr<WallpaperEngine::Render::Drivers::Detectors::FullScreenDetector> m_fullScreenDetector = nullptr;
    std::unique_ptr<WallpaperEngine::WebBrowser::WebBrowserContext> m_browserContext = nullptr;
    std::unique_ptr<WallpaperEngine::Media::MediaSource> m_mediaSource = nullptr;
    std::unique_ptr<ControlSocket> m_controlSocket = nullptr;
    /** The screens clients of the control socket were last told about */
    std::map<std::string, glm::ivec4> m_announcedScreens = {};
    std::mt19937 m_playlistRng { std::random_device {}() };
    std::atomic<bool> m_reloadPropertiesRequested = false;
    bool m_isPaused = false;
    bool m_screenShotTaken = false;
    std::chrono::steady_clock::time_point m_screenShotTime {};
    uint32_t m_nextFrameScreenshot = 0;
    // Hard cap on how many extra frames --screenshot will wait for web wallpapers to finish
    // loading beyond m_nextFrameScreenshot, so a wallpaper whose page never fires OnLoadEnd
    // (broken content, network never resolving, etc.) can't stall the screenshot forever.
    static constexpr uint32_t MAX_WEB_LOAD_WAIT_FRAMES = 600;
    // CefLoadHandler::OnLoadEnd only means the HTML/JS/CSS document itself finished loading —
    // many real pages then do further async work afterward (fetching a 3D model, waiting on a
    // WebGL/canvas init) before anything is actually visible. Give the page this many additional
    // frames after OnLoadEnd fires to let that settle before capturing.
    static constexpr uint32_t WEB_SETTLE_FRAMES = 90;
    // 0 = not yet observed loaded for the current screenshot request; set the first time
    // allWebWallpapersLoaded() returns true, so WEB_SETTLE_FRAMES is measured from actual load
    // completion rather than from process start.
    uint32_t m_webWallpapersLoadedAtFrame = 0;
    std::chrono::steady_clock::time_point m_pauseStart {};
    /** Whether a client of the control socket wants everything to stand still */
    bool m_pauseRequested = false;
    /** Something new to look at is drawn until then, even if a client paused */
    std::chrono::steady_clock::time_point m_drawUntil {};
    /** How much of the driver's time was spent paused, animations go on where they stopped */
    float m_timePaused = 0.0f;
    /** When the first frame was drawn, which is where the time of wallpapers begins */
    std::optional<float> m_timeStarted = std::nullopt;
    /** What was asked for on each screen, to load a wallpaper again with it */
    std::map<std::string, std::map<std::string, std::string>> m_chosenProperties = {};
    /** What each wallpaper was made for: the size of its screen, or of the bounds of its span group */
    std::map<std::string, glm::ivec2> m_madeFor = {};
    /** Screens that have another size now, and since when. It can change several times in a row */
    std::map<std::string, std::pair<glm::ivec2, std::chrono::steady_clock::time_point>> m_resized = {};
    static constexpr std::chrono::milliseconds RESIZE_SETTLE_TIME { 500 };
    /** The wallpaper that's loaded again right now, and the size it's made for */
    std::optional<std::pair<std::string, glm::ivec2>> m_loadingAgain = std::nullopt;
    GLuint m_destinationFramebuffer = 0;
};
} // namespace WallpaperEngine::Application
