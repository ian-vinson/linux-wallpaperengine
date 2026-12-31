#include "BrowserClient.h"

#include "include/cef_parser.h"

#include "WPSchemeHandler.h"

#include <algorithm>
#include <ranges>
#include <strings.h>

using namespace WallpaperEngine::WebBrowser::CEF;

static bool isLocal (const std::string& url) { return strncasecmp (url.c_str (), "file:", 5) == 0; }

BrowserClient::BrowserClient (const Data::Model::Project& project, CefRefPtr<CefRenderHandler> ptr) :
    m_renderHandler (std::move (ptr)), m_project (project) { }

CefRefPtr<CefRenderHandler> BrowserClient::GetRenderHandler () { return m_renderHandler; }

CefRefPtr<CefLoadHandler> BrowserClient::GetLoadHandler () { return this; }

void BrowserClient::OnLoadEnd (CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) {
    if (frame->IsMain ()) {
	m_pageLoaded = true;
    }
}

CefRefPtr<CefRequestHandler> BrowserClient::GetRequestHandler () { return this; }

bool BrowserClient::OnBeforeBrowse (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request, bool user_gesture,
    bool is_redirect
) {
    const std::string url = request->GetURL ();

    if (!frame->IsMain ()) {
	// some wallpapers are nothing but a page of the internet inside of theirs. Clicks don't lead away in there
	// either
	return user_gesture || url.starts_with ("file:");
    }
    if (this->m_page.empty ()) {
	this->m_page = url;
    }

    // it can load itself again
    return url.substr (0, url.find ('#')) != this->m_page;
}

CefRefPtr<CefResourceRequestHandler> BrowserClient::GetResourceRequestHandler (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request, bool is_navigation,
    bool is_download, const CefString& request_initiator, bool& disable_default_handling
) {
    return this;
}

void BrowserClient::allowFile (const std::string& property, const std::string& path) {
    std::error_code error;
    const auto real = path.empty () ? std::filesystem::path () : std::filesystem::canonical (path, error);
    const std::lock_guard lock (this->m_allowedMutex);

    if (real.empty () || error) {
	this->m_allowed.erase (property);
    } else {
	this->m_allowed[property] = real;
    }
}

std::optional<std::filesystem::path> BrowserClient::allowedFile (const std::string& url) {
    CefURLParts parts;

    if (!CefParseURL (url, parts)) {
	return std::nullopt;
    }

    std::error_code error;
    // links and ".." must not lead anywhere else
    const auto file
	= std::filesystem::canonical (WPSchemeHandler::decodePath (CefString (&parts.path).ToString ()), error);
    const std::lock_guard lock (this->m_allowedMutex);

    const bool allowed
	= !error && std::ranges::any_of (this->m_allowed | std::views::values, [&file] (const auto& path) {
	      // the file itself, or one somewhere in the folder
	      return std::ranges::mismatch (path, file).in1 == path.end ();
	  });

    return allowed ? std::optional (file) : std::nullopt;
}

cef_return_value_t BrowserClient::OnBeforeResourceLoad (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request,
    CefRefPtr<CefCallback> callback
) {
    const std::string url = request->GetURL ();

    // pages come from strangers and can use the internet, so they only get the files that were chosen for them
    if (isLocal (url) && !this->allowedFile (url)) {
	return RV_CANCEL;
    }

    return RV_CONTINUE;
}

CefRefPtr<CefResourceHandler> BrowserClient::GetResourceHandler (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request
) {
    const std::string url = request->GetURL ();
    const auto file = isLocal (url) ? this->allowedFile (url) : std::nullopt;

    if (!file) {
	return nullptr;
    }

    // videos need parts of the file
    return new WPSchemeHandler (this->m_project, *file);
}
