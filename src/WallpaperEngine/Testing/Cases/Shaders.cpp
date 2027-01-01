#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/Utils/ReadAll.h"
#include "WallpaperEngine/FileSystem/Adapters/Virtual.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/HlslTranslator.h"
#include "WallpaperEngine/Render/Shaders/PreparedShaders.h"

#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Shaders;

namespace {
const std::string VERTEX = R"(
uniform mat4 g_ModelViewProjectionMatrix;
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
varying vec4 v_TexCoord;
void main() {
	gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);
	v_TexCoord = a_TexCoord.xyxy;
}
)";

/** What's in main of the fragment shader, all of it with one vec4 varying */
std::pair<std::string, std::string> translate (const std::string& body, const std::string& before = "") {
    // glslang has to be started
    (void)GLSLContext::get ();
    return HlslTranslator::translate (
	VERTEX,
	"varying vec4 v_TexCoord;\nuniform sampler2D g_Texture0;\nuniform float u_h;\nuniform vec4 u_v;\n" + before
	    + "\nvoid main() {\n" + body + "\n}\n"
    );
}

bool compiles (const std::string& body, const std::string& before = "") {
    const auto [vertex, fragment] = translate (body, before);
    return !vertex.empty () && !fragment.empty ();
}

std::string clean (const std::string& condition) {
    const std::string result = HlslTranslator::cleanDirectives ("#if " + condition + "\n#endif\n");
    return result.substr (4, result.find ('\n') - 4);
}
} // namespace

TEST_CASE ("Conditions of the preprocessor count as far as they make sense", "[shaders]") {
    CHECK (clean ("X == 3") == "X == 3");
    CHECK (clean ("X == 3;") == "X == 3");
    CHECK (clean ("X = 0") == "X");
    CHECK (clean ("X == 3 garbage") == "X == 3");
    CHECK (clean ("(X == 3") == "(X == 3)");
    CHECK (clean ("X == 3)") == "X == 3");
    CHECK (clean ("X ==") == "0");
    CHECK (clean ("X == 3 &&") == "0");
    CHECK (clean ("1.5 > 1") == "1 > 1");
    CHECK (clean ("g_Texture0Resolution.x < g_Texture0Resolution.y") == "g_Texture0Resolution");
    CHECK (clean ("") == "0");
    // these are fine and stay how they are
    CHECK (clean ("defined(X) && !defined Y") == "defined(X) && !defined Y");
    CHECK (clean ("A >= 1 && (B < 2 || !C)") == "A >= 1 && (B < 2 || !C)");
}

TEST_CASE ("Directives that don't belong together are repaired", "[shaders]") {
    CHECK (HlslTranslator::cleanDirectives ("#if A\n#else B\n#endif C\n") == "#if A\n#else\n#endif\n");
    CHECK (HlslTranslator::cleanDirectives ("a\n#endif\nb\n") == "a\n// #endif without #if\nb\n");
    CHECK (HlslTranslator::cleanDirectives ("#if A\nb\n") == "#if A\nb\n#endif\n");
    // files from Windows, spaces, and names that only begin like one
    CHECK (
	HlslTranslator::cleanDirectives (" # if 1.5 > X\r\n#else Y\r\n #endif\r\n") == " # if 1 > X\n#else\n #endif\n"
    );
    CHECK (HlslTranslator::cleanDirectives ("#iff A\n#endif_ B\n") == "#iff A\n#endif_ B\n");
    std::string kind;
    CHECK (HlslTranslator::findConditional ("#define A\n#elif\n#ifx\n#ifdef B", 0, kind) == 21);
    CHECK (kind == "ifdef");
    CHECK (HlslTranslator::findConditional ("#define A", 0, kind) == std::string::npos);
    // a macro with parameters is known to the compiler
    const std::string macro = "#define M(x) x\n#if M(1)\n#endif\n";
    CHECK (HlslTranslator::cleanDirectives (macro) == macro);
}

TEST_CASE ("Shaders do what HLSL allows", "[shaders]") {
    // the inputs can be changed, also by functions
    CHECK (compiles ("v_TexCoord.x += 1.0; gl_FragColor = v_TexCoord;"));
    CHECK (compiles ("f(v_TexCoord); gl_FragColor = v_TexCoord;", "void f(inout vec4 v) { v.x = 1.0; }"));
    // numbers are conditions, and conditions are numbers
    CHECK (compiles ("gl_FragColor = CAST4(u_h ? 1.0 : 0.0); if (u_h && !u_v.x) discard;"));
    CHECK (compiles ("int i = 1; i *= u_h > 0.1; gl_FragColor = CAST4(i);"));
    // vectors are cut, also to a number for a function
    CHECK (compiles ("vec2 a = u_v; gl_FragColor = vec4(a, step(u_v.xy, 1));"));
    CHECK (compiles ("gl_FragColor = CAST4(f(u_v.xyz));", "float f(float x) { return x; }"));
    // names that are taken in GLSL, and types that aren't there
    CHECK (compiles ("vec4 input = u_v; half3 output = (float3)0.5; gl_FragColor = vec4(output, input.x);"));
    CHECK (compiles ("gl_FragColor = CAST4(k);", "static const float k = 0.5;"));
    // what HLSL doesn't accept either
    CHECK_FALSE (compiles ("gl_FragColor = nothere();"));
    CHECK_FALSE (compiles ("vec4 a = u_v.xy; gl_FragColor = a;"));
}

TEST_CASE ("Whole numbers don't cut the numbers they're multiplied with", "[shaders]") {
    const auto [vertex, fragment] = translate ("int i = 1; out_FragColor = CAST4(i * 0.5);");
    CHECK (fragment.find ("0.5") != std::string::npos);
}

TEST_CASE ("Numbers are widened to the vectors they're used with", "[shaders]") {
    for (const char* call :
	 { "mix(u_h, u_v, u_h)", "max(u_h, u_v)", "pow(u_h, u_v)", "step(u_h, u_v)", "smoothstep(u_h, u_v, u_h)",
	   "clamp(u_h, u_v, 1)", "clamp(u_h, 0, u_v)", "min(0, u_v)" }) {
	const auto [vertex, fragment] = translate ("out_FragColor = " + std::string (call) + ";");
	CAPTURE (call, fragment);
	CHECK_FALSE (fragment.empty ());
	CHECK (fragment.find ("u_v.x") == std::string::npos);
    }
    // the shorter one of two vectors counts
    CHECK (translate ("out_FragColor = vec4(max(u_v, u_v.xy), 0.0, 1.0);").second.find ("u_v.xy") != std::string::npos);
}

TEST_CASE ("The engine finds uniforms, attributes and varyings by their names", "[shaders]") {
    const auto [vertex, fragment] = translate ("out_FragColor = texSample2D(g_Texture0, v_TexCoord.xy) * u_h;");
    CHECK (vertex.find ("uniform mat4 g_ModelViewProjectionMatrix;") != std::string::npos);
    CHECK (vertex.find ("in vec3 a_Position;") != std::string::npos);
    CHECK (vertex.find ("in vec2 a_TexCoord;") != std::string::npos);
    CHECK (vertex.find ("out vec4 v_TexCoord;") != std::string::npos);
    CHECK (fragment.find ("in vec4 v_TexCoord;") != std::string::npos);
    CHECK (fragment.find ("uniform float u_h;") != std::string::npos);
    CHECK (fragment.find ("uniform sampler2D g_Texture0;") != std::string::npos);
}

TEST_CASE ("The vertex shader decides about the varyings", "[shaders]") {
    (void)GLSLContext::get ();
    const std::string smaller
	= "varying vec2 v_TexCoord;\nvoid main() { vec2 a = v_TexCoord; out_FragColor = vec4(a, a); }\n";
    CHECK (HlslTranslator::haveDifferentVaryings (VERTEX, smaller));
    CHECK_FALSE (HlslTranslator::haveDifferentVaryings (VERTEX, "varying vec4 v_TexCoord;\nvoid main() {}\n"));
    CHECK (HlslTranslator::translate (VERTEX, smaller).second.find ("in vec4 v_TexCoord;") != std::string::npos);

    // without a declaration of its own the fragment shader still has it
    const auto undeclared = HlslTranslator::translate (VERTEX, "void main() { out_FragColor = v_TexCoord; }\n");
    CHECK (undeclared.second.find ("in vec4 v_TexCoord;") != std::string::npos);

    // the declaration of a branch that isn't used doesn't count
    CHECK_FALSE (
	HlslTranslator::haveDifferentVaryings (
	    VERTEX, "#if 0\nvarying vec2 v_TexCoord;\n#else\nvarying vec4 v_TexCoord;\n#endif\nvoid main() {}\n"
	)
    );
}

TEST_CASE ("Both stages get one type for a uniform they share", "[shaders]") {
    (void)GLSLContext::get ();
    const auto [vertex, fragment] = HlslTranslator::translate (
	"uniform vec2 u_size;\n" + VERTEX, "uniform float u_size;\nvoid main() { out_FragColor = CAST4(u_size); }\n"
    );
    CHECK (fragment.find ("uniform vec2 u_size;") != std::string::npos);
}

TEST_CASE ("Shaders are prepared once, as long as somebody uses them", "[shaders]") {
    PreparedShaders known;
    int prepared = 0;
    const auto find = [&] (const PreparedShaders::Key& key) {
	return known.find (key, [&] {
	    prepared++;
	    return PreparedShaders::Result { key.vertex + "!", key.fragment + "!" };
	});
    };
    const PreparedShaders::Key key
	= { .file = "a", .vertex = "v", .fragment = "f", .combos = { { "X", 1 } }, .overrideCombos = {} };

    auto first = find (key);
    auto second = find (key);
    CHECK (first == second);
    CHECK (prepared == 1);
    CHECK (*first == PreparedShaders::Result { "v!", "f!" });

    // everything counts
    std::vector<PreparedShaders::Key> others (6, key);
    others[0].file = "b";
    others[1].vertex = "w";
    others[2].fragment = "g";
    others[3].combos["X"] = 2;
    others[4].overrideCombos["X"] = 1;
    others[5].alternative = true;

    for (const auto& other : others) {
	CHECK (find (other) != first);
    }
    CHECK (prepared == 7);

    // nobody holds those
    CHECK (known.size () == 1);
    first.reset ();
    CHECK (find (key) == second);
    second.reset ();
    CHECK (known.size () == 0);
    second = find (key);
    CHECK (prepared == 8);

    // what couldn't be prepared is tried again
    CHECK_THROWS (known.find (others[0], [] () -> PreparedShaders::Result { throw std::runtime_error ("broken"); }));
    CHECK (*find (others[0]) == PreparedShaders::Result { "v!", "f!" });
}

TEST_CASE ("Files of the engine can be read more than once", "[filesystem]") {
    FileSystem::Adapters::VirtualAdapter adapter;
    adapter.add ("file", std::string ("content"));
    for (int i = 0; i < 2; i++) {
	const auto stream = adapter.open ("file");
	CHECK (std::string (std::istreambuf_iterator<char> (*stream), {}) == "content");
	// again from the start, whatever was read before
	stream->clear ();
	CHECK (
	    WallpaperEngine::Data::Utils::readAll<char> (*stream) == std::vector { 'c', 'o', 'n', 't', 'e', 'n', 't' }
	);
    }
}
