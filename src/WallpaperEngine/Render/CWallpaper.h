#pragma once

#include <array>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <chrono>
#include <optional>

#include "WallpaperEngine/Audio/AudioContext.h"

#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Media/MediaSource.h"

#include "DisplaySettings.h"
#include "FBOProvider.h"
#include "WallpaperState.h"

namespace WallpaperEngine::Application {
class WallpaperApplication;
}

namespace WallpaperEngine::WebBrowser {
class WebBrowserContext;
}

namespace WallpaperEngine::Render {
namespace Helpers {
    class ContextAware;
}

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Audio;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::FileSystem;

class CWallpaper : public Helpers::ContextAware, public FBOProvider, public TypeCaster {
    friend class WallpaperEngine::Application::WallpaperApplication;

public:
    /** Information for span-mode rendering: one wallpaper across multiple viewports */
    struct SpanInfo {
	/** Bounding box of the entire span group (x, y, width, height) in global desktop coordinates */
	glm::ivec4 totalBounds;
    };

    virtual ~CWallpaper () override;

    /**
     * Performs a render pass of the wallpaper
     */
    void render (
	const glm::ivec4& viewport, const bool vflip, const glm::ivec2& globalPosition = { 0, 0 },
	const glm::ivec2& logicalSize = { 0, 0 }
    );

    /**
     * Pause the renderer
     */
    virtual void setPause (bool newState);

    /**
     * The volume changed, or sound was turned on or off
     *
     * @param volume From 0 (nothing should be heard) to 1
     */
    virtual void setVolume (double volume);

    /**
     * Remembers the volume for all wallpapers, and tells this one how loud it should be
     *
     * @param volume From 0 to 1, for all wallpapers
     */
    void setMasterVolume (double volume);

    /** Changes how the wallpaper is shown, from the next frame on */
    void setDisplay (const DisplaySettings& display);
    [[nodiscard]] const DisplaySettings& getDisplay () const;

    /**
     * The last step for every picture: draws the texture over all of the current framebuffer, with the colors
     * somebody chose for the wallpaper, and its border where the places (u and v of two triangles) are outside
     */
    void drawWithColours (GLuint texture, const std::array<GLfloat, 12>& texCoords) const;
    /** @return Whether it may know about the mouse. It can be off for this wallpaper or for all of them */
    [[nodiscard]] bool reactsToMouse () const;

    /**
     * @return The container to resolve files for this wallpaper
     */
    [[nodiscard]] const AssetLocator& getAssetLocator () const;

    /**
     * @return The current audio context for this wallpaper
     */
    AudioContext& getAudioContext () const;

    /**
     * @return The wallpaper state
     */
    [[nodiscard]] const WallpaperState& getState () const;

    /**
     * @return The scene's framebuffer
     */
    [[nodiscard]] virtual GLuint getWallpaperFramebuffer () const;
    /**
     * @return The scene's texture
     */
    [[nodiscard]] virtual GLuint getWallpaperTexture () const;
    /**
     * Searches the FBO list for the given FBO
     *
     * @param name
     * @return
     */
    [[nodiscard]] std::shared_ptr<const CFBO> findFBO (const std::string& name) const;

    /**
     * @return The main FBO of this wallpaper
     */
    [[nodiscard]] std::shared_ptr<const CFBO> getFBO () const;

    /**
     * Updates the UVs coordinates if window/screen/vflip/projection has changed
     */
    void updateUVs (const glm::ivec4& viewport, const bool vflip);
    /** How many pixels of the screen the whole picture takes, not counting what the user zoomed in */
    [[nodiscard]] glm::ivec2 getSizeOnScreen () const;

    /**
     * Updates the destination framebuffer for this wallpaper
     *
     * @param framebuffer
     */
    void setDestinationFramebuffer (GLuint framebuffer);

    /**
     * Sets span info for this wallpaper, enabling span-mode rendering
     */
    void setSpanInfo (const SpanInfo& spanInfo);

    /**
     * @return The span info if set, or nullptr
     */
    [[nodiscard]] const SpanInfo* getSpanInfo () const;

    /**
     * @return The width of this wallpaper
     */
    [[nodiscard]] virtual int getWidth () const = 0;

    /**
     * @return The height of this wallpaper
     */
    [[nodiscard]] virtual int getHeight () const = 0;

    /**
     * @return Whether it has no size of its own, and was made for the size of its screen. It has to be made again when
     *         that changes
     */
    [[nodiscard]] virtual bool isMadeForScreen () const { return false; }

    /**
     * @return Whether it's still worth waiting for its first picture. Until then the screen better keeps what it shows.
     *         Never for long: some wallpapers really are empty
     */
    [[nodiscard]] bool isWaitingForPicture () const;

    /**
     * Creates a new instance of CWallpaper based on the information provided by the read backgrounds
     *
     * @param wallpaper
     * @param context
     * @param audioContext
     * @param scalingMode
     * @param screenSize What it has to fill, in pixels: its monitor, or everything it goes across
     *
     * @return
     */
    static std::unique_ptr<CWallpaper> fromWallpaper (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	WebBrowser::WebBrowserContext* browserContext, const glm::ivec2& screenSize,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX = 0.0f,
	const float& offsetY = 0.0f, const float& contrast = 1.0f, const float& saturation = 1.0f,
	const glm::vec3& borderColour = { 0.0f, 0.0f, 0.0f }
    );

protected:
    CWallpaper (
	const Wallpaper& wallpaperData, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode, const float& offsetX = 0.0f,
	const float& offsetY = 0.0f, const float& contrast = 1.0f, const float& saturation = 1.0f,
	const glm::vec3& borderColour = { 0.0f, 0.0f, 0.0f }
    );

    /**
     * Renders a frame of the wallpaper
     */
    virtual void renderFrame (const glm::ivec4& viewport) = 0;

    /**
     * Setups OpenGL's framebuffers for ping-pong and scene rendering
     */
    void setupFramebuffers ();

    /**
     * Override the texture UV scaling mode (used by subclasses to enforce
     * wallpaper-type-specific scaling — e.g. ZoomFillUVs for orthogonal scenes)
     */
    void setScalingMode (WallpaperState::TextureUVsScaling mode);

    /** The display settings changed, for what isn't done while compositing */
    virtual void displayChanged ();

    /** @return Whether what was drawn is more than an empty picture */
    [[nodiscard]] virtual bool hasPicture () const { return true; }

    const Wallpaper& m_wallpaperData;

    [[nodiscard]] const Wallpaper& getWallpaperData () const;

    /** The FBO used for scene output */
    std::shared_ptr<const CFBO> m_sceneFBO = nullptr;
    /** For reflections. Tiny as long as nothing uses it */
    std::shared_ptr<CFBO> m_previousFrame = nullptr;
    /** Has to be called when the picture is finished */
    void keepPreviousFrame () const;

    GLuint m_vaoBuffer = GL_NONE;

private:
    /** The texture used for the scene output */
    GLuint m_texCoordBuffer = GL_NONE;
    GLuint m_positionBuffer = GL_NONE;
    GLuint m_shader = GL_NONE;
    // shader variables
    GLint g_Texture0 = GL_NONE;
    GLint a_Position = GL_NONE;
    GLint a_TexCoord = GL_NONE;
    GLint u_Saturation = GL_NONE;
    GLint u_Contrast = GL_NONE;
    GLint u_BorderColour = GL_NONE;
    GLint u_Brightness = GL_NONE;
    GLint u_Hue = GL_NONE;
    /** The framebuffer to draw the background to */
    GLuint m_destFramebuffer = GL_NONE;
    /** Setups OpenGL's shaders for this wallpaper backbuffer */
    void setupShaders ();
    /**
     * Resets GL binding state left dangling by a previous wallpaper's effect chain
     * (texture units, bound program) before this wallpaper's own chain begins.
     * Required because multiple CWallpaper instances share one EGL context.
     */
    static void resetGLState ();
    /** List of FBOs registered for this wallpaper */
    std::map<std::string, std::shared_ptr<const CFBO>> m_fbos = {};
    /** Audio context that is using this wallpaper */
    AudioContext& m_audioContext;
    /** Current Wallpaper state */
    WallpaperState m_state;
    DisplaySettings m_display = {};
    /** Scaling mode for when the display settings don't have one */
    WallpaperState::TextureUVsScaling m_ownScaling;
    double m_masterVolume = 0.0;
    /** How far this wallpaper's time is ahead of the global one because of its speed */
    double m_timeAhead = 0.0;
    /** Renders the wallpaper with its own time and, if it wants none, without sound to react to */
    void renderOwnFrame (const glm::ivec4& viewport);
    /** Contrast, saturation and border colour from the command line. The display settings come on top */
    float m_contrast = 1.0f;
    float m_saturation = 1.0f;
    glm::vec3 m_borderColour = { 0.0f, 0.0f, 0.0f };
    /** Span info for multi-monitor spanning (optional) */
    std::optional<SpanInfo> m_spanInfo = std::nullopt;
    static constexpr std::chrono::seconds LONGEST_WAIT_FOR_PICTURE { 5 };
    /** When it was drawn for the first time */
    std::optional<std::chrono::steady_clock::time_point> m_firstDrawn;
    /** Frame counter to avoid redundant renderFrame calls when shared across viewports */
    uint32_t m_lastRenderedFrame = UINT32_MAX;
};
} // namespace WallpaperEngine::Render
