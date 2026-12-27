#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Utils/BinaryReader.h"

namespace WallpaperEngine::Data::Parsers {
using namespace WallpaperEngine::Data::Utils;

struct MdlvSubMesh {
    std::vector<float> positions; // 3 floats per vertex
    std::vector<float> normals; // 3 floats per vertex -- read directly from the confirmed offset
                                 // (12) in a static-layout (48-byte stride) block; for a skinned-
                                 // layout (80-byte stride) block encountered in a non-MDLS file
                                 // (not observed in practice, but handled defensively) the stored
                                 // normal offset is unconfirmed, so these are instead computed from
                                 // face winding, same as this parser's original behavior
    std::vector<float> uvs; // 2 floats per vertex
    std::vector<uint16_t> indices;
    std::optional<std::string> materialPath; // nearest preceding embedded ".json" path, if any
};

struct MdlvParseResult {
    std::string version;
    bool hasSkeleton = false; // "MDLS" marker found -- rigged/animated model, out of scope here
    std::vector<MdlvSubMesh> subMeshes;
};

// Full static-mesh parse: version check, MDLS-presence detection, every mesh sub-block up to the
// skeleton section (or EOF if none), each correlated with whichever embedded material path string
// immediately precedes it. Used by ObjectParser::parseModel3D() both to decide routing (skeleton
// present -> existing typeless-placeholder path, unchanged) and, when no skeleton, to build real
// CModel geometry.
MdlvParseResult parseMdlv (const std::vector<char>& data);
}
