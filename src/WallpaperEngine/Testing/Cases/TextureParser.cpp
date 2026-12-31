#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Parsers/TextureParser.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Utils;
using namespace WallpaperEngine::Data::Assets;

TEST_CASE ("Texture flags of newer editors don't stop a texture from loading") {
    REQUIRE (TextureParser::parseTextureFlags (TextureFlags_ClampUVs) == TextureFlags_ClampUVs);
    REQUIRE (
	TextureParser::parseTextureFlags (TextureFlags_ClampUVs | (1u << 20) | (1u << 23)) == TextureFlags_ClampUVs
    );
}

namespace {
/** A white picture with 2x1 pixels, with this many more for options */
TextureUniquePtr readTexture (const uint32_t variants) {
    std::string data;
    const auto numbers = [&data] (const std::vector<uint32_t>& values) {
	data.append (reinterpret_cast<const char*> (values.data ()), values.size () * sizeof (uint32_t));
    };
    const auto text = [&data] (const std::string& value) { data.append (value.c_str (), value.size () + 1); };

    text ("TEXV0005");
    text ("TEXI0001");
    numbers ({ 0, 0, 2, 1, 2, 1, 0 });
    text ("TEXB0004");
    numbers ({ 1, UINT32_MAX, variants });
    for (uint32_t index = 1; index <= variants; index++) {
	numbers ({ 1, index, 0 });
	text (R"({"condition":{"condition":"3","name":"color"}})");
    }
    numbers ({ 1, 2, 1, 0, 8, 8, UINT32_MAX, UINT32_MAX });

    return TextureParser::parse (BinaryReader (std::make_shared<std::stringstream> (data)));
}
}

TEST_CASE ("Textures with other pictures for some options show the usual one") {
    for (const uint32_t variants : { 0, 1, 3 }) {
	const auto texture = readTexture (variants);
	REQUIRE_FALSE (texture->isVideoMp4);
	REQUIRE (texture->images.at (0).size () == 1);
	const auto& picture = *texture->images.at (0).front ();
	REQUIRE (picture.width == 2);
	REQUIRE (picture.height == 1);
	REQUIRE (picture.uncompressedSize == 8);
	REQUIRE (static_cast<unsigned char> (picture.uncompressedData[7]) == 255);
    }
}

TEST_CASE ("The header of a texture tells its format and the parts of a combined mask") {
    std::string data ("TEXV0005\0TEXI0001\0", 18);
    // roughness is the second part and emissive the fourth
    const uint32_t numbers[] = { TextureFormat_RG88, TextureFlags_ClampUVs | (0b1010u << 20), 4, 4, 3, 2, 0 };
    data.append (reinterpret_cast<const char*> (numbers), sizeof (numbers));

    const auto header = TextureParser::parseHeader (BinaryReader (std::make_shared<std::stringstream> (data)));
    REQUIRE (header.format == TextureFormat_RG88);
    REQUIRE (header.flags == TextureFlags_ClampUVs);
    REQUIRE (header.components == 0b1010);
    REQUIRE (header.width == 3);
    REQUIRE (header.height == 2);
}
