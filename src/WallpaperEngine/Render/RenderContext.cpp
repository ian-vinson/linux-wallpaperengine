#include <array>
#include <iostream>

#include <GL/glew.h>

#include "CWallpaper.h"
#include "RenderContext.h"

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

	ref->second->render (
	    viewport->viewport, this->getOutput ().renderVFlip (), viewport->globalPosition, viewport->logicalSize
	);

	restoreGLState (glState);
    } else if (this->m_loggedMissingViewports.insert (viewport->name).second) {
	// only log once per distinct missing viewport name -- render() runs every frame, and this
	// condition (if it ever triggers) is a static configuration mismatch, not a transient one
	std::string mapped;

	for (const auto& name : this->m_wallpapers | std::views::keys) {
	    if (!mapped.empty ())
		mapped += ", ";

	    mapped += name;
	}

	sLog.error (
	    "RenderContext::render: no wallpaper mapped for viewport \"", viewport->name,
	    "\", rendering nothing this frame; currently mapped viewport(s): ",
	    mapped.empty () ? "(none)" : mapped
	);
    }

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */

    viewport->swapOutput ();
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

std::shared_ptr<const TextureProvider> RenderContext::resolveTexture (const std::string& name, const Assets::AssetLocator& assets) const {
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
