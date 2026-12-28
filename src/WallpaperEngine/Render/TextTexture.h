#pragma once

#include "TextLayout.h"
#include "TextureProvider.h"

namespace WallpaperEngine::Render {
/** The picture of a text as a texture: white everywhere, and as opaque as the letters cover it */
class TextTexture final : public TextureProvider {
public:
    TextTexture ();
    ~TextTexture () override;

    /** @param padding Empty pixels on the left and right, and on the top and bottom */
    void upload (const TextPicture& picture, const glm::ivec2& padding);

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
