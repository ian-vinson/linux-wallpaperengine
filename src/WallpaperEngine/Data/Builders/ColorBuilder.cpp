#include "ColorBuilder.h"
#include "VectorBuilder.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <glm/vec3.hpp>

const WallpaperEngine::Data::Model::Color WallpaperEngine::Data::Builders::ColorBuilder::White
    = WallpaperEngine::Data::Model::Color (1.0f, 1.0f, 1.0f, 1.0f);
const WallpaperEngine::Data::Model::Color WallpaperEngine::Data::Builders::ColorBuilder::Black
    = WallpaperEngine::Data::Model::Color (0.0f, 0.0f, 0.0f, 1.0f);

WallpaperEngine::Data::Model::Color
WallpaperEngine::Data::Builders::ColorBuilder::parse (const std::string& value, float alpha) {
    auto copy = value;

    // replace the actual separators with spaces to normalize them
    if (copy.find (',') != std::string::npos) {
	// replace comma separator with spaces so it's
	std::ranges::replace (copy, ',', ' ');
    }

    // hex colors should be converted to int colors
    if (copy.find ('#') == 0) {
	auto number = copy.substr (1);

	// expand short css notation into the right one
	// support for css notation
	if (number.size () == 3) {
	    number = std::format (
		"{}{}{}{}{}{}{:02x}", number.at (0), number.at (0), number.at (1), number.at (1), number.at (2),
		number.at (2), static_cast<int> (alpha * 255)
	    );
	} else if (number.size () == 4) {
	    number = std::format (
		"{}{}{}{}{}{}{}{}", number.at (0), number.at (0), number.at (1), number.at (1), number.at (2),
		number.at (2), number.at (3), number.at (3)
	    );
	} else if (number.size () == 6) {
	    // RRGGBB has no alpha byte, add it like the short form does
	    number += std::format ("{:02x}", static_cast<int> (alpha * 255));
	} else if (number.size () != 8) {
	    sLog.exception ("Invalid CSS color notation for ", value);
	}

	// parse hex color; RRGGBBAA needs all 32 bits, which overflows a signed int
	// for any red above 7f
	std::size_t parsed = 0;
	const auto color = static_cast<uint32_t> (std::stoul (number, &parsed, 16));

	if (parsed != number.size ()) {
	    sLog.exception ("Invalid CSS color notation for ", value);
	}

	return WallpaperEngine::Data::Model::Color (
	    (color >> 24 & 0xFF) / 255.0f, (color >> 16 & 0xFF) / 255.0f, (color >> 8 & 0xFF) / 255.0f,
	    (color & 0xFF) / 255.0f
	);
    }

    int vectorSize = VectorBuilder::preparseSize (copy);

    if (vectorSize != 3 && vectorSize != 4) {
	throw std::invalid_argument ("Invalid color value");
    }

    // Non-hex color strings are always WE's documented 0.0-1.0 float notation (WE_DOCS_REFERENCE.md
    // shows e.g. {"default":"1 1 1"} for white) -- there used to be a "no decimal point present ->
    // must be 0-255 integer notation, divide by 255" branch here, but that heuristic is ambiguous for
    // any whole-number float color (any component that's exactly 0 or 1, e.g. "1 1 1" white, "1 0 0"
    // red, "0 0 1" blue) and silently misparsed them as near-black (1/255 approx 0.004). No caller in
    // this codebase ever supplies genuine 0-255 integer color strings; removed rather than guessed at
    // a better heuristic. See NEW-39 in KNOWN_ISSUES_v4.txt for the real-world symptom this caused
    // (TechnoBeat's gradient_color effect rendering solid black instead of its configured gradient).
    return Model::Color (
	vectorSize == 3 ? glm::vec4 (VectorBuilder::parse<glm::vec3> (copy), alpha)
			: VectorBuilder::parse<glm::vec4> (copy)
    );
}