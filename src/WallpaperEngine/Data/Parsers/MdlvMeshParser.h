#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace WallpaperEngine::Data::Parsers {
struct MdlvSubMesh {
    std::vector<float> positions; // 3 floats per vertex
    std::vector<float> normals; // 3 floats per vertex
    std::vector<float> tangents; // 4 floats per vertex, the last one is the side of the bitangent
    std::vector<float> uvs; // 2 floats per vertex
    std::vector<uint32_t> bones; // 4 numbers per vertex, empty if it has none
    std::vector<float> boneWeights; // 4 floats per vertex, empty if it has none
    std::vector<uint32_t> indices;
    std::string materialPath;
};

struct MdlvParseResult {
    std::string version;
    /** The model has bones, PuppetModel reads them */
    bool hasSkeleton = false;
    std::vector<MdlvSubMesh> subMeshes;
};

/**
 * Reads a 3D model from front to back:
 *
 *   text "MDLV0023", then as 32-bit numbers: what a vertex has, 1, how many parts
 *   for every part:
 *     text          its material
 *     number        1 if the indices have 32 bits, 0 if they have 16
 *     6 floats      the box around it (since version 17)
 *     number        what a vertex has
 *     number, data  bytes and vertices
 *     number, data  bytes and indices
 *     6 bytes       not known (since version 23)
 *   text "MDLS...", and the bones, if there are any
 *
 * @throws std::runtime_error if the file is damaged or has another structure
 */
MdlvParseResult parseMdlv (const std::vector<char>& data);
}
