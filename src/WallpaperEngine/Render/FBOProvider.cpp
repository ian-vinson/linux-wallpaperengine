#include "FBOProvider.h"
#include <glm/common.hpp>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

FBOProvider::FBOProvider (const FBOProvider* parent) : m_parent (parent) { }

namespace {
TextureFormat formatByName (const std::string& name, const TextureFormat screen) {
    if (name == "rgba_backbuffer") {
	return screen;
    }

    // measured: everything else has 8 bits for each color, also in scenes with HDR
    static const std::map<std::string, TextureFormat> formats = {
	{ "r8", TextureFormat_R8 },
	{ "rg88", TextureFormat_RG88 },
	{ "r16f", TextureFormat_R16f },
	{ "rg1616f", TextureFormat_RG1616f },
	{ "rgb161616f", TextureFormat_RGB161616f },
	{ "rgba16161616f", TextureFormat_RGBA16161616f },
    };
    const auto found = formats.find (name);

    return found == formats.end () ? TextureFormat_ARGB8888 : found->second;
}
} // namespace

glm::vec2 FBOProvider::sizeOf (const FBO& base, const glm::vec2 layer) {
    if (base.size.has_value ()) {
	return *base.size;
    }

    glm::vec2 size = layer;
    const float longer = glm::max (size.x, size.y);

    if (base.fit.has_value () && longer > *base.fit) {
	size *= *base.fit / longer;
    }

    return glm::max (size / glm::max (base.scale, 1.0f), glm::vec2 (1.0f));
}

std::shared_ptr<CFBO> FBOProvider::create (const FBO& base, uint32_t flags, const glm::vec2 layer) {
    const glm::vec2 size = sizeOf (base, layer);

    // measured: these don't repeat, whatever the picture of the layer does
    flags &= ~(TextureFlags_ClampUVs | TextureFlags_ClampUVsBorder);
    if (!base.repeats) {
	flags |= TextureFlags_ClampUVs;
    }

    return this->m_fbos[base.name] = std::make_shared<CFBO> (
	       base.name, formatByName (base.format, this->getScreenFormat ()), flags, base.scale, size.x, size.y,
	       size.x, size.y, base.clear
	   );
}

std::shared_ptr<CFBO> FBOProvider::create (
    const std::string& name, TextureFormat format, uint32_t flags, float scale, glm::vec2 realSize,
    glm::vec2 textureSize
) {
    return this->m_fbos[name] = std::make_shared<CFBO> (
	       name, format == TextureFormat_ARGB8888 ? this->getScreenFormat () : format, flags, scale, realSize.x,
	       realSize.y, textureSize.x, textureSize.y
	   );
}

void FBOProvider::setScreenFormat (const TextureFormat format) { this->m_screenFormat = format; }

TextureFormat FBOProvider::getScreenFormat () const {
    if (this->m_screenFormat.has_value ()) {
	return *this->m_screenFormat;
    }
    return this->m_parent == nullptr ? TextureFormat_ARGB8888 : this->m_parent->getScreenFormat ();
}

std::shared_ptr<CFBO> FBOProvider::alias (const std::string& newName, const std::string& original) {
    return this->m_fbos[newName] = this->m_fbos[original];
}

std::shared_ptr<CFBO> FBOProvider::find (const std::string& name) const {
    if (const auto it = this->m_fbos.find (name); it != this->m_fbos.end ()) {
	return it->second;
    }

    if (this->m_parent == nullptr) {
	return nullptr;
    }

    return this->m_parent->find (name);
}

bool FBOProvider::remove (const std::string& name) {
    // Only ever erases from this provider's own registry — never the parent's — matching find()'s
    // own "check mine first, then defer upward" scoping, since removal should only affect entries
    // this specific provider actually owns.
    return this->m_fbos.erase (name) > 0;
}