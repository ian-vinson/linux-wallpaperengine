#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>

#include "include/cef_client.h"
#include "include/cef_load_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"

namespace WallpaperEngine::WebBrowser::CEF {
// *************************************************************************
//! \brief Provide access to browser-instance-specific callbacks. A single
//! CefClient instance can be shared among any number of browsers.
// *************************************************************************
class BrowserClient : public CefClient,
		      public CefLoadHandler,
		      public CefRequestHandler,
		      public CefResourceRequestHandler {
public:
    explicit BrowserClient (CefRefPtr<CefRenderHandler> ptr);

    [[nodiscard]] CefRefPtr<CefRenderHandler> GetRenderHandler () override;
    [[nodiscard]] CefRefPtr<CefLoadHandler> GetLoadHandler () override;
    [[nodiscard]] CefRefPtr<CefRequestHandler> GetRequestHandler () override;
    [[nodiscard]] CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request, bool is_navigation,
	bool is_download, const CefString& request_initiator, bool& disable_default_handling
    ) override;

    void OnLoadEnd (CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) override;
    cef_return_value_t OnBeforeResourceLoad (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request,
	CefRefPtr<CefCallback> callback
    ) override;
    /** The browser itself doesn't load local files for pages that aren't local files */
    CefRefPtr<CefResourceHandler> GetResourceHandler (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request
    ) override;

    /**
     * Lets the page load the file that was chosen for one of its options, or the files in that folder
     *
     * @param property The option, which had another file before
     * @param path Empty for none
     */
    void allowFile (const std::string& property, const std::string& path);

    [[nodiscard]] bool isPageLoaded () const { return m_pageLoaded; }

    CefRefPtr<CefRenderHandler> m_renderHandler = nullptr;

private:
    /** @return The local file behind the address, nothing if the page must not have it */
    [[nodiscard]] std::optional<std::filesystem::path> allowedFile (const std::string& url);

    bool m_pageLoaded = false;
    /** Requests come from another thread */
    std::mutex m_allowedMutex;
    std::map<std::string, std::filesystem::path> m_allowed;

    IMPLEMENT_REFCOUNTING (BrowserClient);
};
} // namespace WallpaperEngine::WebBrowser::CEF
