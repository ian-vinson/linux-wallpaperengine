#pragma once

#include <filesystem>

namespace WallpaperEngine::WebBrowser {
/**
 * Where the browser keeps its files while the engine runs. All of them are in one folder of ours among the temporary
 * files. Each is locked for as long as its engine lives, so what an engine that crashed has left can be told apart.
 */
class BrowserFolder {
public:
    BrowserFolder ();
    /** Removes the folder and everything in it */
    ~BrowserFolder ();
    BrowserFolder (const BrowserFolder&) = delete;
    BrowserFolder& operator= (const BrowserFolder&) = delete;

    [[nodiscard]] const std::filesystem::path& path () const { return this->m_path; }

    /** The folder that has all of them. Each user has one */
    [[nodiscard]] static std::filesystem::path parent ();
    /** Removes the folders of engines that are gone, and nothing else */
    static void removeAbandoned ();

private:
    std::filesystem::path m_path;
    int m_lock = -1;
};
} // namespace WallpaperEngine::WebBrowser
