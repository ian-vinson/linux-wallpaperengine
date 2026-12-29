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

    this->upload ({}, {});
}

TextTexture::~TextTexture () { glDeleteTextures (1, &this->m_texture); }

void TextTexture::upload (
    const TextPicture& picture, const glm::ivec2& padding, const glm::vec3& letters, const glm::vec3& outline
) {
    const glm::ivec2 room = glm::max (padding, 0);
    const int width = std::max (1, picture.width + room.x * 2);
    const int height = std::max (1, picture.height + room.y * 2);
    const bool outlined = !picture.letters.empty ();
    const size_t channels = outlined ? 4 : 1;
    std::vector<uint8_t> pixels (static_cast<size_t> (width) * height * channels);

    const int from = picture.width + picture.margin * 2;
    for (int row = 0; row < height; row++) {
	const int y = row - room.y + picture.margin;
	if (picture.pixels.empty () || y < 0 || y >= picture.height + picture.margin * 2) {
	    continue;
	}
	for (int column = 0; column < width; column++) {
	    const int x = column - room.x + picture.margin;
	    if (x < 0 || x >= from) {
		continue;
	    }
	    const size_t source = static_cast<size_t> (y) * from + x;
	    uint8_t* target = &pixels[(static_cast<size_t> (row) * width + column) * channels];
	    if (outlined) {
		const auto color = glm::mix (outline, letters, static_cast<float> (picture.letters[source]) / 255.0f);
		for (int channel = 0; channel < 3; channel++) {
		    target[channel] = static_cast<uint8_t> (glm::clamp (color[channel], 0.0f, 1.0f) * 255.0f + 0.5f);
		}
		target += 3;
	    }
	    *target = picture.pixels[source];
	}
    }

    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (
	GL_TEXTURE_2D, 0, outlined ? GL_RGBA8 : GL_R8, width, height, 0, outlined ? GL_RGBA : GL_RED, GL_UNSIGNED_BYTE,
	pixels.data ()
    );
    constexpr GLint plain[] = { GL_ONE, GL_ONE, GL_ONE, GL_RED };
    constexpr GLint colored[] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };
    glTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, outlined ? colored : plain);
    this->m_resolution = { width, height, width, height };
}
