#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "WallpaperEngine/Media/MediaSource.h"

/** What web wallpapers are given, as far as it doesn't need the browser */
namespace WallpaperEngine::WebBrowser::WebPage {
/** Runs before the page's own scripts. The engine talks to the page through window.__mural */
extern const char* const SCRIPT;

/** Paths in options are encoded like in addresses, only "/" stays */
std::string encodePath (const std::string& path);

/** @return The language of a locale like "pt_BR.UTF-8", as Wallpaper Engine names it */
std::string language (const std::string& locale);

/**
 * Pages were made on Windows, where "Image.PNG" and "image.png" are the same file
 *
 * @return The file's path inside of folder with its real spelling, nothing if there's none or if it's somewhere else
 */
std::optional<std::filesystem::path>
findIgnoringCase (const std::filesystem::path& folder, const std::filesystem::path& file);

/**
 * What a page gets when it asks for a file. Web pages only get their own files, and the case of names doesn't have to
 * be right
 *
 * @return The whole path of the file, nothing if the wallpaper has none
 */
std::optional<std::filesystem::path> findFile (const std::filesystem::path& folder, const std::filesystem::path& file);

/**
 * @param last What the page knows, nothing if it doesn't know anything yet
 *
 * @return The events the page has to get, by the name of their listener. The picture isn't part of them
 */
nlohmann::json
mediaEvents (const Media::MediaSource::MediaInfo& media, const std::optional<Media::MediaSource::MediaInfo>& last);

/** @return Whether every pixel has the same color, 4 bytes each. That's how pages look before they have drawn anything
 */
bool isBlank (const void* pixels, int width, int height);

/** @return The event for the picture of the album with the colors in it */
nlohmann::json thumbnailEvent (const std::optional<std::string>& url);
} // namespace WallpaperEngine::WebBrowser::WebPage
