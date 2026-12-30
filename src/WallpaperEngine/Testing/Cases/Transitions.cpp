#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <map>
#include <nlohmann/json.hpp>

#include "WallpaperEngine/Render/Shaders/HlslStage.h"
#include "WallpaperEngine/Render/Transition.h"

using namespace WallpaperEngine::Render;
using Catch::Approx;
using Shaders::HlslStage;

TEST_CASE ("Transitions are read from requests", "[transition]") {
    const auto plain = Transition::Settings::parse ({ { "effect", "fade" } });
    REQUIRE (plain.has_value ());
    REQUIRE (plain->effect == 0);
    REQUIRE (plain->duration.count () == 1500);

    const auto last = Transition::Settings::parse ({ { "effect", "boilover" }, { "duration", 250 } });
    REQUIRE (last.has_value ());
    REQUIRE (last->effect == 26);
    REQUIRE (last->duration.count () == 250);

    REQUIRE_FALSE (Transition::Settings::parse ({ { "effect", "fade" }, { "duration", 0 } }).has_value ());
    REQUIRE_FALSE (Transition::Settings::parse ({ { "effect", "fade" }, { "duration", -5 } }).has_value ());
    REQUIRE (Transition::Settings::parse ({ { "effect", "fade" }, { "duration", 1e30 } })->duration.count () == 10000);
    REQUIRE_THROWS (Transition::Settings::parse ({ { "effect", "nothing like it" } }));
    REQUIRE_THROWS (Transition::Settings::parse ({ { "duration", 100 } }));
    REQUIRE_THROWS (Transition::Settings::parse ("fade"));
}

TEST_CASE ("Pieces of glass cover the screen once", "[transition]") {
    for (const uint32_t seed : { 1u, 2u, 3u, 99u }) {
	const auto vertices = Transition::breakGlass (seed, 16.0f / 9.0f);
	REQUIRE (vertices.size () % 9 == 0);

	float area = 0.0f;
	for (size_t i = 0; i < vertices.size (); i += 3) {
	    const auto& a = vertices[i].position;
	    const auto& b = vertices[i + 1].position;
	    const auto& c = vertices[i + 2].position;

	    REQUIRE (vertices[i].center == vertices[i + 1].center);
	    REQUIRE (std::abs (a.x) <= 1.0001f);
	    REQUIRE (std::abs (a.y) <= 1.0001f);
	    REQUIRE (vertices[i].texCoord.x == Approx (a.x * 0.5f + 0.5f).margin (1e-5));
	    REQUIRE (vertices[i].texCoord.y == Approx (0.5f - a.y * 0.5f).margin (1e-5));

	    if (vertices[i].normal.z == 1.0f && a.z == 0.0f && b.z == 0.0f && c.z == 0.0f) {
		const float size = ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * 0.5f;
		REQUIRE (size >= -1e-6f);
		area += size;
	    }
	}
	REQUIRE (area == Approx (4.0f).epsilon (0.001));
    }
}

TEST_CASE ("Stages written in HLSL find each other in OpenGL", "[transition]") {
    const std::string shared = "cbuffer Values : register(b0) { float g_Progress; float4x4 g_View; }\n"
			       "struct Between { float4 position : SV_POSITION; float2 place : TEXCOORD0; };\n";
    const auto vertex = HlslStage::translate (
	HlslStage::Type_Vertex,
	shared
	    + "Between main (float3 position : POSITION, float2 place : TEXCOORD0) { Between OUT; "
	      "OUT.position = mul (float4 (position, 1.0), g_View); OUT.place = place; return OUT; }",
	"in_", "between_"
    );
    const auto fragment = HlslStage::translate (
	HlslStage::Type_Fragment,
	shared
	    + "Texture2D first : register(t0); Texture2D second : register(t2); SamplerState state : register(s0);\n"
	      "float4 main (Between IN) : SV_TARGET { return lerp (first.Sample (state, IN.place), "
	      "second.Sample (state, IN.place), g_Progress); }",
	"between_", "color_"
    );

    REQUIRE (vertex.glsl.find ("out vec2 between_0;") != std::string::npos);
    REQUIRE (fragment.glsl.find ("in vec2 between_0;") != std::string::npos);
    REQUIRE (fragment.glsl.find ("lwe.g_Progress") != std::string::npos);
    REQUIRE (vertex.glsl.find ("row_major") == std::string::npos);

    std::map<int, std::string> samplers;
    for (const auto& [name, texture] : fragment.samplers) {
	samplers[texture] = name;
    }
    REQUIRE (samplers.size () == 2);
    REQUIRE (samplers.contains (0));
    REQUIRE (samplers.contains (2));

    REQUIRE_THROWS (HlslStage::translate (HlslStage::Type_Fragment, "nonsense", "", ""));
}

TEST_CASE ("Every last stage in HLSL can turn the picture around", "[transition]") {
    const std::string geometry = "struct Between { float4 position : SV_POSITION; };\n"
				 "[maxvertexcount(2)] void main (point Between IN[1], inout LineStream<Between> stream) { "
				 "stream.Append (IN[0]); stream.Append (IN[0]); }";
    const std::string vertex = "float4 main (float3 position : POSITION) : SV_POSITION { return float4 (position, 1.0); }";
    const auto count = [] (const std::string& source) {
	size_t result = 0;
	for (size_t at = source.find ("-gl_Position.y"); at != std::string::npos;
	     at = source.find ("-gl_Position.y", at + 1)) {
	    result++;
	}
	return result;
    };

    CHECK (count (HlslStage::translate (HlslStage::Type_Vertex, vertex, "a", "b", true).glsl) == 1);
    CHECK (count (HlslStage::translate (HlslStage::Type_Vertex, vertex, "a", "b", false).glsl) == 0);
    CHECK (count (HlslStage::translate (HlslStage::Type_Geometry, geometry, "a", "b", true).glsl) == 2);
    CHECK (count (HlslStage::translate (HlslStage::Type_Geometry, geometry, "a", "b", false).glsl) == 0);
}
