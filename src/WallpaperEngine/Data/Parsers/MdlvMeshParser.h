#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Utils/BinaryReader.h"

namespace WallpaperEngine::Data::Parsers {
using namespace WallpaperEngine::Data::Utils;

struct MdlvMeshBlock {
    size_t headerOffset = 0;
    uint32_t flags = 0;
    uint32_t vertexBytes = 0;
    uint32_t indexBytes = 0;
};

// Base skinned-vertex stride (position(12) + normal(12) + tangent(12) + tangent.w(4) + bone
// weights/indices(32) + uv(8) = 80 bytes) -- confirmed via Gwen Stacy's and Cyberpunk Lucy's
// puppets, both of which land exactly on their MDLS marker when walked with this stride starting
// from their block header (NEW-41/NEW-42 in KNOWN_ISSUES_v4.txt). Some puppet files carry one
// additional 4-byte per-vertex attribute, signalled by flags bit 0x00010000 (e.g. Chainsaw Man
// Reze's sl_puppet.mdl: a 314244-byte block only divides evenly by 84, not 80, and re-deriving
// the uv field from the tail of the stride -- always the last 8 bytes -- yields clean 0..1 UV
// values only at the resulting 76-byte offset). No block observed in the wild carries more than
// one extra attribute; extend this if that ever turns up.
constexpr uint32_t kSkinnedExtraAttributeFlag = 0x00010000u;
constexpr size_t kSkinnedBaseVertexStride = 80;
constexpr size_t kSkinnedExtraAttributeSize = 4;

inline size_t skinnedVertexStrideForFlags (uint32_t flags) {
    return kSkinnedBaseVertexStride + ((flags & kSkinnedExtraAttributeFlag) ? kSkinnedExtraAttributeSize : 0);
}

// Locates every mesh sub-block (a 4-byte flags word + 4-byte vertex-buffer-length prefix + vertex
// data + a 4-byte index-buffer-length prefix + index data) between markerSize and endOffset in an
// MDLV file. Each candidate's own flags word determines its vertex stride via
// skinnedVertexStrideForFlags() rather than a single caller-supplied stride -- this is what lets
// the scanner find sl_puppet.mdl's real 84-byte-stride block instead of only ever matching
// (or false-positive-matching) at stride 80. Used directly by CImage's puppet-warp mesh loader.
// ObjectParser's static "model"-keyed 3D object loader does NOT use this function directly (see
// findMdlvMeshBlocksAuto in the .cpp, file-local) -- static (non-MDLS) MDLV files use a different,
// confirmed 48-byte vertex stride with real stored normal/tangent/uv fields, not this skinned
// layout.
std::vector<MdlvMeshBlock> findMdlvMeshBlocks (
    const BinaryReader& reader, size_t markerSize, size_t endOffset, size_t meshHeaderSize
);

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
