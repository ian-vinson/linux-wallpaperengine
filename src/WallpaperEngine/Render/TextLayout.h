#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <glm/vec2.hpp>

namespace WallpaperEngine::Render {
/** How a text is arranged. Lengths are in pixels of the picture */
struct TextStyle {
    /** In points at 300 dpi */
    float pointSize = 32.0f;
    /** left, center or right: where the rows are if they aren't equally wide */
    std::string align = "center";
    /** Between letters, and below every row */
    glm::vec2 spacing = {};
    /** Rows are never wider than this, 0 is no limit */
    float maxWidth = 0.0f;
    /** 0 is no limit */
    int maxRows = 0;
    /** Rows that maxRows cuts off end with an ellipsis */
    bool ellipsis = false;
    /** Words are spread over the whole maxWidth */
    bool justify = false;
    /** How wide the line around the letters is, 0 is none. It takes no room */
    float outline = 0.0f;

    bool operator== (const TextStyle&) const = default;
};

struct TextPicture {
    int width = 0;
    int height = 0;
    /** From the baseline of the last row to the bottom */
    int below = 0;
    /** What pixels has more on every side than width and height say, for the outline */
    int margin = 0;
    /** How much of each pixel is covered, row by row from the top */
    std::vector<uint8_t> pixels = {};
    /** How much of that is a letter and not its outline, empty if there is none */
    std::vector<uint8_t> letters = {};
};

/** Arranges and draws text with a font. Characters it doesn't have come from fonts of the system */
class TextLayout {
public:
    /** @param font The contents of a font file */
    explicit TextLayout (std::vector<uint8_t> font);
    /** @param family The name of a font family. If it isn't installed another one that resembles it is taken */
    explicit TextLayout (const std::string& family);
    ~TextLayout ();

    /** @throws std::runtime_error if the font can't be used */
    [[nodiscard]] TextPicture draw (const std::string& text, const TextStyle& style);

private:
    struct Fonts;
    std::unique_ptr<Fonts> m_fonts;
};
} // namespace WallpaperEngine::Render
