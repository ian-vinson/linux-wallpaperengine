#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/Parsers/TextureParser.h"

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Assets;

TEST_CASE ("Texture flags of newer editors don't stop a texture from loading") {
    REQUIRE (TextureParser::parseTextureFlags (TextureFlags_ClampUVs) == TextureFlags_ClampUVs);
    REQUIRE (TextureParser::parseTextureFlags (TextureFlags_ClampUVs | (1u << 20) | (1u << 23)) == TextureFlags_ClampUVs);
}
