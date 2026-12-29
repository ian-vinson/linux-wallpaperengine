#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "WallpaperEngine/Data/Parsers/MdlvMeshParser.h"

using namespace WallpaperEngine::Data::Parsers;

namespace {
/** Writes small model files, every part is one triangle */
struct File {
    std::vector<char> data = {};

    template <typename T> File& add (const T& value) {
	const auto* bytes = reinterpret_cast<const char*> (&value);
	this->data.insert (this->data.end (), bytes, bytes + sizeof (value));
	return *this;
    }

    File& text (const std::string& value) {
	this->data.insert (this->data.end (), value.c_str (), value.c_str () + value.size () + 1);
	return *this;
    }

    File& header (const std::string& version, const uint32_t parts) {
	return this->text (version).add<uint32_t> (15).add<uint32_t> (1).add<uint32_t> (parts);
    }

    File& box () {
	for (int index = 0; index < 6; index++) {
	    this->add (1.0f);
	}
	return *this;
    }

    File& vertices (const uint32_t count = 3) {
	this->add<uint32_t> (15).add<uint32_t> (count * 48);
	for (uint32_t index = 0; index < count; index++) {
	    const auto value = static_cast<float> (index);
	    this->add (value).add (value + 1).add (value + 2); // position
	    this->add (0.0f).add (0.0f).add (1.0f); // normal
	    this->add (1.0f).add (0.0f).add (0.0f).add (1.0f); // tangent
	    this->add (value / 2).add (0.25f);
	}
	return *this;
    }

    template <typename T> File& triangle (const T a, const T b, const T c) {
	return this->add<uint32_t> (3 * sizeof (T)).add (a).add (b).add (c);
    }
};
}

TEST_CASE ("A model with several parts") {
    File file;
    file.header ("MDLV0023", 2);
    file.text ("materials/first.json").add<uint32_t> (0).box ().vertices ().triangle<uint16_t> (0, 1, 2);
    file.add<uint32_t> (0).add<uint16_t> (0);
    file.text ("materials/second.json").add<uint32_t> (0).box ().vertices ().triangle<uint16_t> (2, 1, 0);
    file.add<uint32_t> (0).add<uint16_t> (0).add<char> (0);

    const auto model = parseMdlv (file.data);

    REQUIRE (model.version == "MDLV0023");
    REQUIRE_FALSE (model.hasSkeleton);
    REQUIRE (model.subMeshes.size () == 2);
    REQUIRE (model.subMeshes[0].materialPath == "materials/first.json");
    REQUIRE (model.subMeshes[1].materialPath == "materials/second.json");
    REQUIRE (model.subMeshes[0].positions == std::vector<float> { 0, 1, 2, 1, 2, 3, 2, 3, 4 });
    REQUIRE (model.subMeshes[0].normals == std::vector<float> { 0, 0, 1, 0, 0, 1, 0, 0, 1 });
    REQUIRE (model.subMeshes[0].tangents == std::vector<float> { 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1 });
    REQUIRE (model.subMeshes[0].uvs == std::vector<float> { 0, 0.25f, 0.5f, 0.25f, 1, 0.25f });
    REQUIRE (model.subMeshes[1].indices == std::vector<uint32_t> { 2, 1, 0 });
}

TEST_CASE ("A material's name right after indices that look like text") {
    // older versions have nothing in between
    constexpr uint16_t looksLikeText = 0x4141;
    File file;
    file.header ("MDLV0017", 2);
    file.text ("materials/first.json").add<uint32_t> (0).box ().vertices (looksLikeText + 1);
    file.triangle<uint16_t> (looksLikeText, looksLikeText, looksLikeText);
    file.text ("materials/second.json").add<uint32_t> (0).box ().vertices ().triangle<uint16_t> (0, 1, 2);

    const auto model = parseMdlv (file.data);

    REQUIRE (model.subMeshes.size () == 2);
    REQUIRE (model.subMeshes[1].materialPath == "materials/second.json");
}

TEST_CASE ("A model with more than 65536 vertices") {
    File file;
    file.header ("MDLV0023", 1).text ("materials/big.json").add<uint32_t> (1).box ();
    file.vertices (70000).triangle<uint32_t> (0, 65536, 69999).add<uint32_t> (0).add<uint16_t> (0);

    REQUIRE (parseMdlv (file.data).subMeshes.at (0).indices == std::vector<uint32_t> { 0, 65536, 69999 });
}

TEST_CASE ("A model from before the boxes") {
    File file;
    file.header ("MDLV0016", 1).text ("materials/old.json").add<uint32_t> (0).vertices ().triangle<uint16_t> (0, 1, 2);

    REQUIRE (parseMdlv (file.data).subMeshes.size () == 1);
}

TEST_CASE ("A model with bones is only recognised") {
    File file;
    file.header ("MDLV0023", 1).text ("materials/bones.json").add<uint32_t> (0).box ().vertices ();
    file.triangle<uint16_t> (0, 1, 2).add<uint32_t> (0).add<uint16_t> (0).text ("MDLS0004");

    const auto model = parseMdlv (file.data);

    REQUIRE (model.hasSkeleton);
    REQUIRE (model.subMeshes.empty ());
}

TEST_CASE ("Damaged models are refused") {
    File file;
    file.header ("MDLV0023", 1).text ("materials/a.json").add<uint32_t> (0).box ().vertices ();

    SECTION ("an index that doesn't exist") {
	file.triangle<uint16_t> (0, 1, 3).add<uint32_t> (0).add<uint16_t> (0);
	REQUIRE_THROWS (parseMdlv (file.data));
    }
    SECTION ("cut off anywhere") {
	file.triangle<uint16_t> (0, 1, 2).add<uint32_t> (0).add<uint16_t> (0);
	REQUIRE_NOTHROW (parseMdlv (file.data));
	for (size_t size = 0; size < file.data.size (); size++) {
	    REQUIRE_THROWS (parseMdlv ({ file.data.begin (), file.data.begin () + static_cast<std::ptrdiff_t> (size) }));
	}
    }
}
