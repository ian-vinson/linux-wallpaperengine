#include "WebBrowserContext.h"
#include "CEF/BrowserApp.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/WebBrowser/CEF/SubprocessApp.h"
#include "WallpaperEngine/WebBrowser/CEF/WPSchemeHandlerFactory.h"
#include "WallpaperEngine/WebBrowser/WebStorage.h"
#include "include/capi/cef_app_capi.h"
#include "include/cef_app.h"
#include "include/cef_render_handler.h"
#include <array>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace WallpaperEngine::WebBrowser;

namespace {
/**
 * The browser downloads a dictionary from Google as soon as a profile exists, before its settings can be changed. So
 * they have to be there first. Pages have no use for it
 */
void withoutSpelling (const std::filesystem::path& profile) {
    std::error_code error;
    std::filesystem::create_directories (profile, error);
    std::ofstream (profile / "Preferences")
	<< R"({"browser":{"enable_spellchecking":false},"spellcheck":{"dictionaries":[],"dictionary":""}})";
}
} // namespace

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
    this->m_folder = std::make_unique<BrowserFolder> ();
    this->m_cachePath = this->m_folder->path () / "profile";
    std::filesystem::create_directory (this->m_cachePath);
    // the browser's own first profile, which no page uses
    withoutSpelling (this->m_cachePath / "Default");

    // the browser also puts some small files there, among them a socket, whose path can only have 107 characters
    if (constexpr std::size_t LONGEST_NAME = 50; this->m_folder->path ().string ().size () + LONGEST_NAME <= 107) {
	setenv ("TMPDIR", this->m_folder->path ().c_str (), 1);
    }

    std::string cache_path = this->m_cachePath.string ();

    // The browser's data is beside its library: in the program's folder, or where the system has it. Saying so keeps
    // the helpers from looking for it on their own. Both paths have to be absolute
    Dl_info library {};
    if (dladdr (reinterpret_cast<const void*> (&cef_initialize), &library) == 0 || library.dli_fname == nullptr) {
	sLog.exception ("Cannot find the browser's files");
    }
    const auto moduleDir = std::filesystem::canonical (library.dli_fname).parent_path ();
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

    // the browser handles these itself from here on, and would end the engine without saving or removing anything
    constexpr std::array STOPPING = { SIGINT, SIGTERM };
    std::array<struct sigaction, STOPPING.size ()> handlers {};
    for (std::size_t i = 0; i < STOPPING.size (); i++) {
	sigaction (STOPPING[i], nullptr, &handlers[i]);
    }

    const bool started = CefInitialize (main_args, settings, this->m_browserApplication, nullptr);

    for (std::size_t i = 0; i < STOPPING.size (); i++) {
	sigaction (STOPPING[i], &handlers[i], nullptr);
    }

    if (!started) {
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
    withoutSpelling (folder);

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

    // nothing uses the files any more
    this->m_folder.reset ();
}
