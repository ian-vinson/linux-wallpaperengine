#include "PuppetParser.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string_view>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Data::Parsers;

namespace {
/** section names are 8 characters and a terminator, e.g. "MDLV0023" */
constexpr size_t MarkerSize = 9;

/** Bounds checked little endian reads */
class Cursor {
public:
    Cursor (const std::vector<char>& data, const size_t offset) : m_data (data), m_offset (offset) { }

    template <typename T> T next () {
	T value;
	this->copy (&value, sizeof (value));
	return value;
    }

    void copy (void* destination, const size_t bytes) {
	if (bytes > this->m_data.size () || this->m_offset > this->m_data.size () - bytes) {
	    throw std::runtime_error ("puppet data ends too early");
	}
	std::memcpy (destination, this->m_data.data () + this->m_offset, bytes);
	this->m_offset += bytes;
    }

    std::string string () {
	std::string value;
	while (const char character = this->next<char> ()) {
	    value += character;
	}
	return value;
    }

    [[nodiscard]] size_t offset () const { return this->m_offset; }
    void seek (const size_t offset) { this->m_offset = offset; }

private:
    const std::vector<char>& m_data;
    size_t m_offset;
};

size_t findMarker (const std::vector<char>& data, const std::string_view marker, const size_t from) {
    const auto begin = data.begin () + static_cast<std::ptrdiff_t> (std::min (from, data.size ()));
    return std::search (begin, data.end (), marker.begin (), marker.end ()) - data.begin ();
}

/** Where things are inside a vertex. The flags in front of the mesh say which attributes are stored, in this order. */
struct VertexLayout {
    size_t stride = 0;
    size_t bones = 0;
    size_t texcoord = 0;
    bool skinned = false;

    static std::optional<VertexLayout> fromFlags (const uint32_t flags) {
	constexpr uint32_t position3 = 0x1, normal = 0x2, tangent = 0x4, texcoord = 0x8, position4 = 0x10000,
			   skin = 0x1800000;

	if ((flags & ~(position3 | normal | tangent | texcoord | position4 | skin)) != 0 || (flags & texcoord) == 0
	    || ((flags & position3) != 0) == ((flags & position4) != 0)
	    || ((flags & skin) != 0 && (flags & skin) != skin)) {
	    return std::nullopt;
	}

	VertexLayout layout;
	size_t offset = (flags & position4) != 0 ? 16 : 12;
	offset += (flags & normal) != 0 ? 12 : 0;
	offset += (flags & tangent) != 0 ? 16 : 0;
	layout.skinned = (flags & skin) != 0;
	layout.bones = offset;
	// four bone numbers and four weights
	offset += layout.skinned ? 32 : 0;
	layout.texcoord = offset;
	layout.stride = offset + 8;
	return layout;
    }
};

/** Reads the mesh that starts at the given offset into the model, returns its end or nothing if there is none */
std::optional<size_t> readMesh (
    const std::vector<char>& data, const size_t offset, const size_t end, const uint32_t fileFlags, PuppetModel& model
) {
    Cursor cursor (data, offset);
    // the oldest versions only store the flags once, at the start of the file
    const auto ownFlags = cursor.next<uint32_t> ();
    const auto layout = VertexLayout::fromFlags (ownFlags == 0 ? fileFlags : ownFlags);
    const size_t vertexBytes = cursor.next<uint32_t> ();
    const size_t vertices = cursor.offset ();

    if (!layout.has_value () || vertexBytes == 0 || vertexBytes % layout->stride != 0
	|| vertices + vertexBytes + sizeof (uint32_t) > end) {
	return std::nullopt;
    }

    cursor.seek (vertices + vertexBytes);
    const size_t indexBytes = cursor.next<uint32_t> ();

    if (indexBytes == 0 || indexBytes % (sizeof (uint16_t) * 3) != 0 || cursor.offset () + indexBytes > end) {
	return std::nullopt;
    }

    const size_t vertexCount = vertexBytes / layout->stride;
    const size_t firstVertex = model.positions.size ();
    std::vector<uint16_t> indices (indexBytes / sizeof (uint16_t));
    cursor.copy (indices.data (), indexBytes);
    const size_t meshEnd = cursor.offset ();

    // meshes are found by searching, so make sure this is one before taking anything from it
    if (std::ranges::any_of (indices, [vertexCount] (const uint16_t index) { return index >= vertexCount; })
	|| firstVertex + vertexCount > UINT16_MAX + 1u) {
	return std::nullopt;
    }

    std::vector<glm::vec4> weights (vertexCount, glm::vec4 (0.0f));
    std::vector<glm::uvec4> bones (vertexCount, glm::uvec4 (0));

    if (layout->skinned) {
	for (size_t vertex = 0; vertex < vertexCount; vertex++) {
	    cursor.seek (vertices + vertex * layout->stride + layout->bones);
	    bones[vertex] = cursor.next<glm::uvec4> ();
	    weights[vertex] = cursor.next<glm::vec4> ();
	    const float total = weights[vertex].x + weights[vertex].y + weights[vertex].z + weights[vertex].w;

	    if (!(std::abs (total - 1.0f) < 0.01f)) {
		return std::nullopt;
	    }
	}
    }

    for (size_t vertex = 0; vertex < vertexCount; vertex++) {
	cursor.seek (vertices + vertex * layout->stride);
	// the mesh is flat, depth is of no use
	model.positions.push_back (cursor.next<glm::vec2> ());
	cursor.seek (vertices + vertex * layout->stride + layout->texcoord);
	model.texcoords.push_back (cursor.next<glm::vec2> ());
    }

    model.boneIndices.insert (model.boneIndices.end (), bones.begin (), bones.end ());
    model.boneWeights.insert (model.boneWeights.end (), weights.begin (), weights.end ());
    for (const uint16_t index : indices) {
	model.indices.push_back (static_cast<uint16_t> (firstVertex + index));
    }
    model.meshBlocks++;

    return meshEnd;
}

void readSkeleton (Cursor& cursor, PuppetModel& model) {
    cursor.next<uint32_t> (); // offset of the next section
    const auto count = cursor.next<uint32_t> ();
    std::vector<glm::mat4> bindWorld;
    std::vector<PuppetBone> bones;

    for (uint32_t index = 0; index < count; index++) {
	cursor.string (); // name, usually empty
	cursor.next<uint32_t> (); // flags
	const auto parent = cursor.next<int32_t> ();

	if (cursor.next<uint32_t> () != sizeof (float) * 16 || parent < -1 || parent >= static_cast<int32_t> (index)) {
	    throw std::runtime_error ("unexpected bone data");
	}

	glm::mat4 local;
	cursor.copy (glm::value_ptr (local), sizeof (float) * 16);
	cursor.string (); // settings as JSON (IK, physics), empty in old versions

	bindWorld.push_back (parent >= 0 ? bindWorld[parent] * local : local);
	bones.push_back ({ .parent = parent, .inverseBindWorld = glm::inverse (bindWorld.back ()) });
    }

    model.bones = std::move (bones);
}

std::optional<PuppetPlayMode> parsePlayMode (const std::string_view mode) {
    if (mode == "loop") {
	return PuppetPlayMode::Loop;
    }
    if (mode == "mirror") {
	return PuppetPlayMode::Mirror;
    }
    if (mode == "single") {
	return PuppetPlayMode::Single;
    }
    return std::nullopt;
}

/**
 * Newer files store extra curves of varying size between animations, so look for the next header: an id, a zero, a
 * name and a play mode.
 */
size_t findAnimation (const std::vector<char>& data, const size_t from) {
    const std::string_view view (data.data (), data.size ());

    for (size_t offset = from; offset + 12 < data.size (); offset++) {
	uint32_t zero;
	std::memcpy (&zero, data.data () + offset + 4, sizeof (zero));
	if (zero != 0 || data[offset + 8] == 0) {
	    continue;
	}
	const size_t nameEnd = view.substr (offset + 8, 256).find ('\0');
	if (nameEnd == std::string_view::npos) {
	    continue;
	}
	const auto mode = view.substr (offset + 8 + nameEnd + 1, 7);
	const size_t modeEnd = mode.find ('\0');
	if (modeEnd != std::string_view::npos && parsePlayMode (mode.substr (0, modeEnd)).has_value ()) {
	    return offset;
	}
    }

    return data.size ();
}

void readAnimations (const std::vector<char>& data, Cursor& cursor, PuppetModel& model) {
    cursor.next<uint32_t> (); // offset of the next section
    const auto count = cursor.next<uint32_t> ();

    for (uint32_t index = 0; index < count; index++) {
	if (index > 0) {
	    cursor.seek (findAnimation (data, cursor.offset ()));
	}

	PuppetAnimation animation;
	animation.id = cursor.next<uint32_t> ();
	cursor.next<uint32_t> (); // always zero
	animation.name = cursor.string ();
	const auto mode = parsePlayMode (cursor.string ());
	animation.fps = cursor.next<float> ();
	cursor.next<uint32_t> (); // last frame number
	cursor.next<uint32_t> (); // unknown

	if (!mode.has_value () || cursor.next<uint32_t> () != model.bones.size ()) {
	    throw std::runtime_error ("unexpected animation data");
	}
	animation.mode = *mode;
	if (!(animation.fps > 0.0f)) {
	    animation.fps = 30.0f;
	}

	bool usable = true;
	for (size_t bone = 0; bone < model.bones.size (); bone++) {
	    cursor.next<uint32_t> (); // unknown
	    const size_t bytes = cursor.next<uint32_t> ();
	    if (bytes % sizeof (PuppetKeyframe) != 0 || bytes > data.size ()) {
		throw std::runtime_error ("unexpected keyframe data");
	    }
	    auto& track = animation.tracks.emplace_back (bytes / sizeof (PuppetKeyframe));
	    cursor.copy (track.data (), bytes);
	    usable = usable && !track.empty () && track.size () == animation.tracks.front ().size ();
	}

	if (usable) {
	    model.animations.push_back (std::move (animation));
	}
    }
}

PuppetKeyframe mix (const PuppetKeyframe& from, const PuppetKeyframe& to, const float amount) {
    return { .position = glm::mix (from.position, to.position, amount),
	     .rotation = glm::mix (from.rotation, to.rotation, amount),
	     .scale = glm::mix (from.scale, to.scale, amount) };
}

PuppetKeyframe sample (const std::vector<PuppetKeyframe>& track, const float framePosition) {
    const size_t frame = std::min (static_cast<size_t> (std::max (framePosition, 0.0f)), track.size () - 1);
    const size_t next = std::min (frame + 1, track.size () - 1);
    return mix (track[frame], track[next], framePosition - static_cast<float> (frame));
}
}

float PuppetAnimation::framePosition (const float time, const float rate) const {
    const auto last = static_cast<float> (this->tracks.front ().size () - 1);
    const float position = time * this->fps * rate;

    if (last <= 0.0f) {
	return 0.0f;
    }

    if (this->mode == PuppetPlayMode::Loop) {
	const float wrapped = std::fmod (position, last);
	return wrapped < 0.0f ? wrapped + last : wrapped;
    }

    if (this->mode == PuppetPlayMode::Mirror) {
	const float wrapped = std::fmod (std::abs (position), last * 2.0f);
	return wrapped > last ? last * 2.0f - wrapped : wrapped;
    }

    return std::clamp (position, 0.0f, last);
}

PuppetModel PuppetModel::parse (const std::vector<char>& data) {
    static_assert (sizeof (PuppetKeyframe) == sizeof (float) * 9);

    PuppetModel model;
    Cursor cursor (data, 0);

    model.version = cursor.string ();
    if (!model.version.starts_with ("MDLV") || cursor.offset () != MarkerSize) {
	throw std::runtime_error ("not a puppet model");
    }
    const auto fileFlags = cursor.next<uint32_t> ();

    const size_t skeletonOffset = findMarker (data, "MDLS", MarkerSize);

    for (size_t offset = cursor.offset (); offset + sizeof (uint32_t) * 3 < skeletonOffset;) {
	offset = readMesh (data, offset, skeletonOffset, fileFlags, model).value_or (offset + 1);
    }

    if (model.indices.empty ()) {
	throw std::runtime_error ("no usable mesh in " + model.version);
    }

    if (skeletonOffset == data.size ()) {
	return model;
    }

    try {
	cursor.seek (skeletonOffset + MarkerSize);
	readSkeleton (cursor, model);

	const size_t animationOffset = findMarker (data, "MDLA", cursor.offset ());
	if (animationOffset < data.size ()) {
	    cursor.seek (animationOffset + MarkerSize);
	    readAnimations (data, cursor, model);
	}
    } catch (const std::exception& e) {
	sLog.error ("Puppet animation data could not be read completely: ", e.what ());
    }

    return model;
}

const PuppetAnimation* PuppetModel::findAnimation (const uint32_t id) const {
    const auto match = std::ranges::find (this->animations, id, &PuppetAnimation::id);
    return match == this->animations.end () ? nullptr : &*match;
}

std::vector<glm::vec2> PuppetModel::pose (const std::vector<PuppetPlayback>& playing) const {
    if (playing.empty () || this->bones.empty ()) {
	return this->positions;
    }

    // Start at the first frame of the first animation, which normally equals the bind pose. Decomposing the bind
    // matrices instead would turn mirrored bones into half turns.
    std::vector<PuppetKeyframe> frames;
    for (const auto& track : playing.front ().animation->tracks) {
	frames.push_back (track.front ());
    }

    for (const auto& [animation, framePosition, weight, additive] : playing) {
	for (size_t bone = 0; bone < frames.size (); bone++) {
	    const auto target = sample (animation->tracks[bone], framePosition);
	    if (additive) {
		const auto& rest = animation->tracks[bone].front ();
		frames[bone].position += (target.position - rest.position) * weight;
		frames[bone].rotation += (target.rotation - rest.rotation) * weight;
		frames[bone].scale += (target.scale - rest.scale) * weight;
	    } else {
		frames[bone] = mix (frames[bone], target, weight);
	    }
	}
    }

    std::vector<glm::mat4> world (frames.size ());
    std::vector<glm::mat4> skin (frames.size ());
    for (size_t bone = 0; bone < frames.size (); bone++) {
	glm::mat4 local = glm::translate (glm::mat4 (1.0f), frames[bone].position);
	local = glm::rotate (local, frames[bone].rotation.z, glm::vec3 (0.0f, 0.0f, 1.0f));
	local = glm::rotate (local, frames[bone].rotation.y, glm::vec3 (0.0f, 1.0f, 0.0f));
	local = glm::rotate (local, frames[bone].rotation.x, glm::vec3 (1.0f, 0.0f, 0.0f));
	local = glm::scale (local, frames[bone].scale);

	const int parent = this->bones[bone].parent;
	world[bone] = parent >= 0 ? world[parent] * local : local;
	skin[bone] = world[bone] * this->bones[bone].inverseBindWorld;
    }

    std::vector<glm::vec2> result = this->positions;
    for (size_t vertex = 0; vertex < result.size (); vertex++) {
	const glm::vec4 rest (this->positions[vertex], 0.0f, 1.0f);
	glm::vec2 moved (0.0f);
	float total = 0.0f;

	for (int influence = 0; influence < 4; influence++) {
	    const float weight = this->boneWeights[vertex][influence];
	    const uint32_t bone = this->boneIndices[vertex][influence];
	    if (weight > 0.0f && bone < skin.size ()) {
		moved += weight * glm::vec2 (skin[bone] * rest);
		total += weight;
	    }
	}

	if (total > 0.0f) {
	    result[vertex] = moved / total;
	}
    }

    return result;
}
