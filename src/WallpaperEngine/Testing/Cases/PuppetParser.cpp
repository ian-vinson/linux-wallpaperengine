#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Data/Parsers/PuppetParser.h"

using namespace WallpaperEngine::Data::Parsers;

namespace {
/** Writes small puppet files, one triangle on two bones: the root and a child 10 to the right */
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

    File& mesh (const uint32_t flags, const bool ownFlags = true) {
	const size_t position = (flags & 0x10000) ? 4 : 3;
	const size_t skipped = ((flags & 0x2) ? 3 : 0) + ((flags & 0x4) ? 4 : 0);
	const bool skinned = (flags & 0x1800000) != 0;
	const auto stride = static_cast<uint32_t> ((position + skipped + (skinned ? 8 : 0) + 2) * 4);

	this->add<uint32_t> (ownFlags ? flags : 0).add<uint32_t> (stride * 3);
	for (const auto& corner : { glm::vec2 (0, 0), glm::vec2 (10, 0), glm::vec2 (20, 0) }) {
	    this->add (corner);
	    for (size_t index = 2; index < position + skipped; index++) {
		this->add (0.0f);
	    }
	    if (skinned) {
		// the last corner hangs on the child bone
		this->add (glm::uvec4 (corner.x > 15.0f ? 1 : 0, 0, 0, 0)).add (glm::vec4 (1, 0, 0, 0));
	    }
	    this->add (corner / 20.0f);
	}
	return this->add<uint32_t> (6).add<uint16_t> (0).add<uint16_t> (1).add<uint16_t> (2);
    }

    File& skeleton (const std::string& settings = "") {
	this->text ("MDLS0004").add<uint32_t> (0).add<uint32_t> (2);
	this->text ("").add<uint32_t> (0).add<int32_t> (-1).add<uint32_t> (64).add (glm::mat4 (1.0f)).text (settings);
	return this->text ("")
	    .add<uint32_t> (0)
	    .add<int32_t> (0)
	    .add<uint32_t> (64)
	    .add (glm::translate (glm::mat4 (1.0f), glm::vec3 (10, 0, 0)))
	    .text (settings);
    }

    /** The child bone turns by the given angle over the given number of frames */
    File& animation (
	const uint32_t id, const std::string& mode, const float angle, const int frames, const glm::vec3& root = {}
    ) {
	this->add (id).add<uint32_t> (0).text ("Animation").text (mode).add (10.0f);
	this->add<uint32_t> (frames - 1).add<uint32_t> (0).add<uint32_t> (2);
	for (int bone = 0; bone < 2; bone++) {
	    this->add<uint32_t> (0).add<uint32_t> (frames * 36);
	    for (int frame = 0; frame < frames; frame++) {
		const float turn = angle * static_cast<float> (frame) / static_cast<float> (frames - 1);
		this->add (bone == 0 ? root : glm::vec3 (10, 0, 0))
		    .add (glm::vec3 (0, 0, bone * turn))
		    .add (glm::vec3 (1.0f));
	    }
	}
	return *this;
    }
};

bool near (const glm::vec2& a, const glm::vec2& b) { return glm::length (a - b) < 0.001f; }

constexpr float QuarterTurn = 1.57079633f;
}

TEST_CASE ("Puppet vertex layouts follow the flags stored with the mesh") {
    // every combination found in real files
    for (const uint32_t flags : { 0x180000fu, 0x181000eu, 0x1800009u, 0xfu, 0x9u }) {
	const auto model = PuppetModel::parse (File ().text ("MDLV0023").add (flags).mesh (flags).data);
	REQUIRE (model.positions.size () == 3);
	CHECK (near (model.positions[2], { 20, 0 }));
	CHECK (near (model.texcoords[1], { 0.5f, 0 }));
    }
}

TEST_CASE ("The oldest puppets only have flags at the start of the file") {
    const auto model
	= PuppetModel::parse (File ().text ("MDLV0013").add<uint32_t> (0x1800009).mesh (0x1800009, false).data);
    CHECK (near (model.positions[2], { 20, 0 }));
}

TEST_CASE ("Puppets with several meshes are merged into one") {
    const auto model = PuppetModel::parse (
	File ().text ("MDLV0021").add<uint32_t> (0x180000f).mesh (0x180000f).add<uint32_t> (0).mesh (0x180000f).data
    );
    CHECK (model.meshBlocks == 2);
    CHECK (model.indices == std::vector<uint16_t> { 0, 1, 2, 3, 4, 5 });
}

TEST_CASE ("Files without a puppet mesh are rejected") {
    CHECK_THROWS (PuppetModel::parse ({}));
    CHECK_THROWS (PuppetModel::parse (File ().text ("PKGV0001").add<uint32_t> (0).data));
    CHECK_THROWS (PuppetModel::parse (File ().text ("MDLV0023").add<uint32_t> (0x180000f).data));
}

TEST_CASE ("Animations are found behind bone settings and extra curves") {
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ("{\"ik\":1}");
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (2).animation (7, "loop", 0.0f, 3);
    file.add (glm::vec4 (0.25f)).animation (9, "mirror", 0.0f, 3);
    const auto model = PuppetModel::parse (file.data);

    REQUIRE (model.bones.size () == 2);
    REQUIRE (model.animations.size () == 2);
    CHECK (model.findAnimation (9)->mode == PuppetPlayMode::Mirror);
    CHECK (model.findAnimation (8) == nullptr);
}

TEST_CASE ("A cut off animation keeps the mesh and the complete animations") {
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ();
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (2).animation (1, "loop", 0.0f, 3);
    file.animation (2, "loop", 0.0f, 3);
    file.data.resize (file.data.size () - 20);
    const auto model = PuppetModel::parse (file.data);

    CHECK (model.positions.size () == 3);
    CHECK (model.animations.size () == 1);
}

TEST_CASE ("Puppet bones move the vertices attached to them") {
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ();
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (1).animation (1, "single", QuarterTurn, 3);
    const auto model = PuppetModel::parse (file.data);
    const auto* turn = model.findAnimation (1);
    REQUIRE (turn != nullptr);

    CHECK (near (model.pose ({})[2], { 20, 0 }));
    CHECK (near (model.pose ({ { turn, 0.0f } })[2], { 20, 0 }));

    // 10 away from the child bone at (10, 0), turned a quarter
    const auto turned = model.pose ({ { turn, 2.0f } });
    CHECK (near (turned[2], { 10, 10 }));
    CHECK (near (turned[1], { 10, 0 }));

    // half the weight is half the turn, and additive layers go on top
    const glm::vec2 half (10 + 10 * std::cos (QuarterTurn / 2), 10 * std::sin (QuarterTurn / 2));
    CHECK (near (model.pose ({ { turn, 2.0f, 0.5f } })[2], half));
    CHECK (near (model.pose ({ { turn, 1.0f }, { turn, 1.0f, 1.0f, true } })[2], { 10, 10 }));
}

TEST_CASE ("Attachments follow the bone they're on") {
    // 5 further to the right than the child bone
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ();
    file.text ("MDAT0001").add<uint32_t> (0).add<uint16_t> (1).add<uint16_t> (1).text ("Hand");
    file.add (glm::translate (glm::mat4 (1.0f), glm::vec3 (5, 0, 0)));
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (1).animation (1, "loop", QuarterTurn, 11);
    const auto model = PuppetModel::parse (file.data);

    REQUIRE (model.animations.size () == 1);
    CHECK_FALSE (model.attachment ("Foot", {}).has_value ());
    CHECK (near (glm::vec2 ((*model.attachment ("Hand", {}))[3]), { 15, 0 }));

    const auto turned = *model.attachment ("Hand", { { .animation = &model.animations[0], .framePosition = 10 } });
    CHECK (near (glm::vec2 (turned[3]), { 10, 5 }));
    CHECK (near (glm::vec2 (turned[0]), { 0, 1 }));
}

TEST_CASE ("Additive animations count from the pose the puppet was drawn in") {
    // the second one never moves, but it holds the whole puppet somewhere else
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ();
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (2).animation (1, "loop", 0.0f, 3);
    file.add (glm::vec4 (0.0f)).animation (2, "loop", 0.0f, 3, { 30, -20, 0 });
    const auto model = PuppetModel::parse (file.data);
    const auto* still = model.findAnimation (1);
    const auto* aside = model.findAnimation (2);
    REQUIRE (still != nullptr);
    REQUIRE (aside != nullptr);

    CHECK (near (model.pose ({ { still, 0.0f, 1.0f, true }, { aside, 0.0f, 1.0f, true } })[2], { 50, -20 }));
    CHECK (near (model.pose ({ { aside, 0.0f, 1.0f, true }, { still, 0.0f, 1.0f, true } })[2], { 50, -20 }));
    CHECK (near (model.pose ({ { aside, 0.0f, 0.5f, true } })[2], { 35, -10 }));
}

TEST_CASE ("Additive animations put a puppet together only once") {
    // every animation starts in the same pose, but it's not the one of the bones
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ();
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (2).animation (1, "loop", 0.0f, 3, { 30, -20, 0 });
    file.add (glm::vec4 (0.0f)).animation (2, "loop", 0.0f, 3, { 30, -20, 0 });
    const auto model = PuppetModel::parse (file.data);
    const auto* first = model.findAnimation (1);
    const auto* second = model.findAnimation (2);
    REQUIRE (first != nullptr);
    REQUIRE (second != nullptr);

    CHECK (near (model.pose ({ { first, 0.0f, 1.0f, true }, { second, 0.0f, 1.0f, true } })[2], { 50, -20 }));
}

TEST_CASE ("The events of puppet animations are read") {
    File file;
    file.text ("MDLV0023").add<uint32_t> (0x180000f).mesh (0x180000f).skeleton ("{\"ik\":1}");
    file.text ("MDLA0006").add<uint32_t> (0).add<uint32_t> (2).animation (7, "loop", 0.0f, 3).add (glm::vec4 (0.0f));
    file.add<uint32_t> (2)
	.add (0.2f)
	.text ("{\"frame\":2,\"name\":\"end\"}")
	.add (0.1f)
	.text ("{\"frame\":1,\"name\":\"middle\"}");
    file.animation (9, "mirror", 0.0f, 3)
	.add (glm::vec4 (0.25f))
	.text ("MDLE0001")
	.text ("{\"frame\":1,\"name\":\"other\"}");
    const auto model = PuppetModel::parse (file.data);

    REQUIRE (model.animations.size () == 2);
    REQUIRE (model.findAnimation (7)->events.size () == 2);
    CHECK (model.findAnimation (7)->events[0].name == "middle");
    CHECK (model.findAnimation (7)->events[1].frame == 2.0f);
    CHECK (model.findAnimation (9)->events.empty ());
}

TEST_CASE ("Puppet play modes") {
    PuppetAnimation animation { .fps = 10.0f, .tracks = { std::vector<PuppetKeyframe> (5) } };
    const auto at = [&animation] (const float time, const float rate = 1.0f) {
	return std::round (animation.framePosition (time, rate) * 100.0f) / 100.0f;
    };

    CHECK (at (0.5f) == 1.0f);
    CHECK (at (0.1f, -1.0f) == 3.0f);

    animation.mode = PuppetPlayMode::Mirror;
    CHECK (at (0.5f) == 3.0f);
    CHECK (at (0.9f) == 1.0f);

    animation.mode = PuppetPlayMode::Single;
    CHECK (at (0.1f, 2.0f) == 2.0f);
    CHECK (at (9.0f) == 4.0f);
}
