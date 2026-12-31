#pragma once

#include <GL/glew.h>
#include <array>
#include <chrono>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace WallpaperEngine::Assets {
class AssetLocator;
}

namespace WallpaperEngine::Render {
class TextureProvider;
class RenderContext;

/**
 * Goes from the last picture of a wallpaper to the one that replaces it. The old picture stands still and is drawn on
 * top of the new wallpaper, by the shader Wallpaper Engine has for this in its assets.
 */
class Transition {
public:
    /** In the order of the numbers the shader knows them by */
    static constexpr std::array NAMES = {
	"fade",           "mosaic",
	"diffuse",        "horizontal-slide",
	"vertical-slide", "horizontal-fade",
	"vertical-fade",  "clouds",
	"burnt-paper",    "circular",
	"zipper",         "door",
	"lines",          "zoom",
	"drip",           "pixelate",
	"bricks",         "paint",
	"fade-to-black",  "twister",
	"black-hole",     "crt",
	"radial-wipe",    "glass-shatter",
	"bullets",        "ice",
	"boilover",
    };

    struct Settings {
	size_t effect = 0;
	std::chrono::milliseconds duration { 1500 };

	/**
	 * @param request The name of the effect in "effect", and optionally "duration" in milliseconds
	 * @return Nothing for a duration of 0
	 * @throws std::invalid_argument for an effect that doesn't exist
	 */
	static std::optional<Settings> parse (const nlohmann::json& request);
    };

    struct Vertex {
	glm::vec3 position;
	glm::vec2 texCoord;
	/** Of the piece it belongs to */
	glm::vec3 center;
	glm::vec3 normal;
    };

    /**
     * @param size Of the picture in pixels
     * @param assets Where the shader is
     * @param upsideDown Whether the first row of the output is the top of the picture
     */
    Transition (
	const Settings& settings, const glm::ivec2& size, const RenderContext& context,
	const Assets::AssetLocator& assets, bool upsideDown
    );
    ~Transition ();
    Transition (const Transition&) = delete;
    Transition& operator= (const Transition&) = delete;

    /** To draw the last picture of the old wallpaper in, the same way as on the screen */
    [[nodiscard]] GLuint getFramebuffer () const;
    /** Has to be called once the last picture is there */
    void takePicture ();
    /** Draws what's left of the old picture. The time starts with the first call */
    void render (GLuint framebuffer, const glm::ivec4& viewport);
    [[nodiscard]] bool isOver () const;

    /**
     * Breaks the screen into pieces of glass, which are smaller around the middle
     *
     * @return Triangles. The front of the pieces is at 0 and covers the screen from -1 to 1, the rest is behind it
     */
    static std::vector<Vertex> breakGlass (uint32_t seed, float aspectRatio);

private:
    void setupProgram (const Assets::AssetLocator& assets, bool upsideDown);
    void setupFade (bool upsideDown);
    void setupVertices ();
    void setupPieces ();
    void draw (float progress) const;
    void drawPieces () const;
    void release ();

    Settings m_settings;
    glm::ivec2 m_size;
    bool m_upsideDown;
    float m_hash;
    float m_hash2;
    std::optional<std::chrono::steady_clock::time_point> m_start = std::nullopt;

    GLuint m_program = 0;
    GLuint m_copyProgram = 0;
    /** The picture the way it's drawn, and the way the shader needs it: with the top in the first row */
    GLuint m_drawn = 0;
    GLuint m_picture = 0;
    GLuint m_drawnFramebuffer = 0;
    GLuint m_pictureFramebuffer = 0;
    /** Pieces of glass can be in front of each other */
    GLuint m_pieces = 0;
    GLuint m_piecesDepth = 0;
    GLuint m_piecesFramebuffer = 0;
    GLuint m_vertexArray = 0;
    GLuint m_vertexBuffer = 0;
    GLuint m_sampler = 0;
    GLsizei m_vertexCount = 0;
    GLenum m_mode = GL_TRIANGLES;
    std::shared_ptr<const TextureProvider> m_noise = nullptr;
    std::shared_ptr<const TextureProvider> m_clouds = nullptr;
};
} // namespace WallpaperEngine::Render
