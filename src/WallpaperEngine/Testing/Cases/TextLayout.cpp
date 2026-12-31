#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

#include "WallpaperEngine/Render/TextLayout.h"

using namespace WallpaperEngine::Render;

namespace {
std::optional<TextLayout> dejaVu () {
    for (const auto* path : { "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
			      "/usr/share/fonts/dejavu/DejaVuSans.ttf" }) {
	if (std::filesystem::exists (path)) {
	    std::ifstream file (path, std::ios::binary);
	    return std::optional<TextLayout> (
		std::in_place,
		std::vector<uint8_t> (std::istreambuf_iterator<char> (file), std::istreambuf_iterator<char> ())
	    );
	}
    }
    return std::nullopt;
}

struct Expected {
    std::string text;
    TextStyle style;
    int width, height;
};
}

// the numbers are the sizes that scripts in the real program read
TEST_CASE ("Texts are as large as in the real program") {
    auto layout = dejaVu ();
    if (!layout.has_value ()) {
	SKIP ("DejaVu Sans isn't installed");
    }

    const std::string sentence = "Hello world again";
    const std::vector<Expected> cases = {
	{ "H", {}, 87, 155 },
	{ "HH", {}, 187, 155 },
	{ "j", {}, 28, 155 },
	{ " H", {}, 87, 155 },
	{ "H ", {}, 100, 155 },
	{ "", {}, 0, 0 },
	{ " ", {}, 0, 0 },
	{ "H\tH", {}, 187, 155 },
	{ "AV", {}, 172, 155 },
	{ "11:36", {}, 373, 155 },
	{ "ffi", {}, 117, 155 },
	{ "H", { .pointSize = 8 }, 22, 39 },
	{ "H", { .pointSize = 32.5f }, 89, 158 },
	{ "H", { .pointSize = 200 }, 545, 970 },
	{ "H\nH", {}, 87, 310 },
	{ "H\r\nH", {}, 87, 310 },
	{ "H\n", {}, 87, 155 },
	{ "H\n\nH", {}, 87, 465 },
	{ "HHH", { .spacing = { 10, 0 } }, 307, 155 },
	{ "H\nH\nH", { .spacing = { 0, 10 } }, 87, 495 },
	{ "HH\nHH", { .spacing = { -5, -5 } }, 182, 300 },
	{ sentence, {}, 1142, 155 },
	{ sentence, { .maxWidth = 800 }, 733, 310 },
	{ sentence, { .maxWidth = 500 }, 356, 465 },
	{ sentence, { .maxWidth = 300 }, 271, 930 },
	{ sentence, { .maxWidth = 50 }, 104, 2325 },
	{ sentence, { .maxWidth = 500, .maxRows = 1 }, 483, 155 },
	{ sentence, { .maxWidth = 500, .maxRows = 2 }, 477, 310 },
	{ sentence, { .maxWidth = 500, .maxRows = 1, .ellipsis = true }, 455, 155 },
	{ sentence, { .maxWidth = 300, .maxRows = 2, .ellipsis = true }, 244, 310 },
	{ "H\nHH\nHHH", { .maxRows = 1 }, 87, 155 },
	{ "H\nHH\nHHH", { .maxRows = 2 }, 187, 310 },
	{ "H\nHH\nHHH", { .maxRows = 2, .ellipsis = true }, 318, 310 },
	{ "HH HH", { .maxWidth = 187 }, 187, 310 },
	{ "HH HH", { .maxWidth = 186 }, 87, 620 },
	{ "H H H", { .maxWidth = 229 }, 229, 310 },
	{ "H  H  H", { .maxWidth = 300 }, 271, 310 },
	{ "HH\nHHHH H", { .maxWidth = 300 }, 287, 465 },
	{ "H HHHH", { .maxWidth = 300 }, 287, 465 },
	{ "H-H-H-H", { .maxWidth = 300 }, 290, 310 },
	{ "   HH HH", { .maxWidth = 300 }, 187, 310 },
	{ "HH", { .maxWidth = 10 }, 87, 310 },
	{ "HHH", { .spacing = { 50, 0 }, .maxWidth = 300 }, 237, 310 },
	{ "HHHHH", { .maxWidth = 300, .maxRows = 1, .ellipsis = true }, 218, 155 },
	{ "H HHHHH", { .maxWidth = 300, .maxRows = 2, .ellipsis = true }, 218, 310 },
	{ "HHH", { .maxWidth = 300, .maxRows = 1, .ellipsis = true }, 287, 155 },
    };

    for (const auto& [text, style, width, height] : cases) {
	const auto picture = layout->draw (text, style);
	INFO ('"' << text << "\" at most " << style.maxWidth << " wide and " << style.maxRows << " rows");
	CHECK (picture.width == width);
	CHECK (picture.height == height);
    }
}

TEST_CASE ("Rows of text are where the alignment says") {
    auto layout = dejaVu ();
    if (!layout.has_value ()) {
	SKIP ("DejaVu Sans isn't installed");
    }

    const auto edges = [&] (const std::string& align) {
	const auto picture = layout->draw ("HHH\nH", { .align = align });
	int first = picture.width, last = 0;
	for (size_t i = picture.pixels.size () / 2; i < picture.pixels.size (); i++) {
	    if (picture.pixels[i] > 128) {
		first = std::min (first, static_cast<int> (i % picture.width));
		last = std::max (last, static_cast<int> (i % picture.width));
	    }
	}
	return std::pair (first, last);
    };

    CHECK (edges ("left") == std::pair (13, 86));
    CHECK (edges ("right") == std::pair (213, 286));
    CHECK (edges ("center") == std::pair (113, 186));
}

TEST_CASE ("The outline of a text takes no room and goes around the letters") {
    auto layout = dejaVu ();
    if (!layout.has_value ()) {
	SKIP ("DejaVu Sans isn't installed");
    }

    const auto plain = layout->draw ("I", {});
    const auto outlined = layout->draw ("I", { .outline = 8.0f });
    REQUIRE (plain.letters.empty ());
    REQUIRE (plain.margin == 0);
    REQUIRE (outlined.width == plain.width);
    REQUIRE (outlined.height == plain.height);
    REQUIRE (outlined.margin > 8);

    // one row through the middle of the letter
    const int width = outlined.width + outlined.margin * 2;
    const size_t row = static_cast<size_t> (outlined.margin + outlined.height / 2) * width;
    float letter = 0.0f, line = 0.0f;
    for (int x = 0; x < width; x++) {
	const float covered = static_cast<float> (outlined.pixels[row + x]) / 255.0f;
	const float inside = static_cast<float> (outlined.letters[row + x]) / 255.0f;
	letter += covered * inside;
	line += covered * (1.0f - inside);
    }
    float before = 0.0f;
    for (int x = 0; x < plain.width; x++) {
	before += static_cast<float> (plain.pixels[static_cast<size_t> (plain.height / 2) * plain.width + x]) / 255.0f;
    }
    REQUIRE (std::abs (letter - before) < 0.2f);
    REQUIRE (std::abs (line - 16.0f) < 0.2f);
}
