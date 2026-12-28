#include "BrowserClient.h"

#include "include/cef_parser.h"
#include "include/wrapper/cef_stream_resource_handler.h"

#include <algorithm>
#include <ranges>
#include <strings.h>

using namespace WallpaperEngine::WebBrowser::CEF;

static bool isLocal (const std::string& url) { return strncasecmp (url.c_str (), "file:", 5) == 0; }

BrowserClient::BrowserClient (CefRefPtr<CefRenderHandler> ptr) : m_renderHandler (std::move (ptr)) { }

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
	// measured in the real program: frames stay empty, no matter where their page is
	return !url.starts_with ("about:");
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

    const auto rules = static_cast<cef_uri_unescape_rule_t> (
	UU_SPACES | UU_PATH_SEPARATORS | UU_URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS
    );
    std::error_code error;
    // links and ".." must not lead anywhere else
    const auto file = std::filesystem::canonical (
	CefURIDecode (CefString (&parts.path), true, rules).ToString (), error
    );
    const std::lock_guard lock (this->m_allowedMutex);

    const bool allowed = !error && std::ranges::any_of (this->m_allowed | std::views::values, [&file] (const auto& path) {
	// the file itself, or one directly in the folder
	return file == path || file.parent_path () == path;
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

    const auto extension = file->extension ().string ();
    const auto stream = CefStreamReader::CreateForFile (file->string ());

    if (!stream) {
	return nullptr;
    }

    return new CefStreamResourceHandler (CefGetMimeType (extension.empty () ? "" : extension.substr (1)), stream);
}
