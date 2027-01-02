#include "PreviewOutput.h"

#include "CFBO.h"

#include <atomic>
#include <cstdio>
#include <fcntl.h>
#include <stdexcept>
#include <sys/mman.h>
#include <unistd.h>

using namespace WallpaperEngine::Render;

namespace {
constexpr std::size_t HEADER = 4096;
}

PreviewOutput::PreviewOutput (const std::string& description) {
    const auto colon = description.rfind (':');

    if (colon == std::string::npos
	|| std::sscanf (description.c_str () + colon, ":%dx%d", &this->m_size.x, &this->m_size.y) != 2
	|| this->m_size.x < 1 || this->m_size.y < 1 || this->m_size.x > 4096 || this->m_size.y > 4096) {
	throw std::runtime_error ("The preview needs FILE:WIDTHxHEIGHT");
    }

    this->m_length = HEADER + static_cast<std::size_t> (this->m_size.x) * this->m_size.y * 4 * 2;

    const int file = open (description.substr (0, colon).c_str (), O_RDWR | O_CREAT | O_CLOEXEC, 0600);

    if (file < 0) {
	throw std::runtime_error ("Cannot open the file for the preview");
    }

    void* memory = ftruncate (file, static_cast<off_t> (this->m_length)) == 0
	? mmap (nullptr, this->m_length, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0)
	: MAP_FAILED;
    close (file);

    if (memory == MAP_FAILED) {
	throw std::runtime_error ("Cannot use the file for the preview");
    }

    this->m_memory = static_cast<unsigned char*> (memory);
    reinterpret_cast<uint32_t*> (this->m_memory)[2] = this->m_size.x;
    reinterpret_cast<uint32_t*> (this->m_memory)[3] = this->m_size.y;

    glGenTextures (1, &this->m_texture);
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RGBA8, this->m_size.x, this->m_size.y, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, nullptr
    );
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glGenFramebuffers (1, &this->m_framebuffer);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_texture, 0);
}

PreviewOutput::~PreviewOutput () {
    glDeleteFramebuffers (1, &this->m_framebuffer);
    glDeleteTextures (1, &this->m_texture);
    munmap (this->m_memory, this->m_length);
}

void PreviewOutput::write (const CFBO& picture) {
    auto& counter = *reinterpret_cast<std::atomic<uint64_t>*> (this->m_memory);
    const uint64_t next = counter.load () + 1;
    const std::size_t bytes = static_cast<std::size_t> (this->m_size.x) * this->m_size.y * 4;

    glDisable (GL_SCISSOR_TEST);
    glBindFramebuffer (GL_READ_FRAMEBUFFER, picture.getFramebuffer ());
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_framebuffer);
    glBlitFramebuffer (
	0, 0, static_cast<GLint> (picture.getRealWidth ()), static_cast<GLint> (picture.getRealHeight ()), 0, 0,
	this->m_size.x, this->m_size.y, GL_COLOR_BUFFER_BIT, GL_LINEAR
    );
    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_framebuffer);
    glPixelStorei (GL_PACK_ALIGNMENT, 4);
    glReadPixels (
	0, 0, this->m_size.x, this->m_size.y, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV,
	this->m_memory + HEADER + next % 2 * bytes
    );
    counter.store (next);
}
