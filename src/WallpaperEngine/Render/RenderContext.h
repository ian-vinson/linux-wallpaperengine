#pragma once

#include <filesystem>

#include <glm/vec4.hpp>
#include <memory>
#include <set>
#include <vector>

#include "TextureCache.h"
#include "Transition.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"
#include "WallpaperEngine/Render/Drivers/Output/Output.h"
#include "WallpaperEngine/Render/Drivers/Output/OutputViewport.h"
#include "WallpaperEngine/Render/Drivers/VideoDriver.h"

namespace WallpaperEngine {
namespace Assets {
    class AssetLocator;
}
namespace Application {
    class WallpaperApplication;
}
namespace Media {
    class MediaSource;
}

namespace Render {
    namespace Drivers {
	class VideoDriver;

	namespace Output {
	    class Output;
	    class OutputViewport;
	} // namespace Output
    } // namespace Drivers

    class CWallpaper;
    class TextureCache;
    class PreviewOutput;

    class RenderContext {
    public:
	RenderContext (Drivers::VideoDriver& driver, WallpaperApplication& app, Media::MediaSource& mediaSource);

	void render (Drivers::Output::OutputViewport* viewport);
	/** @return Whether there is a preview, and it can have this size */
	bool resizePreview (const glm::ivec2& size);
	void setWallpaper (const std::string& display, std::shared_ptr<CWallpaper> wallpaper);
	/**
	 * Keeps the picture a screen shows now, to go from there to the wallpaper that is set next. Without a picture
	 * there is no transition
	 *
	 * @param settings Nothing for the new wallpaper to be there at once
	 */
	void startTransition (
	    const std::string& display, const std::optional<Transition::Settings>& settings,
	    const Assets::AssetLocator& assets
	);
	void setPause (bool newState) const;
	/** @see WallpaperApplication::whileLoading */
	void whileLoading () const;
	/** @return Whether a wallpaper hasn't drawn its first picture yet, see CWallpaper::isWaitingForPicture */
	[[nodiscard]] bool isWaitingForPictures () const;
	/** @see CWallpaper::setVolume */
	void setVolume (double volume) const;
	[[nodiscard]] Input::InputContext& getInputContext () const;
	[[nodiscard]] const WallpaperApplication& getApp () const;
	[[nodiscard]] const Drivers::VideoDriver& getDriver () const;
	[[nodiscard]] const Drivers::Output::Output& getOutput () const;
	[[nodiscard]] std::shared_ptr<const TextureProvider>
	resolveTexture (const std::string& name, const Assets::AssetLocator& assets) const;
	[[nodiscard]] std::shared_ptr<const TextureProvider>
	resolveUserTexture (const std::string& name, const Assets::AssetLocator& assets) const;
	/**
	 * @param path A picture or video anywhere on the computer
	 * @param assets The wallpaper that uses it
	 * @throws std::runtime_error if it can't be read
	 */
	[[nodiscard]] std::shared_ptr<const TextureProvider>
	resolveFile (const std::filesystem::path& path, const Assets::AssetLocator& assets) const;
	/**
	 * Forgets the cached textures of every wallpaper that isn't in the list
	 *
	 * @param scopes the asset scopes that are still in use
	 */
	void releaseTexturesExcept (const std::set<std::string>& scopes) const;
	void updateAllTextures () const;
	[[nodiscard]] const std::map<std::string, std::shared_ptr<CWallpaper>>& getWallpapers () const;
	[[nodiscard]] Media::MediaSource& getMediaSource () const;

    private:
	/** Draws the wallpaper and what's left of the one before */
	void draw (
	    const Drivers::Output::OutputViewport& viewport, CWallpaper& wallpaper, GLuint framebuffer,
	    const glm::ivec4& area
	);

	/** Video driver in use */
	Drivers::VideoDriver& m_driver;
	/** Maps screen -> wallpaper list */
	std::map<std::string, std::shared_ptr<CWallpaper>> m_wallpapers = {};
	/** What's left of the wallpaper before, by screen */
	std::map<std::string, std::unique_ptr<Transition>> m_transitions = {};
	/** Viewport names already logged as missing from m_wallpapers, so render() only warns once per name */
	std::set<std::string> m_loggedMissingViewports = {};
	/** App that holds the render context */
	WallpaperApplication& m_app;
	/** Source for the media playback information */
	Media::MediaSource& m_mediaSource;
	/** Where other programs find the newest picture, if somebody wants that */
	std::shared_ptr<PreviewOutput> m_preview;
	/** Texture cache for the render */
	std::unique_ptr<TextureCache> m_textureCache = nullptr;
    };
} // namespace Render
} // namespace WallpaperEngine
