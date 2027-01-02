#pragma once

#include <array>
#include <filesystem>
#include <string>

#include "WallpaperEngine/FileSystem/Adapters/Virtual.h"

namespace WallpaperEngine::Data::Parsers {
/**
 * Wallpapers made with Mural: a folder with a mural.json, pictures, and grey pictures of what was painted. The format
 * is described in docs/CREATIONS.md.
 *
 * They can come from anybody, so everything that isn't known or is outside of its limits is a mistake, and nothing in
 * them is ever run. The shaders are in here, and the files can only choose between them.
 */
class CreationParser {
public:
    static constexpr int VERSION = 2;
    static constexpr std::array EFFECTS = { "sway", "waves", "glow", "colour", "breathe", "flow" };

    /** @return Whether the folder is one of these. A project.json makes it something else */
    [[nodiscard]] static bool isCreation (const std::filesystem::path& folder);

    /**
     * Describes the wallpaper in the folder as a scene, with files that only exist in memory.
     *
     * Throws std::runtime_error with the reason if anything about it is wrong.
     */
    static void load (const std::filesystem::path& folder, FileSystem::Adapters::VirtualAdapter& files);

    /**
     * The engine remembers textures by their name, and an editor saves the same wallpaper again and again. So a picture
     * has another name when its file is another one, and a mask has a new one each time, because it can be painted on.
     *
     * @return The file that has the name of the texture with the mask of an effect, both counted from 0
     */
    [[nodiscard]] static std::string maskFile (std::size_t layer, std::size_t effect);

    /** What the names of all textures start with */
    static constexpr auto PREFIX = "mural-";
};
} // namespace WallpaperEngine::Data::Parsers
