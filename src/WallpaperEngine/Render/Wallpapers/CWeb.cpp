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
#include <cstdlib>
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
    if (outputWidth > 0) {
	this->m_width = outputWidth;
    }
    if (outputHeight > 0) {
	this->m_height = outputHeight;
    }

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
    this->m_browser = CefBrowserHost::CreateBrowserSync (
	window_info, this->m_client, htmlURL, browserSettings, nullptr,
	browserContext.storageFor (this->getWeb ().project)
    );

    const auto media = [this] (const Media::MediaSource::MediaInfo&) { this->m_mediaChanged = true; };
    this->m_removeMediaListener = context.getMediaSource ().addMetadataListener (media);
    this->m_removeAlbumArtListener = context.getMediaSource ().addAlbumArtListener (media);
}

void CWeb::setPause (const bool newState) {
    if (newState != this->m_paused && this->m_propertiesInjected) {
	this->send ("setPaused", newState);
    }
    this->m_paused = newState;

    // a hidden page doesn't draw, but its timers, workers, videos and sounds go on. Only a hidden page can be frozen
    if (newState) {
	this->m_browser->GetHost ()->WasHidden (true);
    }

    const auto parameters = CefDictionaryValue::Create ();
    parameters->SetString ("state", newState ? "frozen" : "active");
    this->m_browser->GetHost ()->ExecuteDevToolsMethod (0, "Page.setWebLifecycleState", parameters);

    if (!newState) {
	this->m_browser->GetHost ()->WasHidden (false);
    }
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

/** Only JSON that is valid JavaScript, also with broken text */
static std::string dump (const nlohmann::json& json) {
    return json.dump (-1, ' ', true, nlohmann::json::error_handler_t::replace);
}

void CWeb::send (const std::string& name, const nlohmann::json& argument) {
    this->run ("window.__mural&&window.__mural.send(" + dump (name) + "," + dump (argument) + ")");
}

/** What an option of type "directory" stands for: the files in it that the page can show */
static nlohmann::json filesIn (const std::string& folder, const std::string& type) {
    static const std::set<std::string> images
	= { ".jpg", ".jpeg", ".jfif", ".png", ".gif", ".bmp", ".webp", ".svg", ".avif" };
    static const std::set<std::string> videos = { ".webm", ".mp4", ".ogv", ".ogg", ".m4v" };
    constexpr std::size_t MAX_FILES = 5000;
    std::vector<std::string> files;
    std::error_code error;

    for (auto it = std::filesystem::recursive_directory_iterator (
	     folder, std::filesystem::directory_options::skip_permission_denied, error
	 );
	 !error && it != std::filesystem::recursive_directory_iterator () && files.size () < MAX_FILES;
	 it.increment (error)) {
	std::string extension = it->path ().extension ().string ();
	std::ranges::transform (extension, extension.begin (), [] (const unsigned char c) { return std::tolower (c); });

	if (it->is_regular_file (error) && (type == "video" ? videos : images).contains (extension)) {
	    files.push_back (it->path ().string ());
	}
    }

    std::ranges::sort (files);

    nlohmann::json result = nlohmann::json::array ();
    for (const auto& file : files) {
	result.push_back ({ { "path", file }, { "url", WebPage::encodePath (file) } });
    }
    return result;
}

void CWeb::injectProperties () {
    this->m_propertiesInjected = true;
    this->m_propertiesTime = std::chrono::steady_clock::now ();
    this->sendProperties (this->getWeb ().project.properties, true);
    this->sendGeneral ();

    // without a player there's nothing to tell
    const auto& media = this->getContext ().getMediaSource ().getMediaInfo ();
    this->m_mediaChanged = media.playbackState != Media::MediaSource::Stopped || !media.title.empty ();

    if (this->m_paused) {
	this->send ("setPaused", true);
    }
}

void CWeb::sendGeneral () {
    const int limit = this->getContext ().getApp ().getContext ().settings.render.maximumFPS;
    // pages divide by this, so there's no value for "no limit"
    const int fps = limit > 0 ? limit : 60;

    if (fps == this->m_sentFps) {
	return;
    }

    this->m_sentFps = fps;
    const char* locale = nullptr;
    for (const auto* name : { "LC_ALL", "LC_MESSAGES", "LANG" }) {
	if (locale = std::getenv (name); locale != nullptr && *locale != '\0') {
	    break;
	}
    }
    this->send ("applyGeneralProperties", { { "fps", fps }, { "language", WebPage::language (locale ? locale : "") } });
}

void CWeb::sendMedia () {
    const auto& media = this->getContext ().getMediaSource ().getMediaInfo ();
    auto events = WebPage::mediaEvents (media, this->m_sentMedia);

    if (!this->m_sentMedia.has_value () || this->m_sentMedia->url != media.url) {
	events["Thumbnail"] = WebPage::thumbnailEvent (media.url);
    }

    this->m_sentMedia = media;
    this->m_mediaChanged = false;

    if (!events.empty ()) {
	this->run ("window.__mural&&window.__mural.media(" + dump (events) + ")");
    }
}

void CWeb::sendProperties (const std::map<std::string, PropertySharedPtr>& properties, const bool all) {
    nlohmann::json values = nlohmann::json::object ();
    std::string script = "(m=>{if(!m)return;";

    for (const auto& [key, property] : properties) {
	// only a line of text between the options
	if (dynamic_cast<const PropertyText*> (property.get ())) {
	    continue;
	}

	values[key] = { { "value", property->toWeb () }, { "text", property->text } };

	if (const auto* file = dynamic_cast<const PropertyFile*> (property.get ()); file) {
	    this->m_client->allowFile (key, file->toString ());
	    values[key]["value"] = WebPage::encodePath (file->toString ());

	    if (file->isDirectory) {
		script += "m.files(" + dump (key) + "," + dump (filesIn (file->toString (), file->fileType)) + ");";
	    }
	}
    }

    // every wallpaper has this option in the real program
    if (all && !values.contains ("schemecolor")) {
	values["schemecolor"] = { { "value", "0.5 0.5 0.5" } };
    }

    this->run (script + "m.send(\"applyUserProperties\"," + dump (values) + ")})(window.__mural)");
}

void CWeb::propertiesChanged (const std::map<std::string, PropertySharedPtr>& properties) {
    if (this->m_propertiesInjected) {
	this->sendProperties (properties);
    }
}

void CWeb::injectAudio () {
    // pages expect this about 30 times a second
    const auto now = std::chrono::steady_clock::now ();
    if (now - this->m_lastAudio < std::chrono::milliseconds (30)) {
	return;
    }
    this->m_lastAudio = now;

    CefRefPtr<CefFrame> frame = this->m_browser->GetMainFrame ();
    if (!frame) {
	return;
    }

    const auto& recorder = this->getAudioContext ().getRecorder ();

    // 64 values for the left side, then 64 for the right one
    std::ostringstream js;
    js << "window.__mural&&window.__mural.audio([";

    for (const float value : recorder.bands.left64) {
	js << value << ',';
    }
    for (const float value : recorder.bands.right64) {
	js << value << ',';
    }

    js << "])";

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

    if (this->m_propertiesInjected) {
	this->sendGeneral ();

	if (this->m_mediaChanged) {
	    this->sendMedia ();
	}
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

    // pages calculate with their options when sound comes, so those have to be there first
    if (this->m_propertiesInjected && this->getWeb ().project.supportsAudioProcessing) {
	this->injectAudio ();
    }
}

void CWeb::painted (const void* buffer, const int width, const int height) {
    // only the first time matters, looking at every picture would be a waste. While the size changes, a part of the
    // picture is still empty
    if (!this->m_hasContent && width == this->m_width && height == this->m_height) {
	this->m_hasContent = !WebPage::isBlank (buffer, width, height);
    }
}

bool CWeb::hasPicture () const {
    // a page that's loaded doesn't have to show anything yet
    return this->m_hasContent && this->m_propertiesInjected
	&& std::chrono::steady_clock::now () - this->m_propertiesTime >= OPTIONS_SETTLE_TIME;
}

void CWeb::updateMouse (const glm::ivec4& viewport) {
    if (!this->reactsToMouse ()) {
	this->forgetMouse ();
	return;
    }

    // update virtual mouse position first
    auto& input = this->getContext ().getInputContext ().getMouseInput ();

    const glm::dvec2 position = input.position ();
    const auto leftClick = input.leftClick ();
    const auto rightClick = input.rightClick ();

    CefMouseEvent evt;
    // Set mouse current position. Maybe clamps are not needed
    // Convert from OpenGL coordinates (Y=0 at bottom) to CEF coordinates (Y=0 at top)
    const glm::dvec2 screen = { (position.x - viewport.x) / viewport.z, 1.0 - (position.y - viewport.y) / viewport.w };
    // the page may be moved, zoomed or flipped
    const auto page = this->getState ().toWallpaper (glm::clamp (screen, 0.0, 1.0));

    evt.x = std::clamp (static_cast<int> (std::lround (page.x * viewport.z)), 0, viewport.z);
    evt.y = std::clamp (static_cast<int> (std::lround (page.y * viewport.w)), 0, viewport.w);
    // pages draw something where the mouse moves, so one that rests must stay silent. Once the page is there it's told
    // where the mouse is
    if (const glm::ivec2 mouse (evt.x, evt.y); this->isPageLoaded () && mouse != this->m_mousePosition) {
	this->m_browser->GetHost ()->SendMouseMoveEvent (evt, false);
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

void CWeb::forgetMouse () {
    // never told, or already told that it's gone
    if (!this->m_mousePosition.has_value ()) {
	return;
    }

    CefMouseEvent evt;
    evt.x = this->m_mousePosition->x;
    evt.y = this->m_mousePosition->y;

    // what's held has to be let go, but not where it would be a click
    for (const auto& [pressed, button] :
	 { std::pair (&this->m_leftClick, CefBrowserHost::MouseButtonType::MBT_LEFT),
	   std::pair (&this->m_rightClick, CefBrowserHost::MouseButtonType::MBT_RIGHT) }) {
	if (*pressed == Input::MouseClickStatus::Clicked) {
	    CefMouseEvent outside = evt;
	    outside.x = outside.y = -1;
	    this->m_browser->GetHost ()->SendMouseClickEvent (outside, button, true, 1);
	    *pressed = Input::MouseClickStatus::Released;
	}
    }

    this->m_browser->GetHost ()->SendMouseMoveEvent (evt, true);
    this->m_mousePosition.reset ();
}

CWeb::~CWeb () {
    this->m_removeMediaListener ();
    this->m_removeAlbumArtListener ();
    CefDoMessageLoopWork ();
    this->m_renderHandler->forget ();
    this->m_browser->GetHost ()->CloseBrowser (true);

    // m_renderHandler is owned by BrowserClient's CefRefPtr<CefRenderHandler> (established via
    // CEF's own AddRef in BrowserClient's constructor) — it must not be freed manually here, or
    // BrowserClient's later Release() call on its own (now-dangling) reference use-after-frees it.
}
