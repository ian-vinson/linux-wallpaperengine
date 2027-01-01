#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/WebBrowser/BrowserFolder.h"
#include "include/cef_app.h"
#include "include/cef_browser_process_handler.h"
#include "include/cef_request_context.h"
#include "include/wrapper/cef_helpers.h"

#define WPENGINE_SCHEME "wp"

namespace WallpaperEngine::WebBrowser::CEF {
class BrowserApp;
}

namespace WallpaperEngine::WebBrowser {
class WebBrowserContext {
public:
    explicit WebBrowserContext (WallpaperEngine::Application::WallpaperApplication& wallpaperApplication);
    ~WebBrowserContext ();

    /**
     * Each wallpaper has storage of its own, which is kept for the next time
     *
     * @return Nothing if there's a problem with it, the wallpaper works without
     */
    CefRefPtr<CefRequestContext> storageFor (const Data::Model::Project& project);

private:
    CefRefPtr<CefApp> m_browserApplication = nullptr;
    CefRefPtr<CefCommandLine> m_commandLine = nullptr;
    WallpaperEngine::Application::WallpaperApplication& m_wallpaperApplication;
    // removed once the browser has fully shut down
    std::unique_ptr<BrowserFolder> m_folder;
    // the profile of the browser, in there
    std::filesystem::path m_cachePath;
    std::map<std::string, CefRefPtr<CefRequestContext>> m_storages;
};
} // namespace WallpaperEngine::WebBrowser
