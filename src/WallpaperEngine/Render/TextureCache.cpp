#include "TextureCache.h"

#include "AlbumTexture.h"
#include "WallpaperEngine/FileSystem/Container.h"

#include "CTexture.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Parsers/CreationParser.h"
#include "WallpaperEngine/Data/Parsers/TextureParser.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include <stb_image.h>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Assets;

TextureCache::TextureCache (RenderContext& context) : Helpers::ContextAware (context) {
    // these textures are special cases, so make sure they're created only upon request
    this->m_currentThumbnail = std::make_shared<AlbumTexture> (this->getContext ());

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_currentThumbnail->getTextureID (0), -1, "$mediaThumbnail");
#endif

    this->m_previousThumbnail = std::make_shared<AlbumTexture> (this->getContext ());

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_previousThumbnail->getTextureID (0), -1, "$mediaPreviousThumbnail");
#endif

    // load the latest texture (if available)
    this->m_currentThumbnail->load ();

    // add these to the cache and return the right one
    this->store ("$mediaThumbnail", this->m_currentThumbnail);
    this->store ("$mediaPreviousThumbnail", this->m_previousThumbnail);

    this->m_mediaCallback = this->getContext ().getMediaSource ().addAlbumArtListener (
	[this] (const Media::MediaSource::MediaInfo& data) {
	    if (this->m_currentThumbnail->isReady ()) {
		// copy over pixel data and setup the new texture with the new data
		this->m_previousThumbnail->copyContents (*this->m_currentThumbnail);
	    }

	    // load the next image
	    this->m_currentThumbnail->load ();
	}
    );
}

TextureCache::~TextureCache () { this->m_mediaCallback (); }

std::shared_ptr<const TextureProvider>
TextureCache::resolve (const std::string& filename, const Assets::AssetLocator& assets) {
    if (const auto found = this->m_textureCache.find ({ "", filename }); found != this->m_textureCache.end ()) {
	return found->second;
    }

    // different wallpapers can have different textures with the same name
    const Key key = { assets.scope (), filename };

    if (const auto found = this->m_textureCache.find (key); found != this->m_textureCache.end ()) {
	return found->second;
    }

    const auto contents = assets.texture (filename);
    auto stream = BinaryReader (contents);

    // Create metadata loader lambda that captures the asset locator
    // so we need to construct the full path here
    auto metadataLoader = [&assets] (const std::string& metaFilename) -> std::string {
	return assets.readString (std::filesystem::path ("materials") / metaFilename);
    };

    auto parsedTexture = TextureParser::parse (stream, filename, metadataLoader);
    auto texture = std::make_shared<CTexture> (this->getContext (), std::move (parsedTexture));

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, texture->getTextureID (0), -1, filename.c_str ());
#endif

    this->m_textureCache.insert_or_assign (key, texture);

    return texture;
}

void TextureCache::releaseExcept (const std::set<std::string>& scopes) {
    std::erase_if (this->m_textureCache, [&scopes] (const auto& entry) {
	const auto& scope = entry.first.first;

	// what an editor replaced isn't needed again, and it would be more and more
	return !scope.empty ()
	    && (!scopes.contains (scope)
		|| (entry.second.use_count () == 1 && entry.first.second.starts_with (CreationParser::PREFIX)));
    });
}

std::shared_ptr<const TextureProvider>
TextureCache::resolveUserTexture (const std::string& filename, const Assets::AssetLocator& assets) {
    try {
	return this->resolve (filename, assets);
    } catch (AssetLoadException&) {
	// the wallpaper's shader references a user texture slot (launcher icon, custom
	// image, etc) that the user hasn't configured yet -- this is expected, not an error
	sLog.debug ("User texture slot \"", filename, "\" is not configured, using a transparent placeholder");

	return this->resolveTransparentPlaceholder ();
    }
}

std::shared_ptr<const TextureProvider>
TextureCache::resolveFile (const std::filesystem::path& path, const Assets::AssetLocator& assets) {
    // loaded again if the file was replaced
    const auto changed = std::filesystem::last_write_time (path).time_since_epoch ().count ();
    const Key key = { assets.scope (), "file:" + path.string () + ":" + std::to_string (changed) };

    if (const auto found = this->m_textureCache.find (key); found != this->m_textureCache.end ()) {
	return found->second;
    }

    auto extension = path.extension ().string ();
    std::ranges::transform (extension, extension.begin (), [] (const unsigned char c) { return std::tolower (c); });

    auto header = std::make_unique<Texture> ();
    auto mipmap = std::make_shared<Mipmap> ();
    int width = 0;
    int height = 0;

    // everything that moves, and pictures stb_image can't read
    static const std::set<std::string> played
	= { ".mp4", ".webm", ".mkv", ".mov", ".avi", ".m4v", ".gif", ".webp", ".avif" };

    if (played.contains (extension)) {
	std::ifstream file (path, std::ios::binary | std::ios::ate);
	const auto size = file ? static_cast<std::streamoff> (file.tellg ()) : 0;

	if (size <= 0) {
	    throw std::runtime_error ("Cannot read " + path.string ());
	}

	// the player finds out the real size
	width = 1920;
	height = 1080;
	mipmap->uncompressedSize = static_cast<int> (size);
	mipmap->uncompressedData = std::unique_ptr<char[]> (new char[size]);
	file.seekg (0).read (mipmap->uncompressedData.get (), size);
	header->isVideoMp4 = true;
    } else {
	int channels = 0;
	stbi_uc* pixels = stbi_load (path.c_str (), &width, &height, &channels, 4);

	if (pixels == nullptr) {
	    throw std::runtime_error ("Cannot read " + path.string () + ": " + stbi_failure_reason ());
	}

	mipmap->uncompressedSize = width * height * 4;
	mipmap->uncompressedData = std::unique_ptr<char[]> (new char[mipmap->uncompressedSize]);
	std::copy_n (reinterpret_cast<char*> (pixels), mipmap->uncompressedSize, mipmap->uncompressedData.get ());
	stbi_image_free (pixels);
    }

    mipmap->width = width;
    mipmap->height = height;
    header->format = TextureFormat_ARGB8888;
    header->freeImageFormat = FIF_UNKNOWN;
    header->flags = static_cast<TextureFlags> (TextureFlags_ClampUVs);
    header->textureWidth = header->width = width;
    header->textureHeight = header->height = height;
    header->imageCount = 1;
    header->images.emplace (0, MipmapList { mipmap });

    auto texture = std::make_shared<CTexture> (this->getContext (), std::move (header));

    this->m_textureCache.insert_or_assign (key, texture);

    return texture;
}

std::shared_ptr<const TextureProvider> TextureCache::resolveTransparentPlaceholder () {
    static const std::string placeholderName = "$transparentUserTexturePlaceholder";

    if (const auto found = this->m_textureCache.find ({ "", placeholderName }); found != this->m_textureCache.end ()) {
	return found->second;
    }

    auto header = std::make_unique<Texture> ();
    header->format = TextureFormat_ARGB8888;
    header->freeImageFormat = FIF_UNKNOWN;
    header->textureWidth = header->width = 1;
    header->textureHeight = header->height = 1;
    header->imageCount = 1;

    auto mipmap = std::make_shared<Mipmap> ();
    mipmap->width = 1;
    mipmap->height = 1;
    mipmap->uncompressedSize = 4;
    mipmap->uncompressedData = std::unique_ptr<char[]> (new char[4] { 0, 0, 0, 0 });

    header->images.emplace (0, MipmapList { mipmap });

    auto texture = std::make_shared<CTexture> (this->getContext (), std::move (header));

    this->store (placeholderName, texture);

    return texture;
}

void TextureCache::store (const std::string& name, std::shared_ptr<const TextureProvider> texture) {
    this->m_textureCache.insert_or_assign ({ "", name }, texture);
}

void TextureCache::updateAll () const {
    for (const auto& texture : this->m_textureCache | std::views::values) {
	texture->update ();
    }
}
