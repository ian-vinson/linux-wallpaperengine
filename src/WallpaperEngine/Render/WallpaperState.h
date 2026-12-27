#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/ext/vector_double2.hpp>
#include <glm/vec4.hpp>

#include "TextureProvider.h"

namespace WallpaperEngine::Render {
using namespace WallpaperEngine::Data::Assets;
/**
 * Represents current wallpaper state
 */
class WallpaperState {
public:
    // Scaling modes. Defines how UVs coordinates are calculated.
    enum class TextureUVsScaling : uint8_t {
	DefaultUVs,
	ZoomFitUVs,
	ZoomFillUVs,
	StretchUVs,
	/** One pixel of the wallpaper is one pixel of the screen */
	OriginalSizeUVs,
    };

    /** Where the wallpaper is on the screen, after scaling it */
    struct Placement {
	/**
	 * Like CSS's background-position: 0 puts the left (or top) edges of wallpaper and screen together, 1 the
	 * right (or bottom) ones. So there is never a gap, unless the wallpaper is smaller than the screen
	 */
	float x = 0.5f;
	float y = 0.5f;
	float zoom = 1.0f;
	bool flipX = false;
	bool flipY = false;

	bool operator== (const Placement&) const = default;
    };

    WallpaperState (
	const TextureUVsScaling& textureUVsMode, const uint32_t& clampMode, const float& offsetX = 0.0f,
	const float& offsetY = 0.0f
    );

    /**
     * Checks if any of the given values has changed
     * @param viewport
     * @param vflip
     * @param projectionWidth
     * @param projectionHeight
     * @return
     */
    [[nodiscard]] bool hasChanged (
	const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
    ) const;

    void setPlacement (const Placement& placement);

    /**
     * @param position On the screen, from 0 to 1, starting at the top left corner
     * @return The same place on the wallpaper. Outside of 0 to 1 if the wallpaper doesn't cover it
     */
    [[nodiscard]] glm::dvec2 toWallpaper (const glm::dvec2& position) const;

    /**
     * Resets UVs to 0/1 values.
     */
    void resetUVs ();

    /**
     * Updates UVs coordinates for current viewport and projection
     *
     * @param projectionWidth
     * @param projectionHeight
     */
    void updateUs (const int& projectionWidth, const int& projectionHeight);

    /**
     * Updates Vs coordinates for current viewport and projection
     *
     * @param projectionWidth
     * @param projectionHeight
     */
    void updateVs (const int& projectionWidth, const int& projectionHeight);

    /**
     * @return Texture UV coordinates for current viewport and projection
     */
    [[nodiscard]] auto getTextureUVs () const { return m_UVs; };

    /**
     * Updates UVs coordinates for current viewport and projection
     */
    template <WallpaperState::TextureUVsScaling> void updateTextureUVs ();

    // Updates state with provided values
    void updateState (
	const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
    );

    /**
     * @return The texture scaling mode
     */
    [[nodiscard]] TextureUVsScaling getTextureUVsScaling () const;

    /**
     * @return The texture clamping mode.
     */
    [[nodiscard]] uint32_t getClampingMode () const;

    /**
     * Sets the texture scaling mode
     *
     * @param strategy
     */
    void setTextureUVsStrategy (TextureUVsScaling strategy);

    /**
     * @return The width of viewport
     */
    [[nodiscard]] int getViewportWidth () const;

    /**
     * @return The height of viewport
     */
    [[nodiscard]] int getViewportHeight () const;

    /**
     * @return The width of the projection
     */
    [[nodiscard]] int getProjectionWidth () const;

    /**
     * @return The height of the projection
     */
    [[nodiscard]] int getProjectionHeight () const;

private:
    /**
     * Shifts the computed UV rectangle by the configured --offset-x/--offset-y amount. Called once
     * at the end of updateState(), after the scaling-mode switch has produced final UVs — applying
     * it here (rather than inside resetUVs()/updateUs()/updateVs() individually) is equivalent
     * since none of those are ever called from outside updateState()'s switch, and each fully
     * overwrites its axis rather than incrementing on top of a previous value.
     */
    void addUVOffsets ();

    /** Moves, zooms and flips the UVs the scaling mode came up with */
    void applyPlacement ();

    // Cached UVs value for texture coordinates. No need to recalculate if viewport and projection haven't changed.
    struct {
	float ustart;
	float uend;
	float vstart;
	float vend;
    } m_UVs {};

    // Viewport for which UVs were calculated
    struct {
	int width;
	int height;
    } m_viewport {};

    // Wallpaper dimensions
    struct {
	int width;
	int height;
    } m_projection {};

    // Are Vs coordinates fliped
    bool m_vflip = false;

    // Texture scaling mode
    TextureUVsScaling m_textureUVsMode = TextureUVsScaling::DefaultUVs;
    uint32_t m_clampingMode = TextureFlags_NoFlags;

    // Custom UV offset (--offset-x/--offset-y), applied on top of whatever the scaling mode computed
    float m_offsetX = 0.0f;
    float m_offsetY = 0.0f;

    Placement m_placement = {};
    // Something other than the sizes changed since the UVs were calculated
    bool m_changed = false;
};
} // namespace WallpaperEngine::Render