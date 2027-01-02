#include "PreviewOutput.h"

#include "CFBO.h"

#include <atomic>
#include <fcntl.h>
#include <ranges>
#include <stdexcept>
#include <sys/mman.h>
#include <unistd.h>

using namespace WallpaperEngine::Render;

namespace {
constexpr std::size_t HEADER = 4096;
constexpr std::size_t PLACE = static_cast<std::size_t> (PreviewOutput::LARGEST.x) * PreviewOutput::LARGEST.y * 4;
} // namespace

PreviewOutput::PreviewOutput (const std::filesystem::path& file) : m_length (HEADER + 2 * PLACE) {
    const int opened = open (file.c_str (), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);

    if (opened < 0) {
	throw std::runtime_error ("Cannot open the file for the preview");
    }

    // only what is used takes memory
    void* memory = ftruncate (opened, static_cast<off_t> (this->m_length)) == 0
	? mmap (nullptr, this->m_length, PROT_READ | PROT_WRITE, MAP_SHARED, opened, 0)
	: MAP_FAILED;
    close (opened);

    if (memory == MAP_FAILED) {
	throw std::runtime_error ("Cannot use the file for the preview");
    }

    this->m_memory = static_cast<unsigned char*> (memory);
}

PreviewOutput::~PreviewOutput () {
    this->forgetTargets ();
    munmap (this->m_memory, this->m_length);
}

bool PreviewOutput::resize (const glm::ivec2& size) {
    if (size.x < 16 || size.y < 16 || size.x > LARGEST.x || size.y > LARGEST.y) {
	return false;
    }

    this->m_size = size;
    return true;
}

void PreviewOutput::forgetTargets () {
    for (const auto& target : this->m_targets) {
	glDeleteFramebuffers (1, &target.framebuffer);
	glDeleteTextures (1, &target.texture);
    }

    this->m_targets.clear ();
}

void PreviewOutput::prepareTargets (const glm::ivec2& from) {
    this->forgetTargets ();
    this->m_from = from;

    // OpenGL only looks at four pixels for each new one, so more than half at once would leave some out
    std::vector<glm::ivec2> sizes = { this->m_size };

    while (sizes.back ().x * 2 < from.x && sizes.back ().y * 2 < from.y) {
	sizes.push_back (sizes.back () * 2);
    }

    for (const auto& size : sizes | std::views::reverse) {
	Target target { .size = size };
	glGenTextures (1, &target.texture);
	glBindTexture (GL_TEXTURE_2D, target.texture);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, size.x, size.y, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, nullptr);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
	glGenFramebuffers (1, &target.framebuffer);
	glBindFramebuffer (GL_FRAMEBUFFER, target.framebuffer);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
	this->m_targets.push_back (target);
    }
}

void PreviewOutput::write (const CFBO& picture) {
    const glm::ivec2 from (picture.getRealWidth (), picture.getRealHeight ());

    if (this->m_targets.empty () || this->m_from != from || this->m_targets.back ().size != this->m_size) {
	this->prepareTargets (from);
    }

    auto& counter = *reinterpret_cast<std::atomic<std::uint64_t>*> (this->m_memory);
    auto* sizes = reinterpret_cast<std::uint32_t*> (this->m_memory + sizeof (std::uint64_t));
    const std::uint64_t next = counter.load () + 1;
    const std::size_t place = next % 2;
    glm::ivec2 size = from;

    glDisable (GL_SCISSOR_TEST);
    glBindFramebuffer (GL_READ_FRAMEBUFFER, picture.getFramebuffer ());

    for (const auto& target : this->m_targets) {
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, target.framebuffer);
	glBlitFramebuffer (0, 0, size.x, size.y, 0, 0, target.size.x, target.size.y, GL_COLOR_BUFFER_BIT, GL_LINEAR);
	glBindFramebuffer (GL_READ_FRAMEBUFFER, target.framebuffer);
	size = target.size;
    }

    // effects leave all kinds of transparency behind, and there is nothing behind the picture
    GLboolean mask[4];
    GLfloat colour[4];
    glGetBooleanv (GL_COLOR_WRITEMASK, mask);
    glGetFloatv (GL_COLOR_CLEAR_VALUE, colour);
    glColorMask (GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
    glClear (GL_COLOR_BUFFER_BIT);
    glColorMask (mask[0], mask[1], mask[2], mask[3]);
    glClearColor (colour[0], colour[1], colour[2], colour[3]);

    glPixelStorei (GL_PACK_ALIGNMENT, 4);
    glReadPixels (0, 0, size.x, size.y, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, this->m_memory + HEADER + place * PLACE);
    sizes[2 * place] = size.x;
    sizes[2 * place + 1] = size.y;
    counter.store (next);
}
