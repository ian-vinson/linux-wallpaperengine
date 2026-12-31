#pragma once

#include <filesystem>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "TextureProvider.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/RenderContext.h"

using namespace WallpaperEngine::Render;

namespace WallpaperEngine::Assets {
class AssetLocator;
}

namespace WallpaperEngine::Render {
class AlbumTexture;
namespace Helpers {
    class ContextAware;
}

class RenderContext;

class TextureCache final : Helpers::ContextAware {
public:
    explicit TextureCache (RenderContext& context);
    ~TextureCache () override;

    /**
     * Checks if the given texture was already loaded and returns it
     * If the texture was not loaded yet, it tries to load it from the container
     *
     * @param filename
     * @param assets the files of the wallpaper that asks for it
     * @return
     */
    std::shared_ptr<const TextureProvider> resolve (const std::string& filename, const Assets::AssetLocator& assets);

    /**
     * Resolves a user-configurable texture slot (launcher icons, custom images, etc).
     * Unlike resolve(), an unconfigured slot is not an error: it falls back to a
     * cached 1x1 transparent texture instead of throwing, since the wallpaper must
     * still render sensibly before the user has set a value for the slot.
     *
     * @param filename
     * @return
     */
    std::shared_ptr<const TextureProvider>
    resolveUserTexture (const std::string& filename, const Assets::AssetLocator& assets);

    /** @see RenderContext::resolveFile */
    std::shared_ptr<const TextureProvider>
    resolveFile (const std::filesystem::path& path, const Assets::AssetLocator& assets);

    /**
     * Forgets the textures of every wallpaper that isn't in the list
     *
     * @param scopes the asset scopes that are still in use
     */
    void releaseExcept (const std::set<std::string>& scopes);

    /**
     * Registers a texture in the cache for all the wallpapers
     *
     * @param name
     * @param texture
     */
    void store (const std::string& name, std::shared_ptr<const TextureProvider> texture);

    /**
     * Advances every cached texture's contents (video-backed textures decode their next frame
     * here; anything else is a no-op). Must run once per frame so video textures referenced only
     * as effect/material inputs (day/night blend textures, etc) actually get ticked — an object's
     * own primary texture is already ticked separately via CScene's per-object update, but calling
     * update() twice on the same texture is harmless (CTexture::update() just re-renders the
     * current frame), so no de-duplication is needed here.
     */
    void updateAll () const;

private:
    /**
     * @return A cached 1x1 fully transparent texture used as a placeholder for
     * unconfigured user texture slots
     */
    std::shared_ptr<const TextureProvider> resolveTransparentPlaceholder ();

    /** The previous album thumbnail texture */
    std::shared_ptr<const AlbumTexture> m_previousThumbnail = nullptr;
    /** The current album thumbnail texture */
    std::shared_ptr<const AlbumTexture> m_currentThumbnail = nullptr;
    /** Asset scope and name of the texture. Textures that don't belong to any wallpaper have an empty scope */
    using Key = std::pair<std::string, std::string>;
    /** Cached textures */
    std::map<Key, std::shared_ptr<const TextureProvider>> m_textureCache = {};
    /** The callback to de-register media events */
    std::function<void ()> m_mediaCallback;
};
} // namespace WallpaperEngine::Render
