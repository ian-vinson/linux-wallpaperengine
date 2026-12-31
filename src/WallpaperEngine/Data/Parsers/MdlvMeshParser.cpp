#include "MdlvMeshParser.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

using namespace WallpaperEngine::Data::Parsers;

namespace {
// what a vertex has besides its position and texture coordinates, in this order
constexpr uint32_t VertexNormal = 0x2;
constexpr uint32_t VertexTangent = 0x4;
constexpr uint32_t VertexWidePosition = 0x10000;
constexpr uint32_t VertexBones = 0x1800000;

class Reader {
public:
    explicit Reader (const std::vector<char>& data) : m_data (data) { }

    const char* take (const size_t bytes) {
	if (bytes > this->m_data.size () - this->m_offset) {
	    throw std::runtime_error ("The model ends too early");
	}
	const char* result = this->m_data.data () + this->m_offset;
	this->m_offset += bytes;
	return result;
    }

    uint32_t number () {
	uint32_t value;
	std::memcpy (&value, this->take (sizeof (value)), sizeof (value));
	return value;
    }

    std::string text () {
	const auto from = this->m_data.begin () + static_cast<std::ptrdiff_t> (this->m_offset);
	const auto end = std::find (from, this->m_data.end (), '\0');
	if (end == this->m_data.end ()) {
	    throw std::runtime_error ("The model ends too early");
	}
	this->m_offset += static_cast<size_t> (end - from) + 1;
	return { from, end };
    }

    [[nodiscard]] std::string_view rest () const {
	return std::string_view (this->m_data.data (), this->m_data.size ()).substr (this->m_offset);
    }

private:
    const std::vector<char>& m_data;
    size_t m_offset = 0;
};

MdlvSubMesh readPart (Reader& reader, const int version) {
    MdlvSubMesh part;
    part.materialPath = reader.text ();
    const bool wideIndices = reader.number () != 0;
    if (version >= 17) {
	reader.take (6 * sizeof (float));
    }

    const uint32_t has = reader.number ();
    const size_t normalOffset = (has & VertexWidePosition) ? 4 : 3;
    const size_t tangentOffset = normalOffset + ((has & VertexNormal) ? 3 : 0);
    const size_t boneOffset = tangentOffset + ((has & VertexTangent) ? 4 : 0);
    const size_t uvOffset = boneOffset + ((has & VertexBones) ? 8 : 0);
    const size_t stride = (uvOffset + 2) * sizeof (float);

    const size_t vertexBytes = reader.number ();
    if (vertexBytes % stride != 0) {
	throw std::runtime_error ("The model has vertices of an unknown kind");
    }
    const size_t vertices = vertexBytes / stride;
    const char* vertexData = reader.take (vertexBytes);

    part.positions.resize (vertices * 3);
    part.normals.resize (vertices * 3);
    part.tangents.resize (vertices * 4);
    part.uvs.resize (vertices * 2);
    if (has & VertexBones) {
	part.bones.resize (vertices * 4);
	part.boneWeights.resize (vertices * 4);
    }
    for (size_t index = 0; index < vertices; index++, vertexData += stride) {
	std::memcpy (&part.positions[index * 3], vertexData, 3 * sizeof (float));
	if (has & VertexNormal) {
	    std::memcpy (&part.normals[index * 3], vertexData + normalOffset * sizeof (float), 3 * sizeof (float));
	}
	if (has & VertexTangent) {
	    std::memcpy (&part.tangents[index * 4], vertexData + tangentOffset * sizeof (float), 4 * sizeof (float));
	}
	if (has & VertexBones) {
	    std::memcpy (&part.bones[index * 4], vertexData + boneOffset * sizeof (float), 4 * sizeof (uint32_t));
	    std::memcpy (
		&part.boneWeights[index * 4], vertexData + (boneOffset + 4) * sizeof (float), 4 * sizeof (float)
	    );
	}
	std::memcpy (&part.uvs[index * 2], vertexData + uvOffset * sizeof (float), 2 * sizeof (float));
    }

    const size_t indexSize = wideIndices ? sizeof (uint32_t) : sizeof (uint16_t);
    const size_t indexBytes = reader.number ();
    if (indexBytes % (indexSize * 3) != 0) {
	throw std::runtime_error ("The model has incomplete triangles");
    }
    const char* indexData = reader.take (indexBytes);
    part.indices.resize (indexBytes / indexSize);
    for (auto& index : part.indices) {
	// little endian, so the short ones fill the lower half
	index = 0;
	std::memcpy (&index, indexData, indexSize);
	indexData += indexSize;
	if (index >= vertices) {
	    throw std::runtime_error ("The model uses vertices it doesn't have");
	}
    }

    return part;
}
}

MdlvParseResult WallpaperEngine::Data::Parsers::parseMdlv (const std::vector<char>& data) {
    Reader reader (data);
    MdlvParseResult result { .version = reader.text () };

    if (!result.version.starts_with ("MDLV")) {
	throw std::runtime_error ("Not a model");
    }
    const int version = std::atoi (result.version.c_str () + 4);

    reader.number ();
    reader.number ();
    const uint32_t parts = reader.number ();

    for (uint32_t index = 0; index < parts; index++) {
	result.subMeshes.push_back (readPart (reader, version));
	if (version >= 23) {
	    reader.take (6);
	}
    }

    result.hasSkeleton = reader.rest ().find ("MDLS") != std::string_view::npos;

    return result;
}
