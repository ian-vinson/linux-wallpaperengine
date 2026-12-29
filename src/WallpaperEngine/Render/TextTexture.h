#pragma once

#include "TextLayout.h"
#include "TextureProvider.h"

#include <glm/vec3.hpp>

namespace WallpaperEngine::Render {
/** The picture of a text as a texture: as opaque as the letters cover it, and white unless they have an outline */
class TextTexture final : public TextureProvider {
public:
    TextTexture ();
    ~TextTexture () override;

    /**
     * @param padding Pixels around the text on the left and right, and on the top and bottom. An outline that doesn't fit in
     * there is cut off
     * @param letters The color of the letters, only used if they have an outline
     */
    void upload (
	const TextPicture& picture, const glm::ivec2& padding, const glm::vec3& letters = glm::vec3 (1.0f),
	const glm::vec3& outline = glm::vec3 (0.0f)
    );

    [[nodiscard]] GLuint getTextureID (uint32_t) const override { return this->m_texture; }
    [[nodiscard]] uint32_t getTextureWidth (uint32_t) const override { return this->getRealWidth (); }
    [[nodiscard]] uint32_t getTextureHeight (uint32_t) const override { return this->getRealHeight (); }
    [[nodiscard]] uint32_t getRealWidth () const override { return static_cast<uint32_t> (this->m_resolution.x); }
    [[nodiscard]] uint32_t getRealHeight () const override { return static_cast<uint32_t> (this->m_resolution.y); }
    [[nodiscard]] TextureFormat getFormat () const override { return TextureFormat_ARGB8888; }
    [[nodiscard]] uint32_t getFlags () const override { return TextureFlags_ClampUVs; }
    [[nodiscard]] const std::vector<FrameSharedPtr>& getFrames () const override { return this->m_frames; }
    [[nodiscard]] const glm::vec4* getResolution () const override { return &this->m_resolution; }
    [[nodiscard]] bool isAnimated () const override { return false; }
    [[nodiscard]] uint32_t getSpritesheetCols () const override { return 0; }
    [[nodiscard]] uint32_t getSpritesheetRows () const override { return 0; }
    [[nodiscard]] uint32_t getSpritesheetFrames () const override { return 0; }
    [[nodiscard]] float getSpritesheetDuration () const override { return 0.0f; }

    void incrementUsageCount () const override { }
    void decrementUsageCount () const override { }
    void update () const override { }
    [[nodiscard]] bool isReady () const override { return true; }

private:
    GLuint m_texture = GL_NONE;
    glm::vec4 m_resolution = glm::vec4 (1.0f);
    std::vector<FrameSharedPtr> m_frames = {};
};
} // namespace WallpaperEngine::Render
