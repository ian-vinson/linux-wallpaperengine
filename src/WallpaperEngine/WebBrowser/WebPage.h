#pragma once

#include <filesystem>
#include <optional>
#include <string>

/** What web wallpapers are given, as far as it doesn't need the browser */
namespace WallpaperEngine::WebBrowser::WebPage {
/** Paths in options are encoded like in addresses, only "/" stays */
std::string encodePath (const std::string& path);

/**
 * Pages were made on Windows, where "Image.PNG" and "image.png" are the same file
 *
 * @return The file's path inside of folder with its real spelling, nothing if there's none or if it's somewhere else
 */
std::optional<std::filesystem::path>
findIgnoringCase (const std::filesystem::path& folder, const std::filesystem::path& file);
} // namespace WallpaperEngine::WebBrowser::WebPage
