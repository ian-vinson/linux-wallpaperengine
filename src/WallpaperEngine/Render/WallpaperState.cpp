#include "WallpaperState.h"
#include "TextureProvider.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <cmath>
#include <utility>

using namespace WallpaperEngine::Render;

WallpaperState::WallpaperState (
    const TextureUVsScaling& textureUVsMode, const uint32_t& clampMode, const float& offsetX, const float& offsetY
) :
    m_textureUVsMode (textureUVsMode), m_clampingMode (clampMode), m_offsetX (offsetX), m_offsetY (offsetY) { }

bool WallpaperState::hasChanged (
    const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
) const {
    return this->m_changed || this->m_viewport.width != viewport.z || this->m_viewport.height != viewport.w
	|| this->m_projection.width != projectionWidth || this->m_projection.height != projectionHeight
	|| this->m_vflip != vflip;
}

// Reset UVs to 0/1 values
void WallpaperState::resetUVs () {
    this->m_UVs.ustart = 0;
    this->m_UVs.uend = 1;

    if (m_vflip) {
	this->m_UVs.vstart = 0.0f;
	this->m_UVs.vend = 1.0f;
    } else {
	this->m_UVs.vstart = 1.0f;
	this->m_UVs.vend = 0.0f;
    }
}

// Update Us coordinates for current viewport and projection
void WallpaperState::updateUs (const int& projectionWidth, const int& projectionHeight) {
    const float viewportWidth = this->getViewportWidth ();
    const float viewportHeight = this->getViewportHeight ();
    const int newWidth = viewportHeight / projectionHeight * projectionWidth;
    const float newCenter = newWidth / 2.0f;
    const float viewportCenter = viewportWidth / 2.0;

    const float left = newCenter - viewportCenter;
    const float right = newCenter + viewportCenter;

    this->m_UVs.ustart = left / newWidth;
    this->m_UVs.uend = right / newWidth;
}

// Update Vs coordinates for current viewport and projection
void WallpaperState::updateVs (const int& projectionWidth, const int& projectionHeight) {
    const float viewportWidth = this->getViewportWidth ();
    const float viewportHeight = this->getViewportHeight ();
    const int newHeight = viewportWidth / projectionWidth * projectionHeight;
    const float newCenter = newHeight / 2.0f;
    const float viewportCenter = viewportHeight / 2.0;

    const float down = newCenter - viewportCenter;
    const float up = newCenter + viewportCenter;

    if (m_vflip) {
	this->m_UVs.vstart = down / newHeight;
	this->m_UVs.vend = up / newHeight;
    } else {
	this->m_UVs.vstart = up / newHeight;
	this->m_UVs.vend = down / newHeight;
    }
}

template <> void WallpaperState::updateTextureUVs<WallpaperState::TextureUVsScaling::StretchUVs> () {
    this->resetUVs ();
}

template <> void WallpaperState::updateTextureUVs<WallpaperState::TextureUVsScaling::ZoomFillUVs> () {
    this->resetUVs ();

    const int viewportWidth = this->getViewportWidth ();
    const int viewportHeight = this->getViewportHeight ();
    int projectionWidth = this->getProjectionWidth ();
    int projectionHeight = this->getProjectionHeight ();

    const float m1 = static_cast<float> (viewportWidth) / projectionWidth;
    const float m2 = static_cast<float> (viewportHeight) / projectionHeight;
    const float m = std::max (m1, m2);
    projectionWidth *= m;
    projectionHeight *= m;

    if (projectionWidth != viewportWidth) {
	this->updateUs (projectionWidth, projectionHeight);
    } else if (projectionHeight != viewportHeight) {
	this->updateVs (projectionWidth, projectionHeight);
    }
}

template <> void WallpaperState::updateTextureUVs<WallpaperState::TextureUVsScaling::ZoomFitUVs> () {
    this->resetUVs ();

    const int viewportWidth = this->getViewportWidth ();
    const int viewportHeight = this->getViewportHeight ();
    int projectionWidth = this->getProjectionWidth ();
    int projectionHeight = this->getProjectionHeight ();

    const float m1 = static_cast<float> (viewportWidth) / projectionWidth;
    const float m2 = static_cast<float> (viewportHeight) / projectionHeight;
    const float m = std::min (m1, m2);
    projectionWidth *= m;
    projectionHeight *= m;

    if (projectionWidth != viewportWidth) {
	this->updateUs (projectionWidth, projectionHeight);
    } else if (projectionHeight != viewportHeight) {
	this->updateVs (projectionWidth, projectionHeight);
    }
}

template <> void WallpaperState::updateTextureUVs<WallpaperState::TextureUVsScaling::DefaultUVs> () {
    this->resetUVs ();

    const int viewportWidth = this->getViewportWidth ();
    const int viewportHeight = this->getViewportHeight ();
    const int projectionWidth = this->getProjectionWidth ();
    const int projectionHeight = this->getProjectionHeight ();

    if ((viewportHeight > viewportWidth && projectionWidth >= projectionHeight)
	|| (viewportWidth > viewportHeight && projectionHeight > projectionWidth)) {
	updateUs (projectionWidth, projectionHeight);
    }

    if ((viewportWidth > viewportHeight && projectionWidth >= projectionHeight)
	|| (viewportHeight > viewportWidth && projectionHeight > projectionWidth)) {
	updateVs (projectionWidth, projectionHeight);
    }
}

template <> void WallpaperState::updateTextureUVs<WallpaperState::TextureUVsScaling::OriginalSizeUVs> () {
    const float width = static_cast<float> (this->getViewportWidth ()) / this->getProjectionWidth ();
    const float height = static_cast<float> (this->getViewportHeight ()) / this->getProjectionHeight ();

    this->m_UVs.ustart = (1.0f - width) / 2.0f;
    this->m_UVs.uend = this->m_UVs.ustart + width;
    this->m_UVs.vstart = (m_vflip ? 1.0f - height : 1.0f + height) / 2.0f;
    this->m_UVs.vend = m_vflip ? this->m_UVs.vstart + height : this->m_UVs.vstart - height;
}

template <WallpaperState::TextureUVsScaling T> void WallpaperState::updateTextureUVs () {
    sLog.exception (
	"Using generic template for scaling is not allowed. Write specialization template for your scaling mode.\
     This message is for developers, if you are just user it's a bug."
    );
}

WallpaperState::TextureUVsScaling WallpaperState::getTextureUVsScaling () const { return this->m_textureUVsMode; }

uint32_t WallpaperState::getClampingMode () const { return this->m_clampingMode; }

void WallpaperState::setTextureUVsStrategy (WallpaperState::TextureUVsScaling strategy) {
    this->m_textureUVsMode = strategy;
    this->m_changed = true;
}

int WallpaperState::getViewportWidth () const { return this->m_viewport.width; }

int WallpaperState::getViewportHeight () const { return this->m_viewport.height; }

int WallpaperState::getProjectionWidth () const { return this->m_projection.width; }

int WallpaperState::getProjectionHeight () const { return this->m_projection.height; }

void WallpaperState::setPlacement (const Placement& placement) {
    this->m_placement = placement;
    this->m_changed = true;
}

void WallpaperState::applyPlacement () {
    if (this->m_placement == Placement {}) {
	return;
    }

    // how much of the wallpaper the screen shows, more than 1 if it is larger than the wallpaper
    float width = (this->m_UVs.uend - this->m_UVs.ustart) / this->m_placement.zoom;
    float height = std::abs (this->m_UVs.vend - this->m_UVs.vstart) / this->m_placement.zoom;

    // the scaling rounds to whole pixels, that must not become a line at the edge
    if (this->getTextureUVsScaling () == TextureUVsScaling::ZoomFillUVs && this->m_placement.zoom >= 1.0f) {
	width = std::min (width, 1.0f);
	height = std::min (height, 1.0f);
    }

    // the position is one on the screen, no matter which side of the wallpaper is there
    const float x = this->m_placement.flipX ? 1.0f - this->m_placement.x : this->m_placement.x;
    const float y = this->m_placement.flipY ? 1.0f - this->m_placement.y : this->m_placement.y;

    this->m_UVs.ustart = (1.0f - width) * x;
    this->m_UVs.uend = this->m_UVs.ustart + width;

    const float top = (1.0f - height) * y;

    this->m_UVs.vstart = m_vflip ? top : 1.0f - top;
    this->m_UVs.vend = m_vflip ? top + height : 1.0f - top - height;

    if (this->m_placement.flipX) {
	std::swap (this->m_UVs.ustart, this->m_UVs.uend);
    }

    if (this->m_placement.flipY) {
	std::swap (this->m_UVs.vstart, this->m_UVs.vend);
    }
}

glm::dvec2 WallpaperState::toWallpaper (const glm::dvec2& position) const {
    const double v = this->m_UVs.vstart + position.y * (this->m_UVs.vend - this->m_UVs.vstart);

    return { this->m_UVs.ustart + position.x * (this->m_UVs.uend - this->m_UVs.ustart), m_vflip ? v : 1.0 - v };
}

void WallpaperState::addUVOffsets () {
    this->m_UVs.ustart += this->m_offsetX;
    this->m_UVs.uend += this->m_offsetX;

    // vstart/vend's roles swap with vflip (see resetUVs()/updateVs() above) — subtracting here
    // when flipped keeps a positive --offset-y always shifting the sampled content the same
    // visual direction regardless of the active vflip convention.
    if (m_vflip) {
	this->m_UVs.vstart -= this->m_offsetY;
	this->m_UVs.vend -= this->m_offsetY;
    } else {
	this->m_UVs.vstart += this->m_offsetY;
	this->m_UVs.vend += this->m_offsetY;
    }
}

void WallpaperState::updateState (
    const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
) {
    this->m_changed = false;
    this->m_viewport.width = viewport.z;
    this->m_viewport.height = viewport.w;
    this->m_vflip = vflip;
    this->m_projection.width = projectionWidth;
    this->m_projection.height = projectionHeight;

    // Set texture UVs according to choosen scaling mode for this wallpaper
    switch (this->getTextureUVsScaling ()) {
	case WallpaperState::TextureUVsScaling::StretchUVs:
	    this->updateTextureUVs<WallpaperState::TextureUVsScaling::StretchUVs> ();
	    break;
	case WallpaperState::TextureUVsScaling::ZoomFillUVs:
	    this->updateTextureUVs<WallpaperState::TextureUVsScaling::ZoomFillUVs> ();
	    break;
	case WallpaperState::TextureUVsScaling::ZoomFitUVs:
	    this->updateTextureUVs<WallpaperState::TextureUVsScaling::ZoomFitUVs> ();
	    break;
	case WallpaperState::TextureUVsScaling::DefaultUVs:
	    this->updateTextureUVs<WallpaperState::TextureUVsScaling::DefaultUVs> ();
	    break;
	case WallpaperState::TextureUVsScaling::OriginalSizeUVs:
	    this->updateTextureUVs<WallpaperState::TextureUVsScaling::OriginalSizeUVs> ();
	    break;
	default:
	    sLog.exception (
		"Switch case for specified scaling mode doesn't exist. Add your realisation in switch statement.\
                This message is for developers, if you are just user it's a bug."
	    );
	    break;
    }

    this->applyPlacement ();
    this->addUVOffsets ();
}
