#pragma once

#include <filesystem>
#include <string>

/** What pages keep for the next time: localStorage and databases, but no cookies or cached files */
namespace WallpaperEngine::WebBrowser::WebStorage {
/** @return Where the data of a wallpaper is kept, empty if there's no place for it */
std::filesystem::path folder (const std::string& id);

/**
 * Replaces what's in one browser profile with the page's data from another one. Nothing changes if that fails, or if
 * there's nothing to copy
 */
void copy (const std::filesystem::path& from, const std::filesystem::path& to);
} // namespace WallpaperEngine::WebBrowser::WebStorage
