#pragma once

// Matrices manipulation for OpenGL
#include <glm/ext.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/WebBrowser/CEF/BrowserClient.h"
#include "WallpaperEngine/WebBrowser/CEF/RenderHandler.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"

namespace WallpaperEngine::WebBrowser::CEF {
class RenderHandler;
}

namespace WallpaperEngine::Render::Wallpapers {
class CWeb : public CWallpaper {
public:
    CWeb (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	WallpaperEngine::WebBrowser::WebBrowserContext& browserContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX = 0.0f,
	const float& offsetY = 0.0f, const float& contrast = 1.0f, const float& saturation = 1.0f,
	const glm::vec3& borderColour = { 0.0f, 0.0f, 0.0f }
    );
    ~CWeb () override;
    [[nodiscard]] int getWidth () const override { return this->m_width; }

    [[nodiscard]] int getHeight () const override { return this->m_height; }

    void setSize (int width, int height);
    /** Tells the page, if it's loaded. Otherwise it gets the new values once it is */
    void propertiesChanged (const std::map<std::string, PropertySharedPtr>& properties);

    // Whether CEF has finished loading the main frame (CefLoadHandler::OnLoadEnd fired). CEF's
    // page load is async and can take real wall-clock time (network fetches, subprocess
    // spin-up) that has no fixed relationship to this app's own render-loop frame count — callers
    // that need to know "has this web wallpaper actually produced real content yet" (e.g. the
    // --screenshot flow) should check this rather than assuming a frame-count delay is enough.
    void setPause (bool newState) override;
    void setVolume (double volume) override;
    [[nodiscard]] bool isPageLoaded () const { return this->m_client != nullptr && this->m_client->isPageLoaded (); }

    /** The browser has drawn the page into the texture. @param buffer Its pixels, 4 bytes each */
    void painted (const void* buffer, int width, int height);

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    [[nodiscard]] bool hasPicture () const override;
    void updateMouse (const glm::ivec4& viewport);
    /** The mouse is switched off, which a page takes for a mouse that left */
    void forgetMouse ();
    void injectProperties ();
    /** @param all Whether these are all options, and not only changed ones */
    void sendProperties (const std::map<std::string, PropertySharedPtr>& properties, bool all = false);
    /** The settings of the program pages can know, if they changed */
    void sendGeneral ();
    void sendMedia ();
    /** Calls a function of the page's wallpaperPropertyListener */
    void send (const std::string& name, const nlohmann::json& argument);
    void run (const std::string& script);
    void injectAudio ();
    const Web& getWeb () const { return *this->getWallpaperData ().as<Web> (); }

    friend class CWallpaper;

private:
    WallpaperEngine::WebBrowser::WebBrowserContext& m_browserContext;
    CefRefPtr<CefBrowser> m_browser = nullptr;
    CefRefPtr<WallpaperEngine::WebBrowser::CEF::BrowserClient> m_client = nullptr;
    WallpaperEngine::WebBrowser::CEF::RenderHandler* m_renderHandler = nullptr;

    int m_width = 16;
    int m_height = 16;

    WallpaperEngine::Input::MouseClickStatus m_leftClick = Input::Released;
    WallpaperEngine::Input::MouseClickStatus m_rightClick = Input::Released;

    std::optional<glm::ivec2> m_mousePosition;
    bool m_propertiesInjected = false;
    /** Pages need a moment to draw what their options change */
    static constexpr std::chrono::milliseconds OPTIONS_SETTLE_TIME { 100 };
    std::chrono::steady_clock::time_point m_propertiesTime;
    /** Whether the page has drawn anything, and not only its empty background */
    bool m_hasContent = false;
    bool m_muted = false;
    bool m_paused = false;
    int m_sentFps = -1;
    std::chrono::steady_clock::time_point m_lastAudio;
    bool m_mediaChanged = false;
    std::optional<Media::MediaSource::MediaInfo> m_sentMedia;
    std::function<void ()> m_removeMediaListener;
    std::function<void ()> m_removeAlbumArtListener;
};
}
