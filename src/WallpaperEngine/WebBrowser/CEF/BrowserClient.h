#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>

#include "include/cef_client.h"
#include "include/cef_jsdialog_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_permission_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"

namespace WallpaperEngine::Data::Model {
struct Project;
}

namespace WallpaperEngine::WebBrowser::CEF {
// *************************************************************************
//! \brief Provide access to browser-instance-specific callbacks. A single
//! CefClient instance can be shared among any number of browsers.
// *************************************************************************
class BrowserClient : public CefClient,
		      public CefLoadHandler,
		      public CefRequestHandler,
		      public CefLifeSpanHandler,
		      public CefJSDialogHandler,
		      public CefPermissionHandler,
		      public CefResourceRequestHandler {
public:
    BrowserClient (const Data::Model::Project& project, CefRefPtr<CefRenderHandler> ptr);

    [[nodiscard]] CefRefPtr<CefRenderHandler> GetRenderHandler () override;
    [[nodiscard]] CefRefPtr<CefLoadHandler> GetLoadHandler () override;
    [[nodiscard]] CefRefPtr<CefRequestHandler> GetRequestHandler () override;
    [[nodiscard]] CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler () override { return this; }
    [[nodiscard]] CefRefPtr<CefJSDialogHandler> GetJSDialogHandler () override { return this; }
    [[nodiscard]] CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request, bool is_navigation,
	bool is_download, const CefString& request_initiator, bool& disable_default_handling
    ) override;

    [[nodiscard]] CefRefPtr<CefPermissionHandler> GetPermissionHandler () override { return this; }
    /** Nobody sees the question, and pages wait for the answer. Microphone and camera are refused already */
    bool OnShowPermissionPrompt (
	CefRefPtr<CefBrowser> browser, uint64_t prompt_id, const CefString& requesting_origin,
	uint32_t requested_permissions, CefRefPtr<CefPermissionPromptCallback> callback
    ) override {
	callback->Continue (CEF_PERMISSION_RESULT_DENY);
	return true;
    }
    /** A wallpaper stays on its page: no links to other pages, not even for the pages inside of it */
    bool OnBeforeBrowse (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request, bool user_gesture,
	bool is_redirect
    ) override;
    /** No new windows */
    bool OnBeforePopup (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int popup_id, const CefString& target_url,
	const CefString& target_frame_name, CefLifeSpanHandler::WindowOpenDisposition target_disposition,
	bool user_gesture, const CefPopupFeatures& popupFeatures, CefWindowInfo& windowInfo,
	CefRefPtr<CefClient>& client, CefBrowserSettings& settings, CefRefPtr<CefDictionaryValue>& extra_info,
	bool* no_javascript_access
    ) override {
	return true;
    }
    /** Nobody can answer a dialog */
    bool OnJSDialog (
	CefRefPtr<CefBrowser> browser, const CefString& origin_url, JSDialogType dialog_type,
	const CefString& message_text, const CefString& default_prompt_text, CefRefPtr<CefJSDialogCallback> callback,
	bool& suppress_message
    ) override {
	suppress_message = true;
	return false;
    }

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

    const Data::Model::Project& m_project;
    bool m_pageLoaded = false;
    /** The address of the page */
    std::string m_page;
    /** Requests come from another thread */
    std::mutex m_allowedMutex;
    std::map<std::string, std::filesystem::path> m_allowed;

    IMPLEMENT_REFCOUNTING (BrowserClient);
};
} // namespace WallpaperEngine::WebBrowser::CEF
