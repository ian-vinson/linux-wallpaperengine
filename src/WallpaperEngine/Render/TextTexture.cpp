#include "TextTexture.h"

#include <algorithm>
#include <glm/common.hpp>

using namespace WallpaperEngine::Render;

TextTexture::TextTexture () {
    glGenTextures (1, &this->m_texture);
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    constexpr GLint channels[] = { GL_ONE, GL_ONE, GL_ONE, GL_RED };
    glTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, channels);
    this->upload ({}, {});
}

TextTexture::~TextTexture () { glDeleteTextures (1, &this->m_texture); }

void TextTexture::upload (const TextPicture& picture, const glm::ivec2& padding) {
    const glm::ivec2 room = glm::max (padding, 0);
    const int width = std::max (1, picture.width + room.x * 2);
    const int height = std::max (1, picture.height + room.y * 2);
    std::vector<uint8_t> pixels (static_cast<size_t> (width) * height);

    for (int row = 0; row < picture.height; row++) {
	std::copy_n (
	    picture.pixels.begin () + static_cast<ptrdiff_t> (row) * picture.width, picture.width,
	    pixels.begin () + static_cast<ptrdiff_t> (row + room.y) * width + room.x
	);
    }

    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    this->m_resolution = { width, height, width, height };
}
