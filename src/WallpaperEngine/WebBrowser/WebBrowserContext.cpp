#include "WebBrowserContext.h"
#include "CEF/BrowserApp.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/WebBrowser/CEF/SubprocessApp.h"
#include "WallpaperEngine/WebBrowser/CEF/WPSchemeHandlerFactory.h"
#include "WallpaperEngine/WebBrowser/WebStorage.h"
#include "include/cef_app.h"
#include "include/cef_render_handler.h"
#include <chrono>
#include <filesystem>
#include <random>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace WallpaperEngine::WebBrowser;

// TODO: THIS IS USED TO GENERATE A RANDOM FOLDER FOR THE CHROME PROFILE, MAYBE A DIFFERENT APPROACH WOULD BE BETTER?
namespace uuid {
static std::random_device rd;
static std::mt19937 gen (rd ());
static std::uniform_int_distribution<> dis (0, 15);
static std::uniform_int_distribution<> dis2 (8, 11);

std::string generate_uuid_v4 () {
    std::stringstream ss;
    int i;
    ss << std::hex;
    for (i = 0; i < 8; i++) {
	ss << dis (gen);
    }
    ss << "-";
    for (i = 0; i < 4; i++) {
	ss << dis (gen);
    }
    ss << "-4";
    for (i = 0; i < 3; i++) {
	ss << dis (gen);
    }
    ss << "-";
    ss << dis2 (gen);
    for (i = 0; i < 3; i++) {
	ss << dis (gen);
    }
    ss << "-";
    for (i = 0; i < 12; i++) {
	ss << dis (gen);
    };
    return ss.str ();
}
}

WebBrowserContext::WebBrowserContext (WallpaperEngine::Application::WallpaperApplication& wallpaperApplication) :
    m_browserApplication (nullptr), m_wallpaperApplication (wallpaperApplication) {
    CefMainArgs main_args (
	this->m_wallpaperApplication.getContext ().getArgc (), this->m_wallpaperApplication.getContext ().getArgv ()
    );

    // only care about app if the process is the main process
    // we should maybe use a better lib for handling command line arguments instead
    // or using C's version on some places and CefCommandLine on others
    // TODO: ANOTHER THING TO TAKE CARE OF BEFORE MERGING
    const CefRefPtr<CefCommandLine> commandLine = CefCommandLine::CreateCommandLine ();

    commandLine->InitFromArgv (main_args.argc, main_args.argv);

    if (!commandLine->HasSwitch ("type")) {
	this->m_browserApplication = new CEF::BrowserApp (wallpaperApplication);
    } else {
	// whoever stops the engine may send the signal to its whole process group. If that ends the helpers first, the
	// browser starts them again and aborts when it can't. They end by themselves once the engine is gone
	setpgid (0, 0);
	this->m_browserApplication = new CEF::SubprocessApp (wallpaperApplication);
    }

    // this blocks for anything not-main-thread
    const int exit_code = CefExecuteProcess (main_args, this->m_browserApplication, nullptr);

    // this is needed to kill subprocesses after they're done
    if (exit_code >= 0) {
	// Sub proccess has endend, so exit
	exit (exit_code);
    }

    // Configurate Chromium
    CefSettings settings;
    this->m_cachePath = std::filesystem::temp_directory_path () / uuid::generate_uuid_v4 ();
    std::string cache_path = this->m_cachePath.string ();

    // resources_dir_path/locales_dir_path both require an ABSOLUTE path when set (relative paths
    // are invalid per CEF's own documentation). The actual fix for the "Invalid file descriptor to
    // ICU data received" CHECK() crash in Chromium's InitializeICUFromDataFile() was a build-tree
    // RPATH ordering bug (see CMakeLists.txt's CMAKE_BUILD_RPATH comment) that made the wrong
    // libcef.so load — one with no icudtl.dat/*.pak/locales copied next to it. These two fields
    // are set explicitly anyway, matching CEF's own documented recommendation, so subprocess
    // launches (confirmed via their --resources-dir-path/--locales-dir-path command-line args)
    // don't depend on rediscovering the module directory correctly on their own. Derived via the
    // same /proc/self/exe pattern this codebase already uses elsewhere (see
    // ApplicationContext::validateAssets/WallpaperApplication) rather than CWD or a hardcoded path.
    const auto moduleDir = std::filesystem::canonical ("/proc/self/exe").parent_path ();
    const std::string resourcesDir = moduleDir.string ();
    const std::string localesDir = (moduleDir / "locales").string ();

    CefString (&settings.resources_dir_path) = resourcesDir;
    CefString (&settings.locales_dir_path) = localesDir;
    // framework_dir_path/main_bundle_path are macOS-only (see cef_types.h) — not applicable here.
    // browser_subprocess_path is intentionally left unset: this app re-executes itself (see the
    // HasSwitch("type") branch above) rather than shipping a separate subprocess binary.
    cef_string_utf8_to_utf16 (cache_path.c_str (), cache_path.length (), &settings.root_cache_path);
    settings.windowless_rendering_enabled = true;
#if defined(CEF_NO_SANDBOX)
    settings.no_sandbox = true;
#endif

    // spawns two new processess

    if (!CefInitialize (main_args, settings, this->m_browserApplication, nullptr)) {
	sLog.exception ("CefInitialize: failed");
    }
}

namespace {
class StorageHandler : public CefRequestContextHandler {
public:
    void OnRequestContextInitialized (CefRefPtr<CefRequestContext>) override { this->ready = true; }

    bool ready = false;

private:
    IMPLEMENT_REFCOUNTING (StorageHandler);
};
} // namespace

CefRefPtr<CefRequestContext> WebBrowserContext::storageFor (const Data::Model::Project& project) {
    if (const auto known = this->m_storages.find (project.workshopId); known != this->m_storages.end ()) {
	return known->second;
    }

    // the folder in use is a copy: only one browser can use it at a time, but two engines run for a moment when
    // one takes over from the other
    const auto folder = this->m_cachePath / project.workshopId;
    WebStorage::copy (WebStorage::folder (project.workshopId), folder);

    CefRequestContextSettings settings;
    CefString (&settings.cache_path) = folder.string ();
    const CefRefPtr<StorageHandler> handler = new StorageHandler ();
    auto context = CefRequestContext::CreateContext (settings, handler);

    for (int i = 0; context && !handler->ready && i < 500; i++) {
	CefDoMessageLoopWork ();
	std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }

    if (!context || !handler->ready) {
	sLog.error ("The page can't keep its data");
	return this->m_storages[project.workshopId] = nullptr;
    }

    context->RegisterSchemeHandlerFactory (
	CEF::WPSchemeHandlerFactory::generateSchemeName (project.workshopId), "",
	new CEF::WPSchemeHandlerFactory (project)
    );

    return this->m_storages[project.workshopId] = context;
}

WebBrowserContext::~WebBrowserContext () {
    std::vector<std::string> stored;
    for (const auto& [id, context] : this->m_storages) {
	if (context) {
	    stored.push_back (id);
	}
    }
    this->m_storages.clear ();

    sLog.out ("Shutting down CEF");
    CefShutdown ();

    // everything is written and closed now
    for (const auto& id : stored) {
	WebStorage::copy (this->m_cachePath / id, WebStorage::folder (id));
    }

    // CefShutdown() blocks until CEF has released everything under root_cache_path (cookies,
    // local storage, disk cache, etc.), so it's only safe to remove the directory after this
    // point. A leftover directory is a minor annoyance, not worth crashing over, so failures
    // here are logged and swallowed rather than propagated.
    if (!this->m_cachePath.empty ()) {
        std::error_code ec;

        // processes that are still ending can write their last file in the meantime
        for (int i = 0; i < 10; i++) {
            std::filesystem::remove_all (this->m_cachePath, ec);
            std::this_thread::sleep_for (std::chrono::milliseconds (i * 5));

            if (!ec && !std::filesystem::exists (this->m_cachePath)) {
                break;
            }
        }

        if (ec) {
            sLog.error ("Failed to remove CEF cache directory ", this->m_cachePath.string (), ": ", ec.message ());
        }
    }
}
