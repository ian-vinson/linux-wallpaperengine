#pragma once

#include <glm/vec3.hpp>
#include <string>

#include "TextureProvider.h"

using namespace WallpaperEngine::Render;

namespace WallpaperEngine::Render {
class CFBO final : public TextureProvider {
public:
    CFBO (
	std::string name, const TextureFormat format, const uint32_t flags, const float scale, uint32_t realWidth,
	uint32_t realHeight, uint32_t textureWidth, uint32_t textureHeight,
	const glm::vec4& clearColor = glm::vec4 (0.0f)
    );
    ~CFBO () override;

    [[nodiscard]] const std::string& getName () const;
    [[nodiscard]] const float& getScale () const;
    [[nodiscard]] TextureFormat getFormat () const override;
    [[nodiscard]] uint32_t getFlags () const override;
    [[nodiscard]] GLuint getFramebuffer () const;
    [[nodiscard]] GLuint getDepthbuffer () const;
    [[nodiscard]] GLuint getTextureID (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getTextureWidth (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getTextureHeight (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getRealWidth () const override;
    [[nodiscard]] uint32_t getRealHeight () const override;
    [[nodiscard]] const std::vector<FrameSharedPtr>& getFrames () const override;
    [[nodiscard]] const glm::vec4* getResolution () const override;
    [[nodiscard]] bool isAnimated () const override;
    [[nodiscard]] uint32_t getSpritesheetCols () const override;
    [[nodiscard]] uint32_t getSpritesheetRows () const override;
    [[nodiscard]] uint32_t getSpritesheetFrames () const override;
    [[nodiscard]] float getSpritesheetDuration () const override;

    void incrementUsageCount () const override;
    void decrementUsageCount () const override;
    void update () const override;
    bool isReady () const override;

    /**
     * Reallocates this FBO's texture storage in place, keeping the same GL texture/framebuffer
     * IDs (and thus the same identity for anyone holding a shared_ptr<const CFBO> to this
     * object, e.g. CPass destinations captured at setup time). No-op if the size is unchanged.
     */
    void resize (uint32_t realWidth, uint32_t realHeight, uint32_t textureWidth, uint32_t textureHeight);

    /** Takes the picture and the size of the other one, and also makes the smaller versions of it */
    void copyWithMipmaps (const CFBO& other);

    /** Exchanges the pictures of both, everyone who uses one of them gets the other picture */
    void swap (CFBO& other);

    /**
     * Everything drawn until endSamples has smooth edges. Whoever asks for the texture or the depth before that gets
     * what was drawn so far
     *
     * @param samples How many points of every pixel are drawn, 1 changes nothing
     */
    void beginSamples (int samples);
    void endSamples ();
    [[nodiscard]] bool hasSamples () const;
    /** Has to be called after drawing into it if its texture was asked for since getFramebuffer */
    void markChanged () const;

    /** Adds a texture with the depth, so near things hide the ones behind them. Only 3D scenes need it. */
    void addDepthbuffer ();

private:
    /** Brings what was drawn with samples into the texture, or the depth into the other one */
    void resolve (GLbitfield what) const;
    void deleteSamples ();

    /** What was drawn since the samples were brought into the textures: that takes time, so it's only done when needed
     */
    mutable GLbitfield m_changed = 0;

    /** What is drawn into as long as there are samples: the framebuffer, its colors and its depth */
    GLuint m_samplesFramebuffer = GL_NONE;
    GLuint m_samplesBuffers[2] = {};
    /** The size and number of samples these have */
    glm::ivec3 m_samplesSize = {};
    bool m_drawingSamples = false;
    GLuint m_framebuffer = GL_NONE;
    GLuint m_depthbuffer = GL_NONE;
    GLuint m_texture = GL_NONE;
    glm::vec4 m_resolution = {};
    float m_scale = 0;
    std::string m_name = "";
    TextureFormat m_format = TextureFormat_UNKNOWN;
    uint32_t m_flags = TextureFlags_NoFlags;
    glm::vec4 m_clearColor = glm::vec4 (0.0f);
    /** Placeholder for frames, FBOs only have ONE */
    std::vector<FrameSharedPtr> m_frames = {};
};
} // namespace WallpaperEngine::Render
