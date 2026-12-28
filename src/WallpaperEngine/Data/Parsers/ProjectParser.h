#pragma once

#include <filesystem>
#include <string>

#include <nlohmann/json.hpp>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Data::Parsers {
using JSON = WallpaperEngine::Data::JSON::JSON;

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Data::Model;

/**
 * Parses a project file and returns an object representing it
 */
class ProjectParser {
public:
    static ProjectUniquePtr parse (const JSON& data, AssetLocatorUniquePtr container);
    /** @return A name for a wallpaper that has no workshop id, always the same one */
    static std::string idFromFolder (const std::filesystem::path& folder);

private:
    static Project::Type parseType (const std::string& type);
    static Properties parseProperties (const std::optional<JSON>& data);
};
} // namespace WallpaperEngine::Data::Parsers
