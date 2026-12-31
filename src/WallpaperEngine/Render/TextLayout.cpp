#include "TextLayout.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <map>
#include <stdexcept>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_STROKER_H

#include <fontconfig/fontconfig.h>
#include <hb-ft.h>
#include <hb.h>

#include <glm/common.hpp>

using namespace WallpaperEngine::Render;

namespace {
/** Bigger pictures than this don't fit in a texture */
constexpr int MAX_SIDE = 8192;
constexpr char32_t ELLIPSIS = U'\u2026';

struct Face {
    std::vector<uint8_t> data = {};
    FT_Face face = nullptr;
    hb_font_t* shaper = nullptr;
};

struct Glyph {
    const Face* face;
    FT_UInt index;
    glm::ivec2 place;
};

struct Row {
    std::vector<Glyph> glyphs = {};
    int left = 0;
    int right = 0;

    [[nodiscard]] int width () const { return this->right - this->left; }
};

/** Bytes that aren't UTF-8 are left out */
std::u32string decode (const std::string& text) {
    std::u32string result;
    for (size_t i = 0; i < text.size ();) {
	const auto lead = static_cast<unsigned char> (text[i++]);
	const int more = lead < 0x80 ? 0 : (lead >> 5) == 6 ? 1 : (lead >> 4) == 14 ? 2 : (lead >> 3) == 30 ? 3 : -1;
	if (more < 0) {
	    continue;
	}
	char32_t character = more == 0 ? lead : lead & (0x3F >> more);
	int read = 0;
	for (; read < more && i < text.size () && (static_cast<unsigned char> (text[i]) & 0xC0) == 0x80; read++, i++) {
	    character = (character << 6) | (static_cast<unsigned char> (text[i]) & 0x3F);
	}
	if (read == more) {
	    result += character;
	}
    }
    return result;
}

std::u32string trimmed (const std::u32string& text) {
    const auto first = text.find_first_not_of (U' ');
    return first == std::u32string::npos ? std::u32string ()
					 : text.substr (first, text.find_last_not_of (U' ') - first + 1);
}

/** The file of the font that fits best. index is the one in the file */
std::string findFontFile (const std::string& family, const char32_t character, int& index) {
    FcPattern* pattern = FcPatternCreate ();
    if (!family.empty ()) {
	FcPatternAddString (pattern, FC_FAMILY, reinterpret_cast<const FcChar8*> (family.c_str ()));
    }
    if (character != 0) {
	FcCharSet* characters = FcCharSetCreate ();
	FcCharSetAddChar (characters, character);
	FcPatternAddCharSet (pattern, FC_CHARSET, characters);
	FcCharSetDestroy (characters);
	FcPatternAddBool (pattern, FC_COLOR, FcFalse);
    }
    FcPatternAddBool (pattern, FC_SCALABLE, FcTrue);
    FcConfigSubstitute (nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute (pattern);

    std::string result;
    FcResult found = FcResultNoMatch;
    if (FcPattern* match = FcFontMatch (nullptr, pattern, &found); match != nullptr) {
	FcChar8* file = nullptr;
	if (FcPatternGetString (match, FC_FILE, 0, &file) == FcResultMatch) {
	    result = reinterpret_cast<const char*> (file);
	    if (FcPatternGetInteger (match, FC_INDEX, 0, &index) != FcResultMatch) {
		index = 0;
	    }
	}
	FcPatternDestroy (match);
    }
    FcPatternDestroy (pattern);
    return result;
}

/**
 * A letter with a line around it, in the same way as FreeType draws the letter alone
 *
 * @param use Gets both pictures and where their upper left corners are, seen from the start of the baseline
 */
template <typename Use> void drawOutlined (const FT_GlyphSlot slot, FT_Stroker stroker, const Use& use) {
    FT_Glyph letter = nullptr;
    FT_Glyph whole = nullptr;
    if (FT_Get_Glyph (slot, &letter) != 0) {
	return;
    }
    if (FT_Glyph_Copy (letter, &whole) == 0) {
	if (FT_Glyph_StrokeBorder (&whole, stroker, false, true) == 0
	    && FT_Glyph_To_Bitmap (&whole, FT_RENDER_MODE_NORMAL, nullptr, true) == 0
	    && FT_Glyph_To_Bitmap (&letter, FT_RENDER_MODE_NORMAL, nullptr, true) == 0) {
	    use (*reinterpret_cast<FT_BitmapGlyph> (letter), *reinterpret_cast<FT_BitmapGlyph> (whole));
	}
	FT_Done_Glyph (whole);
    }
    FT_Done_Glyph (letter);
}

/** How much of a pixel of the picture a letter covers */
float coverage (const FT_BitmapGlyphRec& glyph, const glm::ivec2& start, const int x, const int y) {
    const int column = x - start.x - glyph.left;
    const int row = y - start.y + glyph.top;
    if (column < 0 || row < 0 || column >= static_cast<int> (glyph.bitmap.width)
	|| row >= static_cast<int> (glyph.bitmap.rows)) {
	return 0.0f;
    }
    return static_cast<float> (glyph.bitmap.buffer[row * glyph.bitmap.pitch + column]) / 255.0f;
}
}

struct TextLayout::Fonts {
    FT_Library library = nullptr;
    FT_Stroker stroker = nullptr;
    std::vector<std::unique_ptr<Face>> faces = {};
    std::string family = {};
    /** The face of characters that the first one doesn't have */
    std::map<char32_t, const Face*> others = {};
    std::map<std::string, const Face*> files = {};
    float pointSize = 0.0f;

    Fonts () {
	if (FT_Init_FreeType (&this->library) != 0) {
	    throw std::runtime_error ("Cannot start FreeType");
	}
	FT_Stroker_New (this->library, &this->stroker);
    }

    ~Fonts () {
	for (const auto& face : this->faces) {
	    hb_font_destroy (face->shaper);
	    FT_Done_Face (face->face);
	}
	FT_Stroker_Done (this->stroker);
	FT_Done_FreeType (this->library);
    }

    void setSize (const Face& face) const {
	FT_Set_Char_Size (face.face, 0, std::lround (this->pointSize * 64.0f), 300, 300);
	hb_ft_font_changed (face.shaper);
    }

    const Face* add (std::vector<uint8_t> data, const std::string& file, const int index) {
	auto face = std::make_unique<Face> ();
	face->data = std::move (data);
	const auto error = file.empty ()
	    ? FT_New_Memory_Face (
		  this->library, face->data.data (), static_cast<FT_Long> (face->data.size ()), 0, &face->face
	      )
	    : FT_New_Face (this->library, file.c_str (), index, &face->face);
	if (error != 0) {
	    return nullptr;
	}
	FT_Select_Charmap (face->face, FT_ENCODING_UNICODE);
	face->shaper = hb_ft_font_create_referenced (face->face);
	return this->faces.emplace_back (std::move (face)).get ();
    }

    const Face* faceFor (const char32_t character) {
	const Face* first = this->faces.front ().get ();
	if (character <= U' ' || FT_Get_Char_Index (first->face, character) != 0) {
	    return first;
	}
	if (const auto known = this->others.find (character); known != this->others.end ()) {
	    return known->second;
	}

	int index = 0;
	const auto file = findFontFile (this->family, character, index);
	const auto key = file + "#" + std::to_string (index);
	if (!file.empty () && !this->files.contains (key)) {
	    const Face* face = this->add ({}, file, index);
	    if (face != nullptr) {
		this->setSize (*face);
	    }
	    this->files[key] = face;
	}
	const Face* face = file.empty () ? nullptr : this->files[key];
	const bool usable = face != nullptr && FT_Get_Char_Index (face->face, character) != 0;
	return this->others[character] = usable ? face : first;
    }

    /** One row, without spaces at its start. Spaces at its end count, except for the width of the last one */
    Row arrange (const std::u32string& text, const float spacing) {
	Row row;
	int pen = 0;
	const auto start = std::min (text.find_first_not_of (U' '), text.size ());

	for (size_t from = start, to; from < text.size (); from = to) {
	    const Face* face = this->faceFor (text[from]);
	    for (to = from + 1; to < text.size () && this->faceFor (text[to]) == face;) {
		to++;
	    }

	    hb_buffer_t* buffer = hb_buffer_create ();
	    hb_buffer_add_utf32 (
		buffer, reinterpret_cast<const uint32_t*> (text.data ()), static_cast<int> (text.size ()),
		static_cast<unsigned int> (from), static_cast<int> (to - from)
	    );
	    hb_buffer_guess_segment_properties (buffer);
	    hb_shape (face->shaper, buffer, nullptr, 0);

	    unsigned int count = 0;
	    const auto* infos = hb_buffer_get_glyph_infos (buffer, &count);
	    const auto* positions = hb_buffer_get_glyph_positions (buffer, &count);
	    for (unsigned int i = 0; i < count; i++) {
		const glm::ivec2 place (pen + (positions[i].x_offset >> 6), positions[i].y_offset >> 6);
		// measured: a control character, like a tab, takes no room
		if (text[infos[i].cluster] < U' ') {
		    continue;
		}
		if (FT_Load_Glyph (face->face, infos[i].codepoint, FT_LOAD_NO_BITMAP | FT_LOAD_RENDER) == 0) {
		    const auto* slot = face->face->glyph;
		    row.left = std::min (row.left, place.x + slot->bitmap_left);
		    row.right
			= std::max (row.right, place.x + slot->bitmap_left + static_cast<int> (slot->bitmap.width));
		    row.glyphs.push_back ({ face, infos[i].codepoint, place });
		}
		pen += (positions[i].x_advance >> 6) + static_cast<int> (spacing);
	    }
	    hb_buffer_destroy (buffer);
	}
	return row;
    }
};

TextLayout::TextLayout (std::vector<uint8_t> font) : m_fonts (std::make_unique<Fonts> ()) {
    if (this->m_fonts->add (std::move (font), "", 0) == nullptr) {
	throw std::runtime_error ("Cannot read the font");
    }
}

TextLayout::TextLayout (const std::string& family) : m_fonts (std::make_unique<Fonts> ()) {
    this->m_fonts->family = family;
    int index = 0;
    const auto file = findFontFile (family, 0, index);
    if (file.empty () || this->m_fonts->add ({}, file, index) == nullptr) {
	throw std::runtime_error ("Cannot find a font for " + family);
    }
}

TextLayout::~TextLayout () = default;

// Measured in the real program: scripts there read the size of 50 texts, and recordings show where the rows are
TextPicture TextLayout::draw (const std::string& text, const TextStyle& style) {
    auto& fonts = *this->m_fonts;
    const Face& first = *fonts.faces.front ();

    if (const float size = std::clamp (style.pointSize, 0.1f, 1000.0f); fonts.pointSize != size) {
	fonts.pointSize = size;
	for (const auto& face : fonts.faces) {
	    fonts.setSize (*face);
	}
    }

    const bool limited = style.maxWidth > 0.0f;
    const auto arrange = [&] (const std::u32string& part) { return fonts.arrange (part, style.spacing.x); };
    const auto fits = [&] (const std::u32string& part) {
	return !limited || static_cast<float> (arrange (part).width ()) <= style.maxWidth;
    };
    /** How many letters fit in a row, at least one */
    const auto lettersThatFit = [&] (const std::u32string& part, const std::u32string& end) {
	size_t count = 1;
	while (count < part.size () && fits (part.substr (0, count + 1) + end)) {
	    count++;
	}
	return count;
    };

    std::vector<Row> rows;
    bool full = false;
    const auto add = [&] (const std::u32string& part, const bool fill) {
	Row row = arrange (part);
	if (fill && style.justify && limited) {
	    const auto gaps = std::ranges::count (trimmed (part), U' ');
	    if (gaps > 0 && row.glyphs.size () > 1) {
		// the same extra room at every space
		Row wide;
		const float extra = (style.maxWidth - static_cast<float> (row.width ())) / static_cast<float> (gaps);
		int shift = 0, passed = 0;
		const FT_UInt space = FT_Get_Char_Index (first.face, U' ');
		for (auto glyph : row.glyphs) {
		    glyph.place.x += shift;
		    wide.glyphs.push_back (glyph);
		    if (glyph.face == &first && glyph.index == space) {
			shift = static_cast<int> (std::lround (extra * static_cast<float> (++passed)));
		    }
		}
		wide.left = row.left;
		wide.right = row.right + shift;
		row = std::move (wide);
	    }
	}
	rows.push_back (std::move (row));
    };

    const auto characters = decode (text);
    for (size_t start = 0; start < characters.size () && !full;) {
	auto end = std::min (characters.find (U'\n', start), characters.size ());
	auto rest = characters.substr (start, end - start);
	std::erase (rest, U'\r');
	start = end + 1;

	do {
	    const bool last = style.maxRows > 0 && static_cast<int> (rows.size ()) + 1 == style.maxRows;
	    const bool more = start < characters.size ();
	    if (last) {
		full = true;
		if (fits (rest) && !(more && style.ellipsis)) {
		    add (rest, false);
		} else if (style.ellipsis) {
		    const std::u32string mark (1, ELLIPSIS);
		    const auto shown = trimmed (rest);
		    add (trimmed (shown.substr (0, lettersThatFit (shown, mark))) + mark, false);
		} else {
		    const auto shown = trimmed (rest);
		    add (trimmed (shown.substr (0, lettersThatFit (shown, {}))), false);
		}
		break;
	    }
	    if (fits (rest)) {
		add (rest, false);
		break;
	    }

	    rest = trimmed (rest);
	    // as many words as fit, or as many letters of the first one
	    size_t length = 0;
	    for (auto space = rest.find (U' '); space != std::u32string::npos && fits (rest.substr (0, space));
		 space = rest.find (U' ', rest.find_first_not_of (U' ', space))) {
		length = space;
	    }
	    const bool words = length > 0;
	    if (!words) {
		length = lettersThatFit (rest, {});
	    }
	    add (rest.substr (0, length), words);
	    rest = trimmed (rest.substr (length));
	} while (!rest.empty ());
    }

    TextPicture picture;
    for (const auto& row : rows) {
	picture.width = std::max (picture.width, row.width ());
    }
    if (rows.empty () || picture.width == 0) {
	return {};
    }

    const auto& metrics = first.face->size->metrics;
    const int ascent = static_cast<int> (metrics.ascender >> 6);
    const int step = static_cast<int> (metrics.height >> 6) + static_cast<int> (style.spacing.y);
    picture.below = step - ascent;
    picture.width = std::min (picture.width, MAX_SIDE);
    picture.height = std::clamp (step * static_cast<int> (rows.size ()), 1, MAX_SIDE);

    const bool outlined = style.outline > 0.0f;
    if (outlined) {
	// corners can be longer than the line is wide
	constexpr int LongestCorner = 4;
	picture.margin = static_cast<int> (std::ceil (style.outline * LongestCorner)) + 1;
	FT_Stroker_Set (
	    fonts.stroker, std::lround (style.outline * 64.0f), FT_STROKER_LINECAP_BUTT,
	    FT_STROKER_LINEJOIN_MITER_FIXED, LongestCorner << 16
	);
    }
    const glm::ivec2 size (picture.width + picture.margin * 2, picture.height + picture.margin * 2);
    picture.pixels.resize (static_cast<size_t> (size.x) * size.y);
    picture.letters.resize (outlined ? picture.pixels.size () : 0);

    for (size_t r = 0; r < rows.size (); r++) {
	const auto& row = rows[r];
	const int space = picture.width - row.width ();
	const int x = (style.align == "left" ? 0 : style.align == "right" ? space : space / 2) - row.left;
	const int baseline = static_cast<int> (r) * step + ascent;

	for (const auto& glyph : row.glyphs) {
	    if (outlined) {
		if (FT_Load_Glyph (glyph.face->face, glyph.index, FT_LOAD_NO_BITMAP) != 0) {
		    continue;
		}
		const glm::ivec2 start (picture.margin + x + glyph.place.x, picture.margin + baseline - glyph.place.y);
		drawOutlined (glyph.face->face->glyph, fonts.stroker, [&] (const auto& letter, const auto& whole) {
		    const glm::ivec2 from = glm::max (start + glm::ivec2 (whole.left, -whole.top), 0);
		    const glm::ivec2 to = glm::min (
			start + glm::ivec2 (whole.left, -whole.top)
			    + glm::ivec2 (static_cast<int> (whole.bitmap.width), static_cast<int> (whole.bitmap.rows)),
			size
		    );
		    for (int py = from.y; py < to.y; py++) {
			for (int px = from.x; px < to.x; px++) {
			    const size_t at = static_cast<size_t> (py) * size.x + px;
			    const float inside = coverage (letter, start, px, py);
			    const float covered = std::max (inside, coverage (whole, start, px, py));
			    // it's drawn over the letters before it
			    const float before = static_cast<float> (picture.pixels[at]) / 255.0f * (1.0f - covered);
			    const float insideBefore = static_cast<float> (picture.letters[at]) / 255.0f;
			    const float all = covered + before;
			    if (all > 0.0f) {
				picture.letters[at] = static_cast<uint8_t> (
				    std::lround ((inside + before * insideBefore) / all * 255.0f)
				);
				picture.pixels[at] = static_cast<uint8_t> (std::lround (all * 255.0f));
			    }
			}
		    }
		});
		continue;
	    }
	    if (FT_Load_Glyph (glyph.face->face, glyph.index, FT_LOAD_NO_BITMAP | FT_LOAD_RENDER) != 0) {
		continue;
	    }
	    const auto* slot = glyph.face->face->glyph;
	    if (slot->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) {
		continue;
	    }
	    const glm::ivec2 corner (
		x + glyph.place.x + slot->bitmap_left, baseline - glyph.place.y - slot->bitmap_top
	    );
	    for (int gy = std::max (0, -corner.y); gy < static_cast<int> (slot->bitmap.rows); gy++) {
		if (corner.y + gy >= picture.height) {
		    break;
		}
		for (int gx = std::max (0, -corner.x);
		     gx < static_cast<int> (slot->bitmap.width) && corner.x + gx < picture.width; gx++) {
		    auto& pixel = picture.pixels[static_cast<size_t> (corner.y + gy) * picture.width + corner.x + gx];
		    pixel = std::max (pixel, slot->bitmap.buffer[gy * slot->bitmap.pitch + gx]);
		}
	    }
	}
    }

    return picture;
}
