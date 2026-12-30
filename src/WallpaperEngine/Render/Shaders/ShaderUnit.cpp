#include "ShaderUnit.h"

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Lights.h"
#include "WallpaperEngine/Render/Shadows.h"
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <regex>
#include <set>
#include <sstream>
#include <stack>
#include <string>
#include <utility>
#include <vector>

#include "GLSLContext.h"
#include "HlslTranslator.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"

#include "WallpaperEngine/Data/Builders/VectorBuilder.h"
#include "WallpaperEngine/Data/Parsers/TextureParser.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/FileSystem/Container.h"

#define SHADER_HEADER(filename)                                                                                        \
    "#version 330\n"                                                                                                   \
    "// HLSL allows constants that are calculated from uniforms\n"                                                     \
    "#extension GL_ARB_shading_language_420pack : enable\n"                                                            \
    "// ======================================================\n"                                                      \
    "// Processed shader "                                                                                             \
	+ filename                                                                                                     \
	+ "\n"                                                                                                         \
	  "// ======================================================\n"                                                \
	  "precision highp float;\n"                                                                                   \
	  "#define mul(x, y) ((y) * (x))\n"                                                                            \
	  "#define max(x, y) max (y, x)\n"                                                                             \
	  "#define lerp mix\n"                                                                                         \
	  "#define frac fract\n"                                                                                       \
	  "#define CAST2(x) (vec2(x))\n"                                                                               \
	  "#define CAST3(x) (vec3(x))\n"                                                                               \
	  "#define CAST4(x) (vec4(x))\n"                                                                               \
	  "#define CAST3X3(x) (mat3(x))\n"                                                                             \
	  "#define float2 vec2\n"                                                                                      \
	  "#define float3 vec3\n"                                                                                      \
	  "#define float4 vec4\n"                                                                                      \
	  "#define int2 ivec2\n"                                                                                       \
	  "#define int3 ivec3\n"                                                                                       \
	  "#define int4 ivec4\n"                                                                                       \
	  "#define saturate(x) (clamp(x, 0.0, 1.0))\n"                                                                 \
	  "#define texSample2D texture\n"                                                                              \
	  "#define texSample2DLod textureLod\n"                                                                        \
	  "// glslang takes these for types\n"                                                                         \
	  "#define texture2D texture\n"                                                                                \
	  "#define textureCube texture\n"                                                                              \
	  "#define log10(x) (log2(x) * 0.301029995663981)\n"                                                           \
	  "#define atan2 atan\n"                                                                                       \
	  "#define fmod(x, y) ((x)-(y)*trunc((x)/(y)))\n"                                                              \
	  "#define ddx dFdx\n"                                                                                         \
	  "#define ddy dFdy\n"                                                                                         \
	  "#define GLSL 1\n\n";
#define FRAGMENT_SHADER_DEFINES                                                                                        \
    "out vec4 out_FragColor;\n"                                                                                        \
    "#define varying in\n"
#define VERTEX_SHADER_DEFINES                                                                                          \
    "#define attribute in\n"                                                                                           \
    "#define varying out\n"
#define DEFINE_COMBO(name, value) "#define " + name + " " + std::to_string (value) + "\n";

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Render::Shaders;

namespace {
/**
 * measured: numbers can be written as text, a vector takes as many as there are, the rest and everything else is 0
 */
glm::vec4 readDefault (const JSON& value) {
    glm::vec4 result (0.0f);

    if (value.is_number ()) {
	result.x = value.get<float> ();
    } else if (value.is_string ()) {
	std::string text = value.get<std::string> ();
	std::ranges::replace (text, ',', ' ');
	const char* position = text.c_str ();

	for (int i = 0; i < 4; i++) {
	    char* end = nullptr;
	    const float number = std::strtof (position, &end);
	    if (end == position) {
		break;
	    }
	    result[i] = number;
	    position = end;
	}
    }

    return result;
}
} // namespace

ShaderUnit::ShaderUnit (
    const GLSLContext::UnitType type, std::string file, std::string content, const AssetLocator& assetLocator,
    const ShaderConstantMap& constants, const TextureMap& passTextures, const TextureMap& overrideTextures,
    const ComboMap& combos, const ComboMap& overrideCombos
) :
    m_type (type), m_file (std::move (file)), m_content (std::move (content)), m_combos (combos),
    m_overrideCombos (overrideCombos), m_constants (constants), m_passTextures (passTextures),
    m_overrideTextures (overrideTextures), m_link (nullptr), m_assetLocator (assetLocator) {
    // pre-process the shader so the units are clear
    this->preprocess ();
}

void ShaderUnit::preprocess () {
    this->m_preprocessed = this->m_content;

    this->preprocessIncludes ();
    this->preprocessRequires ();
    this->preprocessVariables ();
    this->m_preprocessed = HlslTranslator::cleanDirectives (this->m_preprocessed);

    // replace gl_FragColor with the equivalent
    const std::string from = "gl_FragColor";
    const std::string to = "out_FragColor";

    size_t start_pos = 0;
    while ((start_pos = this->m_preprocessed.find (from, start_pos)) != std::string::npos) {
	this->m_preprocessed.replace (start_pos, from.length (), to);
	start_pos += to.length (); // Handles case where 'to' is a substring of 'from'
    }
}

void ShaderUnit::preprocessVariables () {
    size_t start = 0, end = 0;
    while ((end = this->m_preprocessed.find ('\n', start)) != std::string::npos) {
	// Extract a line from the string
	std::string line = this->m_preprocessed.substr (start, end - start);
	// commented out lines don't count
	const size_t first = std::min (line.find_first_not_of (" \t"), line.size ());
	const auto json = [&line] (const size_t from) {
	    const size_t start = line.find_first_not_of (" \t", from);
	    return start != std::string::npos && line[start] == '{' ? line.substr (start) : std::string ();
	};
	constexpr std::string_view combo = "// [COMBO]";

	if (line.compare (first, combo.size (), combo) == 0) {
	    if (const std::string settings = json (first + combo.size ()); !settings.empty ()) {
		this->parseComboConfiguration (settings, 0);
	    }
	} else if (const size_t semicolon = line.find (';');
		   line.compare (first, strlen ("uniform "), "uniform ") == 0 && semicolon != std::string::npos) {
	    const size_t comment = line.find_first_not_of (" \t", semicolon + 1);
	    const std::string settings
		= comment != std::string::npos && line.compare (comment, 2, "//") == 0 ? json (comment + 2) : std::string ();
	    // uniforms with comments should never have a value assigned
	    std::istringstream declaration (line.substr (first, semicolon - first));
	    std::string word, type, name;

	    while (declaration >> word) {
		type = std::exchange (name, word);
	    }

	    if (!settings.empty ()) {
		this->parseParameterConfiguration (type, name, settings);
	    }
	}

	// Move to the next line
	start = end + 1;
    }
}

// Includes are hoisted away from their #include line, so replay the conditional branches that enclosed it.
// Each open level keeps its directive lines (#if, #elif, #else) so the hoisted copy lands in the same branch.
static std::vector<std::string> enclosingConditionals (const std::string& source, size_t position) {
    std::vector<std::string> levels;
    size_t lineStart = 0;

    while (lineStart < position) {
	size_t lineEnd = source.find ('\n', lineStart);
	if (lineEnd == std::string::npos || lineEnd > position) {
	    lineEnd = position;
	}

	const size_t first = source.find_first_not_of (" \t", lineStart);
	if (first < lineEnd && source[first] == '#') {
	    const std::string line = source.substr (first, lineEnd - first);

	    if (line.rfind ("#if", 0) == 0) {
		levels.push_back (line + "\n");
	    } else if ((line.rfind ("#elif", 0) == 0 || line.rfind ("#else", 0) == 0) && !levels.empty ()) {
		levels.back () += line + "\n";
	    } else if (line.rfind ("#endif", 0) == 0 && !levels.empty ()) {
		levels.pop_back ();
	    }
	}

	lineStart = lineEnd + 1;
    }

    return levels;
}

void ShaderUnit::preprocessIncludes () {
    size_t start = 0, end = 0;
    std::string includes;

    // Resolve every #include directive's content (handling nested #includes inside it too),
    // removing the directives from the source and accumulating their resolved content in order.
    while ((start = this->m_preprocessed.find ("#include", end)) != std::string::npos) {
	// TODO: CHECK FOR ERRORS HERE, MALFORMED INCLUDES WILL NOT BE PROPERLY HANDLED
	const size_t quoteStart = this->m_preprocessed.find_first_of ('"', start) + 1;
	const size_t quoteEnd = this->m_preprocessed.find_first_of ('"', quoteStart);
	const std::string filename = this->m_preprocessed.substr (quoteStart, quoteEnd - quoteStart);

	// some includes might not be present
	// and that should not be treated as an error mainly because these could come from
	// commented out content
	const std::vector<std::string> conditionals = enclosingConditionals (this->m_preprocessed, start);

	for (const auto& conditional : conditionals) {
	    includes += conditional;
	}

	try {
	    includes += "// begin of include from file ";
	    includes += filename;
	    includes += "\n";
	    includes += this->m_assetLocator.includeShader (filename);
	    includes += "\n// end of included from file ";
	    includes += filename;
	    includes += "\n";
	} catch (AssetLoadException&) {
	    includes += "// tried including file ";
	    includes += filename;
	    includes += " but was not found\n";
	}

	for (size_t i = 0; i < conditionals.size (); i++) {
	    includes += "#endif\n";
	}

	// replace the first two letters with a comment so the filelength doesn't change
	this->m_preprocessed = this->m_preprocessed.replace (start, 2, "//");
	end = start;
    }

    // resolve any #include found inside the accumulated content itself
    end = 0;
    while ((start = includes.find ("#include", end)) != std::string::npos) {
	const size_t lineEnd = includes.find_first_of ('\n', start);
	const size_t quoteStart = includes.find_first_of ('"', start) + 1;
	const size_t quoteEnd = includes.find_first_of ('"', quoteStart);
	const std::string filename = includes.substr (quoteStart, quoteEnd - quoteStart);

	std::string content;

	try {
	    content = "// begin of include from file ";
	    content += filename;
	    content += "\n";
	    content += this->m_assetLocator.includeShader (filename);
	    content += "\n// end of included from file ";
	    content += filename;
	    content += "\n";
	} catch (AssetLoadException&) {
	    content = "// tried including file ";
	    content += filename;
	    content += " but was not found\n";
	}

	includes = includes.replace (start, lineEnd - start, content);
	end = start;
    }

    if (includes.empty ()) {
	return;
    }

    this->m_preprocessed.insert (this->findIncludeInsertionPoint (), includes + '\n');
}

size_t ShaderUnit::findIncludeInsertionPoint () const {
    // Find the opening brace of the first *top-level* (brace-depth 0) function body -- this
    // distinguishes a real function definition from a constructor call like `vec4(x, y, z, w)`
    // showing up inside an already-open function body, which a simple "look for ') {'" text
    // search can't tell apart.
    size_t depth = 0;
    size_t firstFunctionBrace = std::string::npos;
    const size_t length = this->m_preprocessed.size ();

    for (size_t i = 0; i < length; i++) {
	const char c = this->m_preprocessed[i];

	// Braces inside comments (e.g. a `// {"label": ...}` parameter-metadata comment) aren't
	// real structure -- skip past the whole comment so they can't be mistaken for one.
	if (c == '/' && i + 1 < length && this->m_preprocessed[i + 1] == '/') {
	    const size_t lineEnd = this->m_preprocessed.find ('\n', i);
	    i = (lineEnd == std::string::npos) ? length : lineEnd;
	    continue;
	}
	if (c == '/' && i + 1 < length && this->m_preprocessed[i + 1] == '*') {
	    const size_t commentEnd = this->m_preprocessed.find ("*/", i + 2);
	    i = (commentEnd == std::string::npos) ? length : commentEnd + 1;
	    continue;
	}

	if (c == '{') {
	    if (depth == 0) {
		firstFunctionBrace = i;
		break;
	    }
	    depth++;
	} else if (c == '}' && depth > 0) {
	    depth--;
	}
    }

    // No function body found at all (shouldn't happen for a real shader) -- nothing to anchor
    // to, so just put the includes at the very start.
    if (firstFunctionBrace == std::string::npos) {
	return 0;
    }

    // Walk back from that brace to the nearest previous statement/block end (';' or '}'), which
    // lands right before the function's own return type/name/parameter list -- not inside it.
    // This is the anchor: everything the host shader declared up to this point (regardless of
    // whether that's "just before main()", like most shaders, or earlier, like auto_sway.vert's
    // M_PI-using helper functions) is already visible, and the include's own content only ever
    // needs to be visible to code that comes *after* it.
    size_t insertAt = firstFunctionBrace;

    while (insertAt > 0 && this->m_preprocessed[insertAt - 1] != ';' && this->m_preprocessed[insertAt - 1] != '}') {
	insertAt--;
    }

    // That boundary character might have a trailing `// {json}` parameter-metadata comment on
    // the same line (preprocessVariables() expects "uniform ...; // {...}" to stay on one line
    // to pair them up) -- advance to the start of the *next* line so the include never lands
    // between a declaration and its own comment, capped at the function brace in case the
    // declaration and the function happen to share a line.
    const size_t lineEnd = this->m_preprocessed.find ('\n', insertAt);
    if (lineEnd != std::string::npos) {
	insertAt = std::min (lineEnd + 1, firstFunctionBrace);
    }

    // Safety net: if that landed inside a still-open #if/#ifdef/#ifndef block (e.g.
    // genericropeparticle.vert wraps two entire alternate main()s in `#if GS_ENABLED`/`#else`,
    // each needing common_particles.h's declarations), hoist to before the outermost such block
    // instead, so the include is visible to every branch rather than just the one it landed in.
    std::stack<size_t> ifdefStack;
    const std::regex ifdef (R"(#(if|ifdef|ifndef|endif)\b)");
    std::smatch match;
    size_t current = 0;

    while (current < insertAt &&
	   std::regex_search (
	       this->m_preprocessed.cbegin () + static_cast<std::ptrdiff_t> (current),
	       this->m_preprocessed.cbegin () + static_cast<std::ptrdiff_t> (insertAt), match, ifdef
	   )) {
	const size_t matchPos = current + match.position (0);

	if (match[0].str () == "#endif") {
	    if (!ifdefStack.empty ()) {
		ifdefStack.pop ();
	    }
	} else {
	    ifdefStack.push (matchPos);
	}

	current = matchPos + match.length (0);
    }

    if (!ifdefStack.empty ()) {
	// unwind to the outermost still-open conditional and insert right before it
	while (!ifdefStack.empty ()) {
	    insertAt = ifdefStack.top ();
	    ifdefStack.pop ();
	}

	const size_t beforeIfdef = this->m_preprocessed.rfind ('\n', insertAt);
	insertAt = (beforeIfdef != std::string::npos) ? beforeIfdef + 1 : 0;
    }

    return insertAt;
}

void ShaderUnit::preprocessRequires () {
    size_t start = 0, end = 0;

    while ((start = this->m_preprocessed.find ("#require", end)) != std::string::npos) {
	const size_t lineEnd = this->m_preprocessed.find_first_of ('\n', start);

	const size_t nameStart = start + std::string ("#require ").length ();

	if (nameStart >= lineEnd) {
	    sLog.error ("Malformed #require directive (no module name) in shader ", this->m_file);
	    end = lineEnd;
	    continue;
	}

	std::string moduleName = this->m_preprocessed.substr (nameStart, lineEnd - nameStart);

	while (!moduleName.empty () && (moduleName.back () == ' ' || moduleName.back () == '\r')) {
	    moduleName.pop_back ();
	}

	if (moduleName.empty ()) {
	    sLog.error ("Malformed #require directive (empty module name) in shader ", this->m_file);
	    end = lineEnd;
	    continue;
	}

	sLog.out ("Resolving require module: ", moduleName, " in shader ", this->m_file);

	std::string moduleCode = this->resolveRequireModule (moduleName);

	// comment out the #require directive
	this->m_preprocessed = this->m_preprocessed.replace (start, 2, "//");

	if (!moduleCode.empty ()) {
	    // insert the generated code directly into m_preprocessed at the #require location
	    // (m_includes was already consumed by preprocessIncludes, so appending there would be lost)
	    this->m_preprocessed.insert (start, moduleCode);
	    end = start + moduleCode.length ();
	} else {
	    end = lineEnd;
	}
    }
}

std::string ShaderUnit::resolveRequireModule (const std::string& moduleName) const {
    if (moduleName == "LightingV1") {
	return this->generateLightingV1 ();
    }

    sLog.error ("Unknown #require module: ", moduleName, " in shader ", this->m_file);
    return "";
}

std::string ShaderUnit::generateLightingV1 () const {
    // The shader brings the formula for one light itself, with common_pbr_2.h. What it gets there for every kind of light
    // was measured with a formula of our own in its place, see docs/origin. The data comes from Lights::add
    const auto type = [] (const LightType type) { return std::to_string (static_cast<int> (type)) + ".0"; };

    return "// begin of generated module LightingV1\n"
	   "uniform int g_LightsV1Count;\n"
	   "uniform vec4 g_LightsV1["
	+ std::to_string (Lights::Max * Lights::VectorsPerLight)
	+ "];\n"
	  "uniform sampler2DArrayShadow g_Shadows;\n"
	  "uniform mat4 g_ShadowProjections["
	+ std::to_string (Lights::MaxShadows * Lights::Cascades)
	+ "];\n"
	  "float ShadowLight_V1(vec3 worldPos, int index)\n"
	  "{\n"
	  "    const int cascades = "
	+ std::to_string (Lights::Cascades)
	+ ";\n"
	  "    const float texel = 1.0 / "
	+ std::to_string (Shadows::Size)
	+ ".0;\n"
	  "    for (int i = 0; i < cascades; i++) {\n"
	  "        int layer = index * cascades + i;\n"
	  "        vec3 place = (g_ShadowProjections[layer] * vec4(worldPos, 1.0)).xyz;\n"
	  "        float edge = max(abs(place.x), abs(place.y));\n"
	  "        if (edge >= 0.99 || place.z <= 0.01) {\n"
	  "            continue;\n"
	  "        }\n"
	  "        vec2 middle = place.xy * 0.5 + 0.5;\n"
	  "        float light = 0.0;\n"
	  "        for (int x = -1; x <= 1; x++) {\n"
	  "            for (int y = -1; y <= 1; y++) {\n"
	  "                float distance = (x == 0 || y == 0) ? 1.02323 : 0.81616;\n"
	  "                vec2 offset = vec2(float(x), float(y)) * distance * texel;\n"
	  "                light += texture(g_Shadows, vec4(middle + offset, float(layer), place.z));\n"
	  "            }\n"
	  "        }\n"
	  "        light /= 9.0;\n"
	  "        return i == cascades - 1 ? mix(light, 1.0, smoothstep(0.89, 0.99, edge)) : light;\n"
	  "    }\n"
	  "    return 1.0;\n"
	  "}\n"
	  "vec3 PerformLighting_V1(vec3 worldPos, vec3 albedo, vec3 normal, vec3 viewDir,\n"
	  "    vec3 specularTint, vec3 baseReflectance, float roughness, float metallic)\n"
	  "{\n"
	  "    vec3 result = CAST3(0.0);\n"
	  "    for (int i = 0; i < g_LightsV1Count; i++) {\n"
	  "        vec4 origin = g_LightsV1[i * 4];\n"
	  "        vec4 color = g_LightsV1[i * 4 + 1];\n"
	  "        vec4 direction = g_LightsV1[i * 4 + 2];\n"
	  "        vec4 shape = g_LightsV1[i * 4 + 3];\n"
	  "        if (origin.w == "
	+ type (LightType::Directional)
	+ ") {\n"
	  "            float light = shape.x > 0.0 ? ShadowLight_V1(worldPos, int(shape.x) - 1) : 1.0;\n"
	  "            result += ComputePBRLightShadowInfinite(normal, -direction.xyz, viewDir, albedo, color.rgb,\n"
	  "                specularTint, baseReflectance, roughness, metallic, light);\n"
	  "            continue;\n"
	  "        }\n"
	  "        vec3 delta = origin.xyz - worldPos;\n"
	  "        if (origin.w == "
	+ type (LightType::Tube)
	+ ") {\n"
	  "            delta = PointSegmentDelta(worldPos, origin.xyz, shape.xyz);\n"
	  "        }\n"
	  "        if (length(delta) >= color.w) {\n"
	  "            continue;\n"
	  "        }\n"
	  "        if (origin.w == "
	+ type (LightType::Spot)
	+ ") {\n"
	  "            color.rgb *= smoothstep(shape.y, shape.x, dot(normalize(-delta), normalize(direction.xyz)));\n"
	  "        }\n"
	  "        result += ComputePBRLightShadow(normal, delta, viewDir, albedo, color.rgb, color.w, direction.w,\n"
	  "            specularTint, baseReflectance, roughness, metallic, 1.0);\n"
	  "    }\n"
	  "    return result;\n"
	  "}\n"
	  "// end of generated module LightingV1\n";
}

std::string ShaderUnit::applyLinkedVaryingCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Vertex || this->m_link == nullptr) {
	return source;
    }

    std::regex fragmentVec4Varying (R"(\bvarying\s+vec4\s+([A-Za-z_][A-Za-z0-9_]*)\s*;)");
    std::smatch varyingMatch;
    std::string linked = this->m_link->m_preprocessed;
    size_t linkedOffset = 0;

    while (std::regex_search (linked.cbegin () + linkedOffset, linked.cend (), varyingMatch, fragmentVec4Varying)) {
	const std::string name = varyingMatch[1].str ();
	linkedOffset += varyingMatch.position () + varyingMatch.length ();

	const std::regex vertexVec2Decl ("\\bvarying\\s+vec2\\s+" + name + "\\s*;");
	const std::regex vertexVec4Decl ("\\bvarying\\s+vec4\\s+" + name + "\\s*;");
	const bool vertexHasVec2 = std::regex_search (source, vertexVec2Decl);
	const bool vertexHasVec4 = std::regex_search (source, vertexVec4Decl);

	// Skip entirely if this varying isn't declared in the vertex shader at all.
	if (!vertexHasVec2 && !vertexHasVec4) {
	    continue;
	}

	// If the vertex shader already declares this varying as vec4 (even inside a combo
	// branch), the shader handles its own type variants — leave it untouched. The
	// second pass below handles any vec4→vec2 read contexts independently.
	if (vertexHasVec4) {
	    continue;
	}

	if (vertexHasVec2) {
	    // Upgrade vec2 declaration to vec4 and wrap bare assignments.
	    source = std::regex_replace (source, vertexVec2Decl, "varying vec4 " + name + ";");

	    const std::regex assignment ("(^|\\n)([ \\t]*)" + name + "\\s*=\\s*([^;\\n]+);");
	    std::smatch assignmentMatch;
	    size_t offset = 0;
	    while (std::regex_search (source.cbegin () + offset, source.cend (), assignmentMatch, assignment)) {
		const std::string prefix = assignmentMatch[1].str ();
		const std::string indent = assignmentMatch[2].str ();
		const std::string expression = assignmentMatch[3].str ();
		const std::string replacement = prefix + indent + name + " = vec4(" + expression + ", 0.0, 1.0);";
		const size_t position = offset + assignmentMatch.position ();
		source.replace (position, assignmentMatch.length (), replacement);
		offset = position + replacement.length ();
	    }
	}

	// After upgrading the declaration and wrapping assignments, any remaining
	// unswizzled read of `name` in an arithmetic expression is now a vec4
	// where the surrounding code expects a vec2. Add .xy to each such read.
	//
	// A "read context" occurrence is: \bname\b NOT followed by [.([=]
	// (which would indicate a swizzle, index, call, or assignment LHS)
	// and NOT immediately preceded by a GLSL type keyword (declaration).
	static const auto isWordChar = [] (char c) {
	    return std::isalnum (static_cast<unsigned char> (c)) || c == '_';
	};
	static const auto isGlslType = [] (const std::string& w) {
	    static const std::set<std::string> types = {
		"vec2", "vec3", "vec4", "float", "int", "uint", "bool",
		"mat2", "mat3", "mat4", "mat4x3", "mat3x3",
		"sampler2D", "uvec4", "ivec2", "ivec3", "ivec4",
		"varying", "uniform", "attribute", "in", "out",
	    };
	    return types.count (w) > 0;
	};

	size_t pos = 0;
	while ((pos = source.find (name, pos)) != std::string::npos) {
	    const size_t afterName = pos + name.size ();

	    // Must be a word boundary on both sides
	    if ((pos > 0 && isWordChar (source[pos - 1])) ||
		(afterName < source.size () && isWordChar (source[afterName]))) {
		pos = afterName;
		continue;
	    }

	    // Skip if followed by swizzle '.', index '[', call '(', or assignment '='
	    size_t j = afterName;
	    while (j < source.size () && source[j] == ' ') j++;
	    const char nextChar = j < source.size () ? source[j] : '\0';
	    if (nextChar == '.' || nextChar == '[' || nextChar == '(' || nextChar == '=') {
		pos = afterName;
		continue;
	    }

	    // Skip if immediately preceded by a GLSL type keyword (it's a declaration)
	    size_t k = pos;
	    while (k > 0 && source[k - 1] == ' ') k--;
	    if (k > 0 && isWordChar (source[k - 1])) {
		size_t wordEnd = k;
		while (k > 0 && isWordChar (source[k - 1])) k--;
		if (isGlslType (source.substr (k, wordEnd - k))) {
		    pos = afterName;
		    continue;
		}
	    }

	    source.insert (afterName, ".xy");
	    pos = afterName + 3;
	}
    }

    // SECOND PASS: fix unswizzled reads of vec4 identifiers in vec2 assignment contexts.
    // Covers: (1) varyings already declared as vec4 in the vertex shader,
    //         (2) local vec4 variables (e.g. from mat4 multiply results).
    // WE's own GLSL compiler permits implicit vec4→vec2 truncation; standard glslang
    // does not — so we must insert explicit .xy swizzles.
    {
	static const std::regex anyVec4Re (R"(\bvec4\s+([A-Za-z_][A-Za-z0-9_]*)\b)");
	// the source changes below
	const std::string original = source;
	std::sregex_iterator it (original.cbegin (), original.cend (), anyVec4Re);
	std::sregex_iterator end;
	std::set<std::string> processed;
	for (; it != end; ++it) {
	    const std::string vname = (*it)[1].str ();
	    if (!processed.insert (vname).second) continue;
	    // Find lines of the form "vec2 var = ... vname ..." where vname has no swizzle.
	    // Lazy [^\n]*? so we find the first unswizzled occurrence after the '='.
	    const std::regex vec2Line ("(vec2\\s+\\w+\\s*=[^\\n]*?)\\b(" + vname + ")\\b(?![.\\[\\(])");
	    const std::string patched = std::regex_replace (source, vec2Line, "$1$2.xy");
	    if (patched != source) {
		source = patched;
	    }
	}
    }

    return source;
}

std::string ShaderUnit::applyFragmentTexCoordCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Fragment) {
	return source;
    }

    const std::regex texCoordBeforeCast2 (R"(\bv_TexCoord\b(\s*[-+*/]\s*CAST2\s*\())");
    const std::regex cast2BeforeTexCoord (R"((CAST2\s*\([^)]+\)\s*[-+*/]\s*)\bv_TexCoord\b)");

    const std::regex wideTexCoordDecl (R"(\bvarying\s+vec[34]\s+v_TexCoord\s*;)");
    if (!std::regex_search (source, wideTexCoordDecl)
	|| (!std::regex_search (source, texCoordBeforeCast2) && !std::regex_search (source, cast2BeforeTexCoord))) {
	return source;
    }

    const std::string original = source;
    source = std::regex_replace (source, texCoordBeforeCast2, "v_TexCoord.xy$1");
    source = std::regex_replace (source, cast2BeforeTexCoord, "$1v_TexCoord.xy");

    if (source != original) {
	sLog.out ("Applied fragment TexCoord vec2 compatibility in ", this->m_file);
    }

    return source;
}

std::string ShaderUnit::applyFragmentWritableVaryings (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Fragment) {
        return source;
    }

    // Only apply when the fragment shader actually WRITES to v_TexCoord
    // (matches v_TexCoord = and v_TexCoord.xy = etc., but not ==).
    // Shaders that only read v_TexCoord don't need the writable local alias.
    static const std::regex writePattern (R"(\bv_TexCoord(?:\.[xyzwrgba]+)?\s*=[^=])");
    if (!std::regex_search (source, writePattern)) {
        return source;
    }

    // Build an uppercase combo map so we can evaluate #if/#ifdef/#ifndef guards the
    // same way the GLSL compiler does (combos are emitted as uppercase #defines).
    std::map<std::string, int> upperCombos;
    const auto insertUpper = [&] (const ComboMap& map) {
        for (const auto& [k, v] : map) {
            std::string up;
            std::ranges::transform (k, std::back_inserter (up), ::toupper);
            upperCombos.emplace (up, v);
        }
    };
    insertUpper (this->m_combos);
    insertUpper (this->m_overrideCombos);
    insertUpper (this->m_discoveredCombos);

    // Walk the source line-by-line tracking #if/#else/#endif to find the
    // varying <type> v_TexCoord declaration in the ACTIVE combo branch.
    static const std::regex ifRe     (R"(^\s*#if\s+(\w+))");
    static const std::regex ifdefRe  (R"(^\s*#ifdef\s+(\w+))");
    static const std::regex ifndefRe (R"(^\s*#ifndef\s+(\w+))");
    static const std::regex elseRe   (R"(^\s*#else\b)");
    static const std::regex endifRe  (R"(^\s*#endif\b)");
    static const std::regex varyDecl (R"(\bvarying\s+(\S+)\s+v_TexCoord\s*;)");

    std::vector<bool> activeStack = {true};
    std::string foundType;
    size_t pos = 0;

    while (pos < source.size () && foundType.empty ()) {
        const size_t lineEnd = source.find ('\n', pos);
        const size_t end     = (lineEnd == std::string::npos) ? source.size () : lineEnd;
        const std::string line = source.substr (pos, end - pos);
        std::smatch m;

        if (std::regex_search (line, m, ifRe)) {
            std::string up;
            std::ranges::transform (m[1].str (), std::back_inserter (up), ::toupper);
            const int val = upperCombos.count (up) ? upperCombos.at (up) : 0;
            activeStack.push_back (activeStack.back () && (val != 0));
        } else if (std::regex_search (line, m, ifdefRe)) {
            std::string up;
            std::ranges::transform (m[1].str (), std::back_inserter (up), ::toupper);
            activeStack.push_back (activeStack.back () && (upperCombos.count (up) > 0));
        } else if (std::regex_search (line, m, ifndefRe)) {
            std::string up;
            std::ranges::transform (m[1].str (), std::back_inserter (up), ::toupper);
            activeStack.push_back (activeStack.back () && (upperCombos.count (up) == 0));
        } else if (std::regex_search (line, elseRe)) {
            if (activeStack.size () >= 2) {
                const bool parentActive = activeStack[activeStack.size () - 2];
                activeStack.back () = parentActive && !activeStack.back ();
            }
        } else if (std::regex_search (line, endifRe)) {
            if (activeStack.size () > 1) {
                activeStack.pop_back ();
            }
        } else if (activeStack.back () && std::regex_search (line, m, varyDecl)) {
            foundType = m[1].str ();
        }

        pos = (lineEnd == std::string::npos) ? source.size () : lineEnd + 1;
    }

    if (foundType.empty ()) {
        return source;
    }

    // Inject a local writable alias at the top of main().
    // GLSL scoping: the RHS v_TexCoord resolves to the outer-scope (read-only) input
    // before the local variable enters scope — the local copy is then freely writable.
    const size_t mainPos = source.find ("void main");
    if (mainPos == std::string::npos) {
        return source;
    }
    const size_t bracePos = source.find ('{', mainPos);
    if (bracePos == std::string::npos) {
        return source;
    }

    source.insert (bracePos + 1, "\n    " + foundType + " v_TexCoord = v_TexCoord;");
    return source;
}

void ShaderUnit::parseComboConfiguration (const std::string& content, const int defaultValue) {
    // TODO: SUPPORT REQUIRES SO WE PROPERLY FOLLOW THE REQUIRED CHAIN
    JSON data;
    try {
	data = Data::JSON::parseLenient (content);
    } catch (const std::exception& e) {
	sLog.error ("Cannot parse combo metadata in shader ", this->m_file, ": ", e.what ());
	return;
    }
    const auto combo = data.require<std::string> ("combo", "cannot parse combo information");
    // ignore type as it seems to be used only on the editor
    // const auto type = data.find ("type");
    const auto defvalue = data.find ("default");

    // check the combos
    const auto entry = this->m_combos.find (combo);
    const auto entryOverride = this->m_overrideCombos.find (combo);

    // add the combo to the found list
    this->m_usedCombos.emplace (combo, true);

    // if the combo was not found in the predefined values this means that the default value in the JSON data can be
    // used so only define the ones that are not already defined
    if (entry == this->m_combos.end () && entryOverride == this->m_overrideCombos.end ()) {
	// if no combo is defined just load the default settings
	if (defvalue == data.end ()) {
	    // TODO: PROPERLY SUPPORT EMPTY COMBOS
	    this->m_discoveredCombos.emplace (combo, defaultValue);
	} else if (defvalue->is_number_float ()) {
	    sLog.exception ("float combos are not supported in shader ", this->m_file, ". ", combo);
	} else if (defvalue->is_number_integer ()) {
	    this->m_discoveredCombos.emplace (combo, defvalue->get<int> ());
	} else if (defvalue->is_string ()) {
	    sLog.exception ("string combos are not supported in shader ", this->m_file, ". ", combo);
	} else {
	    sLog.exception ("cannot parse combo information ", combo, ". unknown type for ", defvalue->dump ());
	}
    }
}

void ShaderUnit::parseTextureCombos (const JSON& data, const size_t index) {
    const auto format = data.find ("formatcombo");
    const bool needsFormat = format != data.end () && format->is_boolean () && format->get<bool> ();
    const auto components = data.find ("components");
    const bool hasComponents = components != data.end () && components->is_array ();

    if (!needsFormat && !hasComponents) {
	return;
    }

    std::string texture;
    if (const auto it = this->m_overrideTextures.find (static_cast<int> (index)); it != this->m_overrideTextures.end ()) {
	texture = it->second;
    } else if (const auto used = this->m_passTextures.find (static_cast<int> (index)); used != this->m_passTextures.end ()) {
	texture = used->second;
    } else if (const auto original = this->m_defaultTextures.find (static_cast<int> (index)); original != this->m_defaultTextures.end ()) {
	texture = original->second;
    }

    // framebuffers have the usual format
    if (texture.empty () || texture.starts_with ("_rt_") || texture.starts_with ("_alias_")) {
	return;
    }

    try {
	const auto header = Data::Parsers::TextureParser::parseHeader (Data::Utils::BinaryReader (this->m_assetLocator.texture (texture)));

	if (needsFormat) {
	    this->m_discoveredCombos.emplace ("TEX" + std::to_string (index) + "FORMAT", static_cast<int> (header.format));
	}
	if (!hasComponents) {
	    return;
	}
	for (size_t part = 0; part < components->size (); part++) {
	    const auto combo = (*components)[part].find ("combo");
	    if (combo != (*components)[part].end () && combo->is_string () && (header.components >> part) & 1) {
		this->m_discoveredCombos.emplace (combo->get<std::string> (), 1);
	    }
	}
    } catch (const std::exception&) {
	// not a texture of the editor, or missing. Loading it for the pass says so
    }
}

void ShaderUnit::parseParameterConfiguration (
    const std::string& type, const std::string& name, const std::string& content
) {
    JSON data;
    try {
	data = Data::JSON::parseLenient (content);
    } catch (const std::exception& e) {
	sLog.error ("Cannot parse parameter metadata for ", name, " in shader ", this->m_file, ": ", e.what ());
	return;
    }
    const auto material = data.optional ("material");
    const auto defvalue = data.optional ("default");
    // auto range = data.find ("range");
    const auto combo = data.find ("combo");

    std::unique_ptr<Variables::ShaderVariable> parameter;
    const glm::vec4 numbers = defvalue.has_value () ? readDefault (*defvalue) : glm::vec4 (0.0f);

    if (type == "vec4") {
	parameter = std::make_unique<Variables::ShaderVariableVector4> (numbers);
    } else if (type == "vec3") {
	parameter = std::make_unique<Variables::ShaderVariableVector3> (glm::vec3 (numbers));
    } else if (type == "vec2") {
	parameter = std::make_unique<Variables::ShaderVariableVector2> (glm::vec2 (numbers));
    } else if (type == "float") {
	parameter = std::make_unique<Variables::ShaderVariableFloat> (numbers.x);
    } else if (type == "int") {
	parameter = std::make_unique<Variables::ShaderVariableInteger> (static_cast<int> (numbers.x));
    } else if (type == "sampler2D" || type == "sampler2DComparison") {
	// samplers can have special requirements, check what sampler we're working with and create definitions
	// if needed
	const auto textureName = data.find ("default");
	// TODO: CREATE TEXTURE WITH THE GIVEN COLOR
	// extract the texture number from the name
	const char value = name.at (std::string ("g_Texture").length ());
	const auto requireany = data.find ("requireany");
	const auto require = data.find ("require");
	// now convert it to integer
	// TODO: BETTER CONVERSION HERE
	size_t index = value - '0';
	// TODO: SUPPORT USER TEXTURES!!

	if (combo != data.end ()) {
	    // TODO: CLEANUP HOW THIS IS DETERMINED FIRST
	    // if the texture exists (and is not null), add to the combo
	    const auto textureSlotUsed
		= this->m_passTextures.contains (index) || this->m_overrideTextures.contains (index);
	    bool isRequired = false;
	    int comboValue = 1;

	    if (textureSlotUsed) {
		// nothing extra to do, the texture exists, the combo must be set
		// these tend to not have default value
		isRequired = true;
	    } else if (require != data.end ()) {
		// this is required based on certain conditions
		if (requireany != data.end () && requireany->get<bool> ()) {
		    // any of the values set are valid, check for them
		    for (const auto& item : require->items ()) {
			const std::string& macro = item.key ();
			const auto it = this->m_combos.find (macro);

			// if any of the values matched, this option is required
			if (it == this->m_combos.end () || this->m_overrideCombos.contains (macro)
			    || it->second != item.value ()) {
			    isRequired = true;
			    break;
			}
		    }
		} else {
		    isRequired = true;

		    // all values must match for it to be required
		    for (const auto& item : require->items ()) {
			const std::string& macro = item.key ();
			const auto it = this->m_combos.find (macro);

			// these can not exist and that'd be fine, we just care about the values
			if ((it != this->m_combos.end () || this->m_overrideCombos.contains (macro))
			    && it->second == item.value ()) {
			    isRequired = false;
			    break;
			}
		    }
		}
	    }

	    if (isRequired && !textureSlotUsed) {
		if (!defvalue.has_value ()) {
		    isRequired = false;
		} else {
		    // is the combo registered already?
		    // if not, add it with the default value
		    // there's already a combo providing this value, so it doesn't need to be added
		    if (this->m_combos.contains (*combo) || this->m_overrideCombos.contains (*combo)) {
			isRequired = false;
			// otherwise a default value must be used
		    } else if (defvalue->is_string ()) {
			comboValue = std::stoi (defvalue->get<std::string> ().c_str ());
		    } else if (defvalue->is_number ()) {
			comboValue = *defvalue;
		    } else {
			sLog.exception (
			    "Cannot determine default value for combo ", combo->get<std::string> (),
			    " because it's not specified by the shader and is not given a default value: ", this->m_file
			);
		    }
		}
	    }

	    if (isRequired) {
		// add the new combo to the list
		this->m_discoveredCombos.emplace (*combo, comboValue);
		// textures linked to combos need to be tracked too
		this->m_usedCombos.emplace (*combo, true);
	    }
	}

	if (textureName != data.end ()) {
	    this->m_defaultTextures.emplace (index, *textureName);
	}
	this->parseTextureCombos (data, index);

	// samplers are not saved, we can ignore them for now
	return;
    } else {
	sLog.error ("Unknown parameter type: ", type, " for ", name, " in shader ", this->m_file);
	return;
    }

    if (material.has_value () && parameter != nullptr) {
	parameter->setIdentifierName (*material);
	parameter->setName (name);

	this->m_parameters.push_back (std::move (parameter));
    }
}

std::string ShaderUnit::applyFloatTernaryCompatibility (std::string source) const {
    // HLSL allows float/int as ternary conditions; GLSL 330 requires bool.
    // Match a bare identifier (no operators before it) used as a ternary condition in:
    //   assignment:    = ident ?
    //   return:        return ident ?
    //   argument:      ( ident ?
    //   comma-sep:     , ident ?
    // and wrap it with bool() so GLSL accepts it.  bool(bool_val) is a no-op, so
    // wrapping an already-bool identifier is harmless.
    static const std::regex floatTernaryRe (
        R"(((?:=\s*|return\s+|,\s*|\(\s*))([A-Za-z_][A-Za-z0-9_]*)\s*\?)"
    );
    const std::string patched = std::regex_replace (source, floatTernaryRe, "$1bool($2) ?");
    if (patched != source) {
        sLog.out ("Applied float-ternary bool() cast in ", this->m_file);
    }
    return patched;
}

std::string ShaderUnit::applyTextureResolutionSwizzleCompatibility (std::string source) const {
    // g_Texture<N>Resolution is always declared vec4 (xy = texture size, zw = real size -- see
    // CTexture::setupResolution()). Some workshop effects divide/multiply/add/subtract it
    // directly against a CAST2()/vec2() operand, relying on HLSL's implicit vec4->vec2
    // truncation. Only fire when the other operand is unambiguously a vec2 constructor --
    // this must not touch legitimate whole-vec4 arithmetic (e.g. combining two resolutions).
    static const std::regex vec2ThenRes (
        R"((CAST2\s*\([^()]*\)|vec2\s*\([^()]*\))(\s*[*/+-]\s*)(g_Texture\d+Resolution)\b(?!\.))"
    );
    static const std::regex resThenVec2 (
        R"((g_Texture\d+Resolution)\b(?!\.)(\s*[*/+-]\s*)(CAST2\s*\([^()]*\)|vec2\s*\([^()]*\)))"
    );
    std::string patched = std::regex_replace (source, vec2ThenRes, "$1$2$3.xy");
    patched = std::regex_replace (patched, resThenVec2, "$1.xy$2$3");
    if (patched != source) {
        sLog.out ("Applied g_TextureResolution vec4/vec2 swizzle compatibility in ", this->m_file);
    }
    return patched;
}

const ComboMap& ShaderUnit::getCombos () const { return this->m_combos; }

const ComboMap& ShaderUnit::getDiscoveredCombos () const { return this->m_discoveredCombos; }

void ShaderUnit::linkToUnit (const ShaderUnit* unit) { this->m_link = unit; }

void ShaderUnit::separateParameters (const ShaderUnit& fragment) {
    for (const auto& own : this->m_parameters) {
	for (const auto& other : fragment.m_parameters) {
	    const bool sameSetting = own->getIdentifierName () == other->getIdentifierName ();

	    // measured: there's one value for both, the default of the fragment shader
	    if (sameSetting && own->getType () == other->getType ()) {
		own->update (*other, Data::Model::DynamicValue::UpdateSource::Initialization);
	    }

	    if (own->getName () == other->getName () && (!sameSetting || own->getType () != other->getType ())) {
		const std::string name = own->getName () + "_vertex";
		this->m_preprocessed
		    = std::regex_replace (this->m_preprocessed, std::regex ("\\b" + own->getName () + "\\b"), name);
		own->setName (name);
	    }
	}
    }
}

const ShaderUnit* ShaderUnit::getLinkedUnit () const { return this->m_link; }

std::string ShaderUnit::defineCombos () const {
    std::string result;
    std::set<std::string> added;

    const auto add = [&] (const ComboMap& combos) {
	for (const auto& [name, value] : combos) {
	    std::string uppercase;
	    std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	    // some shaders use the name as it's written in the combo
	    for (const auto& cur : { uppercase, name }) {
		if (added.insert (cur).second) {
		    result += DEFINE_COMBO (cur, value);
		}
	    }
	}
    };

    add (this->m_overrideCombos);
    add (this->m_combos);
    add (this->m_discoveredCombos);

    if (this->m_link != nullptr) {
	add (this->m_link->getCombos ());
	add (this->m_link->getDiscoveredCombos ());
    }

    // materials choose whether they are in the fog, if the scene has any
    for (const std::string fog : { "FOG_DIST", "FOG_HEIGHT" }) {
	if (added.contains ("SCENE_" + fog)) {
	    result += "#if FOG\n#define " + fog + " 1\n#endif\n";
	}
    }

    return result;
}

std::string ShaderUnit::getSource () const { return this->defineCombos () + this->m_preprocessed; }

const std::string& ShaderUnit::compile () {
    if (!this->m_final.empty ()) {
	return this->m_final;
    }

    this->m_final = SHADER_HEADER (this->m_file);

    if (this->m_type == GLSLContext::UnitType_Fragment) {
	this->m_final += FRAGMENT_SHADER_DEFINES;
    } else {
	this->m_final += VERTEX_SHADER_DEFINES;
    }

    this->m_final += this->defineCombos ();

    // this should be the rest of the shader
    this->m_final
	+= this->applyFragmentTexCoordCompatibility (
	    this->applyFragmentWritableVaryings (
		this->applyFloatTernaryCompatibility (
		    this->applyTextureResolutionSwizzleCompatibility (
			this->applyLinkedVaryingCompatibility (this->m_preprocessed)))));

    // the pass itself handles shader compilation, the unit doesn't have enough information for this step
    return this->m_final;
}

const std::vector<std::unique_ptr<Variables::ShaderVariable>>& ShaderUnit::getParameters () const {
    return this->m_parameters;
}
const TextureMap& ShaderUnit::getTextures () const { return this->m_defaultTextures; }
