#include <algorithm>
#include <array>
#include <iostream>
#include <ranges>

#include <GL/glew.h>

#include "CWallpaper.h"
#include "RenderContext.h"

#include "PreviewOutput.h"
#include <cstdlib>

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Logging/Log.h"

namespace {
// All viewports share one EGL context (WaylandOutputViewport::makeCurrent() only swaps the
// egl surface, not the context), so GL binding state left dirty by one wallpaper's effect
// chain is visible to the next wallpaper's render() call. Bracket each wallpaper's render
// with a full save/restore of the state its effect chain is known to touch.
struct GLStateSnapshot {
    static constexpr GLuint TEXTURE_UNITS = 16;

    GLint activeTexture = GL_TEXTURE0;
    std::array<GLint, TEXTURE_UNITS> boundTextures2D {};
    GLint framebuffer = 0;
    GLint program = 0;
    GLint vao = 0;
    GLint arrayBuffer = 0;
    std::array<GLint, 4> viewport {};
    GLboolean blendEnabled = GL_FALSE;
    GLint blendSrcRGB = GL_ONE;
    GLint blendDstRGB = GL_ZERO;
    GLboolean depthTestEnabled = GL_FALSE;
    GLboolean cullFaceEnabled = GL_FALSE;
};

GLStateSnapshot captureGLState () {
    GLStateSnapshot state;

    glGetIntegerv (GL_ACTIVE_TEXTURE, &state.activeTexture);

    for (GLuint unit = 0; unit < GLStateSnapshot::TEXTURE_UNITS; unit++) {
	glActiveTexture (GL_TEXTURE0 + unit);
	glGetIntegerv (GL_TEXTURE_BINDING_2D, &state.boundTextures2D[unit]);
    }

    glActiveTexture (state.activeTexture);
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &state.framebuffer);
    glGetIntegerv (GL_CURRENT_PROGRAM, &state.program);
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &state.vao);
    glGetIntegerv (GL_ARRAY_BUFFER_BINDING, &state.arrayBuffer);
    glGetIntegerv (GL_VIEWPORT, state.viewport.data ());
    state.blendEnabled = glIsEnabled (GL_BLEND);
    glGetIntegerv (GL_BLEND_SRC_RGB, &state.blendSrcRGB);
    glGetIntegerv (GL_BLEND_DST_RGB, &state.blendDstRGB);
    state.depthTestEnabled = glIsEnabled (GL_DEPTH_TEST);
    state.cullFaceEnabled = glIsEnabled (GL_CULL_FACE);

    return state;
}

void restoreGLState (const GLStateSnapshot& state) {
    for (GLuint unit = 0; unit < GLStateSnapshot::TEXTURE_UNITS; unit++) {
	glActiveTexture (GL_TEXTURE0 + unit);
	glBindTexture (GL_TEXTURE_2D, state.boundTextures2D[unit]);
    }

    glActiveTexture (state.activeTexture);
    glBindFramebuffer (GL_FRAMEBUFFER, state.framebuffer);
    glUseProgram (state.program);
    glBindVertexArray (state.vao);
    glBindBuffer (GL_ARRAY_BUFFER, state.arrayBuffer);
    glViewport (state.viewport[0], state.viewport[1], state.viewport[2], state.viewport[3]);
    (state.blendEnabled ? glEnable : glDisable) (GL_BLEND);
    glBlendFunc (state.blendSrcRGB, state.blendDstRGB);
    (state.depthTestEnabled ? glEnable : glDisable) (GL_DEPTH_TEST);
    (state.cullFaceEnabled ? glEnable : glDisable) (GL_CULL_FACE);
}
} // namespace

namespace WallpaperEngine::Render {
RenderContext::RenderContext (
    Drivers::VideoDriver& driver, WallpaperApplication& app, Media::MediaSource& mediaSource
) :
    m_driver (driver), m_app (app), m_mediaSource (mediaSource),
    m_textureCache (std::make_unique<TextureCache> (*this)) { }

void RenderContext::render (Drivers::Output::OutputViewport* viewport) {
    viewport->makeCurrent ();

#if !NDEBUG
    const std::string str = "Rendering to output " + viewport->name;

    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */

    // search the background in the viewport selection

    // render the background
    if (const auto ref = this->m_wallpapers.find (viewport->name); ref != this->m_wallpapers.end ()) {
	const GLStateSnapshot glState = captureGLState ();

	this->draw (*viewport, *ref->second, this->m_app.getDestinationFramebuffer (), viewport->viewport);

	if (const auto old = this->m_transitions.find (viewport->name);
	    old != this->m_transitions.end () && old->second->isOver ()) {
	    this->m_transitions.erase (old);
	}

	// throwaway, for the editor's prototype: LWE_PREVIEW=MONITOR:FILE:WIDTHxHEIGHT
	if (static const char* wanted = std::getenv ("LWE_PREVIEW");
	    wanted != nullptr && std::string (wanted).starts_with (viewport->name + ":")) {
	    if (this->m_preview == nullptr) {
		this->m_preview
		    = std::make_shared<PreviewOutput> (std::string (wanted).substr (viewport->name.size () + 1));
	    }
	    this->m_preview->write (*ref->second->getFBO ());
	}

	restoreGLState (glState);
    } else if (this->m_loggedMissingViewports.insert (viewport->name).second) {
	// only log once per distinct missing viewport name -- render() runs every frame, and this
	// condition (if it ever triggers) is a static configuration mismatch, not a transient one
	std::string mapped;

	for (const auto& name : this->m_wallpapers | std::views::keys) {
	    if (!mapped.empty ()) {
		mapped += ", ";
	    }

	    mapped += name;
	}

	sLog.error (
	    "RenderContext::render: no wallpaper mapped for viewport \"", viewport->name,
	    "\", rendering nothing this frame; currently mapped viewport(s): ", mapped.empty () ? "(none)" : mapped
	);
    }

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */

    // what the screen shows now is better than an empty picture
    const auto wallpaper = this->m_wallpapers.find (viewport->name);
    viewport->waiting
	= !viewport->shown && wallpaper != this->m_wallpapers.end () && wallpaper->second->isWaitingForPicture ();
    viewport->swapOutput ();
}

bool RenderContext::isWaitingForPictures () const {
    return std::ranges::any_of (this->m_wallpapers | std::views::values, [] (const auto& wallpaper) {
	return wallpaper->isWaitingForPicture ();
    });
}

void RenderContext::whileLoading () const { this->m_app.whileLoading (); }

void RenderContext::draw (
    const Drivers::Output::OutputViewport& viewport, CWallpaper& wallpaper, const GLuint framebuffer,
    const glm::ivec4& area
) {
    wallpaper.setDestinationFramebuffer (framebuffer);
    wallpaper.render (area, this->getOutput ().renderVFlip (), viewport.globalPosition, viewport.logicalSize);
    wallpaper.setDestinationFramebuffer (this->m_app.getDestinationFramebuffer ());

    if (const auto old = this->m_transitions.find (viewport.name); old != this->m_transitions.end ()) {
	old->second->render (framebuffer, area);
    }
}

void RenderContext::startTransition (
    const std::string& display, const std::optional<Transition::Settings>& settings, const Assets::AssetLocator& assets
) {
    const auto& viewports = this->getOutput ().getViewports ();
    const auto viewport = viewports.find (display);
    const auto wallpaper = this->m_wallpapers.find (display);

    // a monitor that's off has nothing to go away from
    if (!settings.has_value () || viewport == viewports.end () || wallpaper == this->m_wallpapers.end ()) {
	this->m_transitions.erase (display);
	return;
    }

    viewport->second->makeCurrent ();
    const GLStateSnapshot glState = captureGLState ();

    // the new wallpaper is more important than how it appears
    try {
	const auto& area = viewport->second->viewport;
	auto transition = std::make_unique<Transition> (
	    *settings, glm::ivec2 (area.z, area.w), *this, assets, !this->getOutput ().renderVFlip ()
	);

	// with what's left of another transition, if there still is one
	this->draw (*viewport->second, *wallpaper->second, transition->getFramebuffer (), { 0, 0, area.z, area.w });
	transition->takePicture ();
	this->m_transitions.insert_or_assign (display, std::move (transition));
    } catch (const std::exception& e) {
	sLog.error ("Cannot show a transition: ", e.what ());
    }

    restoreGLState (glState);
}

void RenderContext::setWallpaper (const std::string& display, std::shared_ptr<CWallpaper> wallpaper) {
    wallpaper->setDestinationFramebuffer (this->m_app.getDestinationFramebuffer ());
    this->m_wallpapers.insert_or_assign (display, wallpaper);
}

void RenderContext::setPause (const bool newState) const {
    for (const auto& wallpaper : this->m_wallpapers | std::views::values) {
	wallpaper->setPause (newState);
    }
}

void RenderContext::setVolume (const double volume) const {
    for (const auto& wallpaper : this->m_wallpapers | std::views::values) {
	wallpaper->setMasterVolume (volume);
    }
}

Input::InputContext& RenderContext::getInputContext () const { return this->m_driver.getInputContext (); }

const WallpaperApplication& RenderContext::getApp () const { return this->m_app; }

const Drivers::VideoDriver& RenderContext::getDriver () const { return this->m_driver; }

const Drivers::Output::Output& RenderContext::getOutput () const { return this->m_driver.getOutput (); }

std::shared_ptr<const TextureProvider>
RenderContext::resolveTexture (const std::string& name, const Assets::AssetLocator& assets) const {
    return this->m_textureCache->resolve (name, assets);
}

void RenderContext::releaseTexturesExcept (const std::set<std::string>& scopes) const {
    this->m_textureCache->releaseExcept (scopes);
}

std::shared_ptr<const TextureProvider>
RenderContext::resolveUserTexture (const std::string& name, const Assets::AssetLocator& assets) const {
    return this->m_textureCache->resolveUserTexture (name, assets);
}

std::shared_ptr<const TextureProvider>
RenderContext::resolveFile (const std::filesystem::path& path, const Assets::AssetLocator& assets) const {
    return this->m_textureCache->resolveFile (path, assets);
}

void RenderContext::updateAllTextures () const { this->m_textureCache->updateAll (); }

const std::map<std::string, std::shared_ptr<CWallpaper>>& RenderContext::getWallpapers () const {
    return this->m_wallpapers;
}

Media::MediaSource& RenderContext::getMediaSource () const { return this->m_mediaSource; }

} // namespace WallpaperEngine::Render
