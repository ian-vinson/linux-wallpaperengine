#pragma once

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "ApplicationState.h"
#include "WallpaperEngine/Data/JSON.h"

#include "../Render/TextureProvider.h"
#include "WallpaperEngine/Render/DisplaySettings.h"
#include "WallpaperEngine/Render/WallpaperState.h"

#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Application {
using namespace WallpaperEngine::Data::Assets;

/** How much bright things shine on what is around them */
enum class GlowLevel {
    Off,
    /** The simple one, also for scenes that have a better one */
    Plain,
    /** Scenes with HDR can be brighter than white, and get their own glow */
    Bright,
};

/** The levels mean the same as the settings of Wallpaper Engine, see docs/rendering/QUALITY.md */
struct QualitySettings {
    /** How many points of every pixel are drawn in scenes with models */
    int samples = 1;
    /** Leaves out the biggest version of the textures that have smaller ones */
    bool halfTextures = false;
    GlowLevel glow = GlowLevel::Bright;
    bool reflections = true;
};

/**
 * Wayland-only: true when running under niri, detected via the $NIRI_SOCKET
 * env var niri sets for every process it spawns (the same convention as
 * $SWAYSOCK on sway or $HYPRLAND_INSTANCE_SIGNATURE on Hyprland). niri's
 * `place-within-backdrop` layer-rule is the one documented case where the
 * wlr-layer-shell `bottom` layer is actually the better default (see #585) —
 * everywhere else `background` is the architecturally correct layer for a
 * wallpaper surface (see #370: KWin maps `bottom` one layer above its own
 * desktop-icon surface, hiding icons and swallowing right-clicks on KDE).
 */
inline bool isRunningUnderNiri () {
    const char* socket = std::getenv ("NIRI_SOCKET");
    return socket != nullptr && socket[0] != '\0';
}

/**
 * Application information as parsed off the command line arguments
 */
class ApplicationContext {
public:
    ApplicationContext (int argc, char* argv[]);

    /**
     * Parses the given argc and argv and builds settings for the app
     */
    void loadSettingsFromArgv ();

    /**
     * @param value stretch, fit, fill or default
     * @return The scaling mode with that name, throws if there's none
     */
    static WallpaperEngine::Render::WallpaperState::TextureUVsScaling parseScalingMode (const std::string& value);

    enum WINDOW_MODE {
	/** Default window mode */
	NORMAL_WINDOW = 0,
	/** Draw to the window server desktop */
	DESKTOP_BACKGROUND = 1,
	/** Explicit window mode with specified geometry */
	EXPLICIT_WINDOW = 2,
    };

    /**
     * Wayland-only: which wlr-layer-shell layer to anchor the wallpaper surface to.
     * Different compositors treat layers differently; e.g. niri's
     * `place-within-backdrop` layer-rule only applies to BACKGROUND surfaces.
     */
    enum WAYLAND_LAYER {
	WAYLAND_LAYER_BACKGROUND = 0,
	WAYLAND_LAYER_BOTTOM = 1,
	WAYLAND_LAYER_TOP = 2,
	WAYLAND_LAYER_OVERLAY = 3,
    };

    struct PlaylistSettings {
	uint32_t delayMinutes = 60;
	std::string mode = "timer";
	std::string order = "sequential";
	bool updateOnPause = false;
	bool videoSequence = false;
    };

    struct PlaylistDefinition {
	std::string name;
	std::vector<std::filesystem::path> items;
	PlaylistSettings settings;
    };

    struct SpanGroup {
	std::vector<std::string> screens;
	std::filesystem::path background;
	WallpaperEngine::Render::WallpaperState::TextureUVsScaling scaling
	    = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs;
	TextureFlags clamp = TextureFlags_ClampUVs;
	float offsetX = 0.0f;
	float offsetY = 0.0f;
	float contrast = 1.0f;
	float saturation = 1.0f;
	glm::vec3 borderColour = { 0.0f, 0.0f, 0.0f };
	WallpaperEngine::Render::DisplaySettings display = {};
    };

    struct {
	/**
	 * General settings
	 */
	struct {
	    /** If the user requested a list of properties for the given background */
	    bool onlyListProperties;
	    /** If the user requested a dump of the background structure */
	    bool dumpStructure;
	    /** Output format for --list-properties/--dump-structure: false = text (default), true = json */
	    bool introspectionJson;
	    /** If the engine should only describe itself */
	    bool onlyCapabilities;
	    /** If the user requested the particles to be deactivated */
	    bool disableParticles;
	    /** Path to a .pkg file to validate and dump (--pkg-validate); empty = not requested */
	    std::filesystem::path pkgValidatePath;
	    /** The path to the assets folder */
	    std::filesystem::path assets;
	    /** Background to load (provided as the final argument) as fallback for multi-screen setups */
	    std::filesystem::path defaultBackground;
	    /** The backgrounds specified for different screens */
	    std::map<std::string, std::filesystem::path> screenBackgrounds;
	    /** Properties to change values for */
	    std::map<std::string, std::string> properties;
	    /** Path to a JSON file of property overrides, live-reloadable via SIGUSR1. Nested by screen/background
	     *  key (matching each m_backgrounds entry: a --screen-root screen name, or "span:<firstScreen>" for a
	     *  --screen-span group), e.g. {"DP-3": {"speed": "2.0"}}, so properties of the same name on different
	     *  backgrounds don't collide. */
	    std::string propertiesFile;
	    /** Where to listen for control requests (--control-socket), empty to not listen at all */
	    std::string controlSocket;
	    /** The scaling mode for different screens */
	    std::map<std::string, WallpaperEngine::Render::WallpaperState::TextureUVsScaling> screenScalings;
	    /** The clamping mode for different screens */
	    std::map<std::string, TextureFlags> screenClamps;
	    /** The horizontal UV offset for different screens (--offset-x) */
	    std::map<std::string, float> screenOffsetsX;
	    /** The vertical UV offset for different screens (--offset-y) */
	    std::map<std::string, float> screenOffsetsY;
	    /** Contrast multiplier for different screens (--contrast) */
	    std::map<std::string, float> screenContrasts;
	    /** Saturation multiplier for different screens (--saturation) */
	    std::map<std::string, float> screenSaturations;
	    /** Border colour shown in empty/letterboxed areas for different screens (--border-colour) */
	    std::map<std::string, glm::vec3> screenBorderColours;
	    /** Properties of single backgrounds (--screen-properties), on top of the ones for all */
	    std::map<std::string, std::map<std::string, std::string>> screenProperties;
	    /** How to show the background (--display). The key is empty in window mode */
	    std::map<std::string, WallpaperEngine::Render::DisplaySettings> screenDisplays;
	    /** Playlists selected per screen */
	    std::map<std::string, PlaylistDefinition> screenPlaylists;
	    /** Playlist used in window mode */
	    std::optional<PlaylistDefinition> defaultPlaylist;
	    /** Span groups: multiple monitors sharing one stretched wallpaper */
	    std::vector<SpanGroup> spanGroups;
	} general;

	/**
	 * Render settings
	 */
	struct {
	    /** The mode to run the background in */
	    WINDOW_MODE mode;
	    /** Maximum FPS */
	    int maximumFPS;
	    /** Hardware decoder passed to libmpv */
	    std::string hwdec;
	    /** Indicates if pausing should happen when something goes fullscreen */
	    bool pauseOnFullscreen;
	    /**
	     * Wayland-only: if true, only consider fullscreen toplevels that are also activated.
	     * Useful for compositors with "virtual" fullscreen windows (e.g. scrollable tiling).
	     */
	    bool pauseOnFullscreenOnlyWhenActive;
	    /**
	     * Wayland-only: list of app_id substrings to ignore for fullscreen pause.
	     * Example: "firefox" will match "org.mozilla.firefox".
	     */
	    std::vector<std::string> fullscreenPauseIgnoreAppIds;
	    /** Render debugging switches for scene compatibility work */
	    struct {
		bool baseOnly;
		bool noSolidFinal;
		bool passLog;
		std::optional<int> objectFilter;
		std::vector<int> skipObjects;
		std::vector<int> skipEffects;
	    } debug;

	    struct {
		/** The window size used in explicit window */
		glm::ivec4 geometry;
		/** Gives that window a title bar with this name, and lets Escape close it. Without one it has no frame
		 */
		std::string title;
		/** Draws without ever showing that window, to take pictures */
		bool hidden;
		TextureFlags clamp;
		WallpaperEngine::Render::WallpaperState::TextureUVsScaling scalingMode;
		/** Custom UV offset used in window mode (--offset-x/--offset-y) */
		float offsetX;
		float offsetY;
		/** Post-processing contrast/saturation/border-colour used in window mode */
		float contrast;
		float saturation;
		glm::vec3 borderColour;
	    } window;

	    struct {
		/** Which wlr-layer-shell layer to use for desktop backgrounds */
		WAYLAND_LAYER layer;
	    } wayland;

	    QualitySettings quality;
	} render;

	/**
	 * Audio settings
	 */
	struct {
	    /** If the audio system is enabled */
	    bool enabled;
	    /** Sound volume (0-128) */
	    int volume;
	    /** If the audio must be muted if something else is playing sound */
	    bool automute;
	    /** If audio processing can be enabled or not */
	    bool audioprocessing;
	} audio;

	/**
	 * Mouse input settings
	 */
	struct {
	    /** If the mouse movement is enabled */
	    bool enabled;
	    /** If the mouse parallax should be disabled */
	    bool disableparallax;
	} mouse;

	/**
	 * Screenshot settings
	 */
	struct {
	    /** If an screenshot should be taken */
	    bool take;
	    /** The frames to wait until the screenshot is taken */
	    uint32_t delay;
	    /** Seconds until the next one replaces it, 0 to take only one */
	    float every;
	    /** The path to where the screenshot must be saved */
	    std::filesystem::path path;
	} screenshot;

	/** A file in memory that always has the last picture, empty for none */
	std::filesystem::path preview;
    } settings = {
        .general = {
            .onlyListProperties = false,
            .dumpStructure = false,
            .introspectionJson = false,
            .onlyCapabilities = false,
            .disableParticles = false,
            .pkgValidatePath = "",
            .assets = "",
            .defaultBackground = "",
            .screenBackgrounds = {},
            .properties = {},
            .propertiesFile = "",
            .controlSocket = "",
            .screenScalings = {},
            .screenClamps = {},
            .screenOffsetsX = {},
            .screenOffsetsY = {},
            .screenContrasts = {},
            .screenSaturations = {},
            .screenBorderColours = {},
            .screenPlaylists = {},
            .defaultPlaylist = std::nullopt,
            .spanGroups = {},
        },
        .render = {
            .mode = NORMAL_WINDOW,
            .maximumFPS = 30,
            .hwdec = "auto",
            .pauseOnFullscreen = true,
            .pauseOnFullscreenOnlyWhenActive = false,
            .fullscreenPauseIgnoreAppIds = {},
            .debug = {
                .baseOnly = false,
                .noSolidFinal = false,
	                .passLog = false,
	                .objectFilter = std::nullopt,
	                .skipObjects = {},
	                .skipEffects = {},
	            },
            .window = {
                .geometry = {},
                .title = "",
                .hidden = false,
                .clamp = TextureFlags_ClampUVs,
                .scalingMode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs,
                .offsetX = 0.0f,
                .offsetY = 0.0f,
                .contrast = 1.0f,
                .saturation = 1.0f,
                .borderColour = { 0.0f, 0.0f, 0.0f },
            },
            .wayland = {
                .layer = isRunningUnderNiri () ? WAYLAND_LAYER_BOTTOM : WAYLAND_LAYER_BACKGROUND,
            },
        },
        .audio = {
            .enabled = true,
            .volume = 15,
            .automute = true,
            .audioprocessing = true,
        },
        .mouse = {
            .enabled = true,
            .disableparallax = false,
        },
        .screenshot = {
            .take = false,
            .delay = 5,
            .every = 0.0f,
            .path = "",
        },
        .preview = "",
    };

    ApplicationState state;

    [[nodiscard]] int getArgc () const;
    [[nodiscard]] char** getArgv () const;

private:
    /** Program argument count on startup */
    int m_argc;
    /** Program arguments on startup */
    char** m_argv;

    /**
     * Validates the assets folder and ensures a valid one is present
     */
    void validateAssets ();

    /**
     * Validates the screenshot settings
     */
    void validateScreenshot () const;

    /**
     * Validates a background parameter and returns the real bgIdOrPath to it
     *
     * @param bgIdOrPath
     * @return
     */
    static std::filesystem::path translateBackground (const std::string& bgIdOrPath);

    void loadPlaylistsFromConfig ();
    std::filesystem::path resolvePlaylistItemPath (const std::string& raw) const;
    std::filesystem::path configFilePath () const;
    std::optional<WallpaperEngine::Data::JSON::JSON> parseConfigJson (const std::filesystem::path& path) const;
    PlaylistSettings parsePlaylistSettings (const WallpaperEngine::Data::JSON::JSON& playlistJson) const;
    std::vector<std::filesystem::path>
    collectPlaylistItems (const WallpaperEngine::Data::JSON::JSON& playlistJson, const std::string& name) const;
    std::optional<PlaylistDefinition> buildPlaylistDefinition (
	const WallpaperEngine::Data::JSON::JSON& playlistJson, const std::string& fallbackName
    ) const;
    void registerPlaylist (PlaylistDefinition&& definition);
    [[nodiscard]] const PlaylistDefinition& getPlaylistFromConfig (const std::string& name);

    std::map<std::string, PlaylistDefinition> m_configPlaylists;
    bool m_loadedConfigPlaylists = false;
};
} // namespace WallpaperEngine::Application
