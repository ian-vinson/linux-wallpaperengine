// This code is a modification of the original projects that can be found at
// https://github.com/if1live/cef-gl-example
// https://github.com/andmcgregor/cefgui
#include "CWeb.h"
#include "WallpaperEngine/WebBrowser/CEF/WPSchemeHandlerFactory.h"

#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/WebBrowser/WebPage.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <set>
#include <sstream>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;

using namespace WallpaperEngine::WebBrowser;
using namespace WallpaperEngine::WebBrowser::CEF;
using namespace WallpaperEngine::Data::Model;

CWeb::CWeb (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext, WebBrowserContext& browserContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX,
    const float& offsetY, const float& contrast, const float& saturation, const glm::vec3& borderColour
) :
    CWallpaper (
	wallpaper, context, audioContext, scalingMode, clampMode, offsetX, offsetY, contrast, saturation, borderColour
    ),
    m_browserContext (browserContext) {
    // Seed m_width/m_height from the output before creating framebuffers and the CEF browser.
    // Without this, CreateBrowserSync triggers GetViewRect and receives 16×17 — the wrong size.
    const int outputWidth = context.getOutput ().getFullWidth ();
    const int outputHeight = context.getOutput ().getFullHeight ();
    if (outputWidth > 0) this->m_width = outputWidth;
    if (outputHeight > 0) this->m_height = outputHeight;

    // setup framebuffers
    this->setupFramebuffers ();

    CefWindowInfo window_info;
    window_info.SetAsWindowless (0);

    this->m_renderHandler = new WebBrowser::CEF::RenderHandler (this);

    CefBrowserSettings browserSettings;
    // documentaion says that 60 fps is maximum value
    browserSettings.windowless_frame_rate = std::max (60, context.getApp ().getContext ().settings.render.maximumFPS);

    this->m_client = new WebBrowser::CEF::BrowserClient (this->getWeb ().project, m_renderHandler);
    // use the custom scheme for the wallpaper's files
    const std::string htmlURL = WPSchemeHandlerFactory::generateSchemeName (this->getWeb ().project.workshopId)
	+ "://root/" + this->getWeb ().filename;
    this->m_browser
	= CefBrowserHost::CreateBrowserSync (window_info, this->m_client, htmlURL, browserSettings, nullptr, nullptr);
}

void CWeb::setPause (const bool newState) {
    // a hidden page doesn't draw, and its timers slow down
    this->m_browser->GetHost ()->WasHidden (newState);
}

void CWeb::setVolume (const double volume) {
    // the browser can only turn sound on or off
    this->m_muted = volume <= 0.0;
    this->m_browser->GetHost ()->SetAudioMuted (this->m_muted);
}

void CWeb::setSize (const int width, const int height) {
    this->m_width = width > 0 ? width : this->m_width;
    this->m_height = height > 0 ? height : this->m_height;

    // do not refresh the texture if any of the sizes are invalid
    if (this->m_width <= 0 || this->m_height <= 0) {
	return;
    }

    // reconfigure the texture
    glBindTexture (GL_TEXTURE_2D, this->getWallpaperTexture ());
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RGBA8, this->getWidth (), this->getHeight (), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr
    );

    // Notify cef that it was resized(maybe it's not even needed)
    this->m_browser->GetHost ()->WasResized ();
}

void CWeb::run (const std::string& script) {
    if (const CefRefPtr<CefFrame> frame = this->m_browser->GetMainFrame ()) {
	frame->ExecuteJavaScript (script, frame->GetURL (), 0);
    }
}

/** What an option of type "directory" stands for: the files in it that the page can show */
static nlohmann::json filesIn (const std::string& folder, const std::string& type) {
    static const std::set<std::string> images = { ".jpg", ".jpeg", ".png", ".gif", ".bmp", ".webp", ".svg", ".avif" };
    static const std::set<std::string> videos = { ".webm", ".mp4", ".ogv", ".ogg", ".m4v" };
    constexpr std::size_t MAX_FILES = 5000;
    std::vector<std::string> files;
    std::error_code error;

    for (auto it = std::filesystem::directory_iterator (folder, error);
	 !error && it != std::filesystem::directory_iterator () && files.size () < MAX_FILES; it.increment (error)) {
	std::string extension = it->path ().extension ().string ();
	std::ranges::transform (extension, extension.begin (), [] (const unsigned char c) { return std::tolower (c); });

	if (it->is_regular_file (error) && (type == "video" ? videos : images).contains (extension)) {
	    files.push_back (it->path ().string ());
	}
    }

    std::ranges::sort (files);
    std::ranges::transform (files, files.begin (), WebPage::encodePath);
    return files;
}

void CWeb::injectProperties () {
    this->m_propertiesInjected = true;
    this->sendProperties (this->getWeb ().project.properties);
}

void CWeb::sendProperties (const std::map<std::string, PropertySharedPtr>& properties) {
    nlohmann::json values = nlohmann::json::object ();
    nlohmann::json folders = nlohmann::json::object ();

    for (const auto& [key, property] : properties) {
	// only a line of text between the options
	if (dynamic_cast<const PropertyText*> (property.get ())) {
	    continue;
	}

	values[key] = { { "value", property->toWeb () } };

	if (const auto* file = dynamic_cast<const PropertyFile*> (property.get ()); file) {
	    this->m_client->allowFile (key, file->toString ());
	    values[key]["value"] = WebPage::encodePath (file->toString ());

	    if (file->isDirectory) {
		folders[key] = filesIn (file->toString (), file->fileType);
	    }
	}
    }

    // JSON is valid JavaScript, and "replace" makes sure of that with broken text as well
    const auto dump = [] (const nlohmann::json& json) {
	return json.dump (-1, ' ', true, nlohmann::json::error_handler_t::replace);
    };

    this->run (
	"(function(){var l=window.wallpaperPropertyListener,d=" + dump (folders)
	+ ";for(var k in d){var old=window.__muralFiles[k]||[];window.__muralFiles[k]=d[k];"
	  "if(l&&l.userDirectoryFilesRemoved&&old.length)l.userDirectoryFilesRemoved(k,old);"
	  "if(l&&l.userDirectoryFilesAddedOrChanged&&d[k].length)l.userDirectoryFilesAddedOrChanged(k,d[k]);}"
	  "if(l&&l.applyUserProperties)l.applyUserProperties("
	+ dump (values) + ");})();"
    );
}

void CWeb::propertiesChanged (const std::map<std::string, PropertySharedPtr>& properties) {
    if (this->m_propertiesInjected) {
	this->sendProperties (properties);
    }
}

void CWeb::injectAudio () {
    // Throttle: only inject every other frame to avoid building a 128-float string at 60 fps
    if ((this->m_audioFrameCount++ & 1) != 0) {
	return;
    }

    CefRefPtr<CefFrame> frame = this->m_browser->GetMainFrame ();
    if (!frame) {
	return;
    }

    const auto& recorder = this->getAudioContext ().getRecorder ();

    // Build Float32Array literal with 128 elements: [0..63] left, [64..127] right.
    // lwe does not separate left/right channels — mirror audio64 for both, matching
    // how CPass assigns g_AudioSpectrum64Left == g_AudioSpectrum64Right.
    std::ostringstream js;
    js << "(function(){"
       << "if(!window.__muralAudioCallback)return;"
       << "var a=new Float32Array([";

    for (int i = 0; i < 64; ++i) {
	if (i > 0) js << ',';
	js << recorder.audio64[i];
    }
    for (int i = 0; i < 64; ++i) {
	js << ',' << recorder.audio64[i];
    }

    js << "]);window.__muralAudioCallback(a);})();";

    frame->ExecuteJavaScript (js.str (), frame->GetURL (), 0);
}

void CWeb::renderFrame (const glm::ivec4& viewport) {
    // ensure the viewport matches the window size, and resize if needed
    if (viewport.z != this->getWidth () || viewport.w != this->getHeight ()) {
	this->setSize (viewport.z, viewport.w);
    }

    // inject user properties once, after the page has finished loading
    if (!this->m_propertiesInjected && this->m_client->isPageLoaded ()) {
	this->injectProperties ();
	// loading the page turned its sound on again
	this->m_browser->GetHost ()->SetAudioMuted (this->m_muted);
    }

    // ensure the virtual mouse position is up to date
    this->updateMouse (viewport);
    // use the scene's framebuffer by default
    glBindFramebuffer (GL_FRAMEBUFFER, this->getWallpaperFramebuffer ());
    // ensure we render over the whole framebuffer
    glViewport (0, 0, this->getWidth (), this->getHeight ());

    // Cef processes all messages, including OnPaint, which renders frame
    // If there is no OnPaint in message loop, we will not update(render) frame
    //  This means some frames will not have OnPaint call in cef messageLoop
    //  Because of that glClear will result in flickering on higher fps
    //  Do not use glClear until some method to control rendering with cef is supported
    // We might actually try to use cef to execute javascript, and not using off-screen rendering at all
    // But for now let it be like this
    //  glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CefDoMessageLoopWork ();

    if (this->getWeb ().project.supportsAudioProcessing) {
	this->injectAudio ();
    }
}

void CWeb::updateMouse (const glm::ivec4& viewport) {
    // update virtual mouse position first
    auto& input = this->getContext ().getInputContext ().getMouseInput ();

    const glm::dvec2 position = input.position ();
    const auto leftClick = input.leftClick ();
    const auto rightClick = input.rightClick ();

    CefMouseEvent evt;
    // Set mouse current position. Maybe clamps are not needed
    // Convert from OpenGL coordinates (Y=0 at bottom) to CEF coordinates (Y=0 at top)
    const glm::dvec2 screen
	= { (position.x - viewport.x) / viewport.z, 1.0 - (position.y - viewport.y) / viewport.w };
    // the page may be moved, zoomed or flipped
    const auto page = this->getState ().toWallpaper (glm::clamp (screen, 0.0, 1.0));

    evt.x = std::clamp (static_cast<int> (std::lround (page.x * viewport.z)), 0, viewport.z);
    evt.y = std::clamp (static_cast<int> (std::lround (page.y * viewport.w)), 0, viewport.w);
    // pages draw something where the mouse moves, so a mouse that rests must stay silent
    if (const glm::ivec2 mouse (evt.x, evt.y); mouse != this->m_mousePosition) {
	// where it is when the wallpaper starts isn't a movement
	if (this->m_mousePosition.has_value ()) {
	    this->m_browser->GetHost ()->SendMouseMoveEvent (evt, false);
	}
	this->m_mousePosition = mouse;
    }

    // TODO: ANY OTHER MOUSE EVENTS TO SEND?
    if (leftClick != this->m_leftClick) {
	this->m_browser->GetHost ()->SendMouseClickEvent (
	    evt, CefBrowserHost::MouseButtonType::MBT_LEFT,
	    leftClick == WallpaperEngine::Input::MouseClickStatus::Released, 1
	);
    }

    if (rightClick != this->m_rightClick) {
	this->m_browser->GetHost ()->SendMouseClickEvent (
	    evt, CefBrowserHost::MouseButtonType::MBT_RIGHT,
	    rightClick == WallpaperEngine::Input::MouseClickStatus::Released, 1
	);
    }

    this->m_leftClick = leftClick;
    this->m_rightClick = rightClick;
}

CWeb::~CWeb () {
    CefDoMessageLoopWork ();
    this->m_browser->GetHost ()->CloseBrowser (true);

    // m_renderHandler is owned by BrowserClient's CefRefPtr<CefRenderHandler> (established via
    // CEF's own AddRef in BrowserClient's constructor) — it must not be freed manually here, or
    // BrowserClient's later Release() call on its own (now-dangling) reference use-after-frees it.
}
