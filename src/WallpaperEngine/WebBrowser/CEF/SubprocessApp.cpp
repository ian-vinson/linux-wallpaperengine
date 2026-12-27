#include "SubprocessApp.h"
#include "WPSchemeHandlerFactory.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"

#include <algorithm>
#include <ranges>

using namespace WallpaperEngine::WebBrowser::CEF;

SubprocessApp::SubprocessApp (WallpaperEngine::Application::WallpaperApplication& application) :
    m_application (application) {
    for (const auto& info : this->m_application.getBackgrounds () | std::views::values) {
	this->m_projects[info->workshopId] = info.get ();
	this->m_handlerFactories[info->workshopId] = new WPSchemeHandlerFactory (*info);
    }
}

void SubprocessApp::OnRegisterCustomSchemes (CefRawPtr<CefSchemeRegistrar> registrar) {
    // register all the needed schemes, "wp" + the background id is going to be our scheme
    for (const auto& [workshopId, info] : this->m_projects) {
	// Pages can only show the files that were chosen for them if their scheme counts as local. Which files that are
	// is checked by BrowserClient. Pages without such options have no need for this
	const bool usesFiles = std::ranges::any_of (info->properties | std::views::values, [] (const auto& property) {
	    return dynamic_cast<const Data::Model::PropertyFile*> (property.get ()) != nullptr;
	});

	registrar->AddCustomScheme (
	    WPSchemeHandlerFactory::generateSchemeName (workshopId),
	    CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE | CEF_SCHEME_OPTION_FETCH_ENABLED
		| (usesFiles ? CEF_SCHEME_OPTION_LOCAL : 0)
	);
    }
}

CefRefPtr<CefRenderProcessHandler> SubprocessApp::GetRenderProcessHandler () { return this; }

void SubprocessApp::OnContextCreated (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefV8Context> context
) {
    if (!frame->IsMain ()) {
	return;
    }

    // Part of Wallpaper Engine's documented interface for web pages:
    // https://docs.wallpaperengine.io/en/web/audio/visualizer.html and .../web/customization/properties.html
    CefRefPtr<CefV8Value> result;
    CefRefPtr<CefV8Exception> exception;

    context->Eval (
	"window.__muralAudioCallback=null;"
	"window.wallpaperRegisterAudioListener=function(cb){window.__muralAudioCallback=cb;};"
	"window.__muralFiles={};"
	"window.wallpaperRequestRandomFileForProperty=function(name,cb){"
	"var f=window.__muralFiles[name]||[];"
	"if(f.length)cb(name,f[Math.floor(Math.random()*f.length)]);};",
	frame->GetURL (), 0, result, exception
    );
}

const WallpaperEngine::Application::WallpaperApplication& SubprocessApp::getApplication () const {
    return this->m_application;
}

const std::map<std::string, WPSchemeHandlerFactory*>& SubprocessApp::getHandlerFactories () const {
    return this->m_handlerFactories;
}