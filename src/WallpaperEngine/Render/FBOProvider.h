#pragma once

#include <optional>

#include <glm/vec2.hpp>

#include "CFBO.h"
#include "WallpaperEngine/Data/Model/Effect.h"

namespace WallpaperEngine::Render {
using namespace WallpaperEngine::Data::Model;

class FBOProvider {
public:
    explicit FBOProvider (const FBOProvider* parent);

    std::shared_ptr<CFBO> create (const FBO& base, uint32_t flags, glm::vec2 layer);
    /** How big the framebuffer of an effect is for a layer of this size */
    [[nodiscard]] static glm::vec2 sizeOf (const FBO& base, glm::vec2 layer);
    std::shared_ptr<CFBO> create (
	const std::string& name, TextureFormat format, uint32_t flags, float scale, glm::vec2 realSize,
	glm::vec2 textureSize
    );
    std::shared_ptr<CFBO> alias (const std::string& newName, const std::string& original);
    [[nodiscard]] std::shared_ptr<CFBO> find (const std::string& name) const;
    /**
     * Erases the named FBO from this provider's own registry (not any parent's), dropping this
     * registry's shared_ptr<CFBO> reference. @return true if an entry was actually erased.
     */
    bool remove (const std::string& name);
    /** The format of everything that has the one of the screen, also for all providers below this one */
    void setScreenFormat (TextureFormat format);
    [[nodiscard]] TextureFormat getScreenFormat () const;

private:
    const FBOProvider* m_parent;
    std::optional<TextureFormat> m_screenFormat = std::nullopt;
    std::map<std::string, std::shared_ptr<CFBO>> m_fbos = {};
};
}
