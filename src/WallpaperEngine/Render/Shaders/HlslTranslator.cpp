#include "HlslTranslator.h"

#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "SPIRV/GlslangToSpv.h"
#include "glslang/Public/ResourceLimits.h"
#include "glslang/Public/ShaderLang.h"
#include "spirv_glsl.hpp"

extern TBuiltInResource BuiltInResource;

namespace WallpaperEngine::Render::Shaders::HlslTranslator {
namespace {
    /** What the shaders use by its name in GLSL. Everything else is HLSL already */
    const std::string HEADER = R"(#version 330
#define GLSL 1
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define ivec3 int3
#define ivec4 int4
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
#define bvec2 bool2
#define bvec3 bool3
#define bvec4 bool4
#define mat2 float2x2
#define mat3 float3x3
#define mat4 float4x4
#define mat4x3 float4x3
#define mat3x4 float3x4
#define mix lerp
#define fract frac
#define inversesqrt rsqrt
#define dFdx ddx
#define dFdy ddy
#define mod(x, y) ((x) - (y) * floor ((x) / (y)))
#define CAST2(x) ((float2)(x))
#define CAST3(x) ((float3)(x))
#define CAST4(x) ((float4)(x))
#define CAST3X3(x) ((float3x3)(x))
#define texSample2D(texture, position) tex2D (texture, (float2)(position))
#define texSample2DLod(texture, position, level) tex2Dlod (texture, float4 ((float2)(position), 0.0, level))
#define texture2D(texture, position) tex2D (texture, (float2)(position))
#define gl_Position lwe_Position
#define gl_FragCoord lwe_FragCoord
#define out_FragColor lwe_FragColor
#define gl_FragColor lwe_FragColor
)";

    struct Variable {
	std::string type;
	std::string name;
	/** With the brackets, empty for everything that isn't an array */
	std::string array;

	bool operator== (const Variable&) const = default;
    };

    struct Unit {
	/** The shader without varyings and attributes */
	std::string code;
	std::vector<Variable> varyings;
	std::vector<Variable> attributes;
    };

    std::optional<std::string> preprocess (EShLanguage stage, const std::string& source) {
	glslang::TShader shader (stage);
	const std::string complete = HEADER + source;
	const char* text = complete.c_str ();
	shader.setStrings (&text, 1);
	shader.setEnvInput (glslang::EShSourceGlsl, stage, glslang::EShClientOpenGL, 330);

	std::string result;
	glslang::TShader::ForbidIncluder includer;
	if (!shader.preprocess (
		&BuiltInResource, 330, ENoProfile, false, false, EShMsgOnlyPreprocessor, &result, includer
	    )) {
	    return std::nullopt;
	}
	return result;
    }

    /** Variables of "varying vec4 a, b[2]". Some shaders write "varying vec4 a.xy", which means a */
    void readVariables (const std::string& statement, std::vector<Variable>& variables) {
	static const std::regex declaration (
	    R"(^\s*(?:varying|attribute)\s+(?:(?:highp|mediump|lowp|flat|smooth)\s+)*(\w+)\s+([^;]*))"
	);
	static const std::regex variable (R"((\w+)\s*(?:\.\s*\w+\s*)?((?:\[[^\]]*\]\s*)*)(?:,|$))");
	std::smatch match;
	if (!std::regex_search (statement, match, declaration)) {
	    return;
	}

	const std::string type = match[1];
	const std::string names = match[2];
	for (auto it = std::sregex_iterator (names.begin (), names.end (), variable); it != std::sregex_iterator ();
	     ++it) {
	    Variable found { .type = type, .name = (*it)[1], .array = (*it)[2] };
	    std::erase_if (found.array, [] (const unsigned char c) { return std::isspace (c); });
	    if (std::ranges::none_of (variables, [&] (const auto& cur) { return cur.name == found.name; })) {
		variables.push_back (std::move (found));
	    }
	}
    }

    /** Takes the varyings and attributes out, and changes what means something else in HLSL */
    Unit readUnit (const std::string& preprocessed) {
	Unit unit;
	std::string code;

	// only #version, #extension and #line are left
	std::istringstream lines (preprocessed);
	for (std::string line; std::getline (lines, line);) {
	    const size_t first = line.find_first_not_of (" \t\r");
	    code += first != std::string::npos && line[first] == '#' ? "\n" : line + "\n";
	}

	static const std::regex mainFunction (R"(\bvoid\s+main\s*\()");
	static const std::regex interface (R"(^\s*(varying|attribute)\b)");
	static const std::regex keep (R"(^\s*(uniform|static|struct|precision)\b)");

	const auto finish = [&unit] (const std::string& statement, const bool isFunction) {
	    std::smatch match;
	    if (std::regex_search (statement, match, interface)) {
		readVariables (statement, match[1] == "varying" ? unit.varyings : unit.attributes);
		return;
	    }

	    if (isFunction) {
		unit.code += std::regex_replace (statement, mainFunction, "void lwe_main (");
		return;
	    }

	    if (std::regex_search (statement, match, keep)) {
		if (match[1] != "precision") {
		    unit.code += statement;
		}
		return;
	    }

	    // a global variable of HLSL that isn't static is a uniform. Without a value and with parentheses it's
	    // the declaration of a function
	    const size_t first = statement.find_first_not_of (" \t\r\n;");
	    if (first == std::string::npos) {
		return;
	    }
	    if (statement.find ('=') == std::string::npos && statement.find ('(') != std::string::npos) {
		unit.code += statement;
		return;
	    }
	    unit.code += statement.substr (0, first) + "static " + statement.substr (first);
	};

	std::string statement;
	int depth = 0;
	bool isFunction = false;

	for (const char c : code) {
	    statement += c;
	    if (c == '{') {
		if (depth++ == 0) {
		    // "= {" and "struct a {" go on until the semicolon
		    static const std::regex value (R"((=\s*|\bstruct\b[^(){}]*)\{$)");
		    isFunction = !std::regex_search (statement, value);
		}
	    } else if (c == '}') {
		if (depth > 0 && --depth == 0 && isFunction) {
		    finish (statement, true);
		    statement.clear ();
		    isFunction = false;
		}
	    } else if (c == ';' && depth == 0) {
		finish (statement, false);
		statement.clear ();
	    }
	}

	unit.code += statement;
	return unit;
    }

    /** Shaders change their varyings and attributes, so they get a copy. The names of the copies don't get in the way
     */
    std::string makeCopies (const std::vector<Variable>& variables) {
	std::string result;
	for (const auto& variable : variables) {
	    result += "#define " + variable.name + " lwe_" + variable.name + "\n";
	    result += "static " + variable.type + " " + variable.name + variable.array;
	    result += variable.array.empty () ? " = (" + variable.type + ")0;\n" : ";\n";
	}
	return result;
    }

    std::string makeVertex (const Unit& unit, const std::vector<Variable>& varyings) {
	std::string parameters = "out float4 lwe_outPosition : SV_Position";
	std::string before, after;

	for (size_t i = 0; i < unit.attributes.size (); i++) {
	    const auto& [type, name, array] = unit.attributes[i];
	    const std::string number = std::to_string (i);
	    parameters += ", in " + type + " lwe_in" + number + array + " : ATTRIBUTE" + number;
	    before += "\t" + name + " = lwe_in" + number + ";\n";
	}

	for (size_t i = 0; i < varyings.size (); i++) {
	    const auto& [type, name, array] = varyings[i];
	    const std::string number = std::to_string (i);
	    parameters += ", out " + type + " lwe_out" + number + array + " : VARYING" + number;
	    after += "\tlwe_out" + number + " = " + name + ";\n";
	}

	return makeCopies (unit.attributes) + makeCopies (varyings) + "static float4 lwe_Position = (float4)0;\n"
	    + unit.code + "\nvoid main (" + parameters + ") {\n" + before
	    + "\tlwe_main ();\n\tlwe_outPosition = lwe_Position;\n" + after + "}\n";
    }

    std::string makeFragment (const Unit& unit, const std::vector<Variable>& varyings) {
	std::string parameters = "in float4 lwe_inPosition : SV_Position";
	std::string before;

	for (size_t i = 0; i < varyings.size (); i++) {
	    const auto& [type, name, array] = varyings[i];
	    const std::string number = std::to_string (i);
	    parameters += ", in " + type + " lwe_in" + number + array + " : VARYING" + number;
	    before += "\t" + name + " = lwe_in" + number + ";\n";
	}

	return makeCopies (varyings)
	    + "static float4 lwe_FragCoord = (float4)0;\nstatic float4 lwe_FragColor = (float4)0;\n" + unit.code
	    + "\nvoid main (" + parameters + ", out float4 lwe_out : SV_Target0) {\n\tlwe_FragCoord = lwe_inPosition;\n"
	    + before + "\tlwe_main ();\n"
	    + "#if NATIVEBLENDPREP == 2\n\tif (lwe_FragColor.a < 0.5) discard;\n#endif\n\tlwe_out = "
	      "lwe_FragColor;\n}\n";
    }

    std::unique_ptr<glslang::TShader> parse (EShLanguage stage, const std::string& source) {
	auto shader = std::make_unique<glslang::TShader> (stage);
	const char* text = source.c_str ();
	shader->setStrings (&text, 1);
	shader->setEntryPoint ("main");
	shader->setEnvInput (glslang::EShSourceHlsl, stage, glslang::EShClientOpenGL, 330);
	shader->setEnvClient (glslang::EShClientOpenGL, glslang::EShTargetOpenGL_450);
	shader->setEnvTarget (glslang::EShTargetSpv, glslang::EShTargetSpv_1_5);
	shader->setAutoMapLocations (true);
	shader->setAutoMapBindings (true);

	const auto messages = static_cast<EShMessages> (EShMsgReadHlsl | EShMsgHlslDX9Compatible);
	if (!shader->parse (&BuiltInResource, 100, false, messages)) {
	    sLog.error (
		"HLSL ", stage == EShLangVertex ? "vertex" : "fragment", " unit parsing Failed: ", shader->getInfoLog ()
	    );
	    return nullptr;
	}
	return shader;
    }

    /** The number in names like lwe_in3 */
    std::optional<size_t> readNumber (const std::string& name, const std::string& prefix) {
	const size_t position = name.rfind (prefix);
	if (position == std::string::npos || position + prefix.size () >= name.size ()
	    || !std::isdigit (static_cast<unsigned char> (name[position + prefix.size ()]))) {
	    return std::nullopt;
	}
	return std::stoul (name.substr (position + prefix.size ()));
    }

    std::string makeGlsl (
	glslang::TShader& shader, EShLanguage stage, const std::vector<Variable>& inputs,
	const std::vector<Variable>& outputs
    ) {
	// every stage has its own uniforms, but together they'd have to share them
	glslang::TProgram program;
	program.addShader (&shader);
	if (!program.link (static_cast<EShMessages> (EShMsgReadHlsl | EShMsgHlslDX9Compatible))) {
	    throw std::runtime_error (program.getInfoLog ());
	}

	std::vector<uint32_t> spirv;
	glslang::GlslangToSpv (*program.getIntermediate (stage), spirv);

	spirv_cross::CompilerGLSL compiler (spirv);
	spirv_cross::CompilerGLSL::Options options;
	options.version = 330;
	options.es = false;
	options.emit_uniform_buffer_as_plain_uniforms = true;
	compiler.set_common_options (options);

	const auto resources = compiler.get_shader_resources ();

	// the engine and the other stage look for the names of the shader
	for (const auto& input : resources.stage_inputs) {
	    if (const auto number = readNumber (input.name, "lwe_in");
		number.has_value () && *number < inputs.size ()) {
		compiler.set_name (input.id, inputs[*number].name);
	    }
	}
	for (const auto& output : resources.stage_outputs) {
	    if (const auto number = readNumber (output.name, "lwe_out");
		number.has_value () && *number < outputs.size ()) {
		compiler.set_name (output.id, outputs[*number].name);
	    }
	}

	// all uniforms are in one buffer
	for (const auto& buffer : resources.uniform_buffers) {
	    compiler.set_name (buffer.id, "lweUniforms");
	    compiler.set_name (buffer.base_type_id, "lweUniformsType");
	    const auto& type = compiler.get_type (buffer.base_type_id);
	    for (uint32_t i = 0; i < type.member_types.size (); i++) {
		// matrices are uploaded column by column, and the rows of HLSL are the columns of GLSL
		compiler.unset_member_decoration (buffer.base_type_id, i, spv::DecorationRowMajor);
		compiler.set_member_decoration (buffer.base_type_id, i, spv::DecorationColMajor);
	    }
	}

	std::string result = compiler.compile ();

	// and have to be separate again to be found by their names
	const std::string open = "struct lweUniformsType\n{\n";
	if (const size_t start = result.find (open); start != std::string::npos) {
	    const size_t end = result.find ("};\n", start);
	    std::istringstream members (result.substr (start + open.size (), end - start - open.size ()));
	    std::string uniforms;
	    for (std::string member; std::getline (members, member);) {
		if (const size_t first = member.find_first_not_of (' '); first != std::string::npos) {
		    uniforms += "uniform " + member.substr (first) + "\n";
		}
	    }
	    result.replace (start, end + 3 - start, uniforms);

	    static const std::regex declaration (R"(uniform lweUniformsType lweUniforms;\n)");
	    static const std::regex use (R"(\blweUniforms\.)");
	    result = std::regex_replace (std::regex_replace (result, declaration, ""), use, "");
	}
	return result;
    }

    /**
     * In Wallpaper Engine every stage has its own uniforms, in OpenGL they share them and need the same type. The stage
     * with the smaller type gets the bigger one and uses the part it knows.
     */
    void shareUniforms (Unit& unit, const Unit& other) {
	static const std::regex uniform (R"(\buniform\s+float([2-4]?)\s+(\w+)\s*;)");
	std::map<std::string, std::string> sizes;
	for (auto it = std::sregex_iterator (other.code.begin (), other.code.end (), uniform);
	     it != std::sregex_iterator (); ++it) {
	    sizes.emplace ((*it)[2], (*it)[1]);
	}

	std::string result;
	size_t position = 0;
	for (auto it = std::sregex_iterator (unit.code.begin (), unit.code.end (), uniform);
	     it != std::sregex_iterator (); ++it) {
	    const std::string size = (*it)[1];
	    const std::string name = (*it)[2];
	    const auto found = sizes.find (name);
	    if (found == sizes.end () || found->second <= size) {
		continue;
	    }
	    const std::string part = std::string ("xyz").substr (0, size.empty () ? 1 : std::stoul (size));
	    result += unit.code.substr (position, it->position () - position) + "uniform float" + found->second + " "
		+ name + ";\n#define " + name + " " + name + "." + part + "\n";
	    position = it->position () + it->length ();
	}
	unit.code = result + unit.code.substr (position);
    }

    std::optional<std::pair<Unit, Unit>> readUnits (const std::string& vertex, const std::string& fragment) {
	const auto vertexSource = preprocess (EShLangVertex, vertex);
	const auto fragmentSource = preprocess (EShLangFragment, fragment);
	if (!vertexSource.has_value () || !fragmentSource.has_value ()) {
	    return std::nullopt;
	}
	std::pair result { readUnit (*vertexSource), readUnit (*fragmentSource) };
	shareUniforms (result.first, result.second);
	shareUniforms (result.second, result.first);
	return result;
    }
} // namespace

bool haveDifferentVaryings (const std::string& vertex, const std::string& fragment) {
    const auto units = readUnits (vertex, fragment);
    if (!units.has_value ()) {
	return false;
    }

    return std::ranges::any_of (units->second.varyings, [&] (const Variable& varying) {
	const auto& others = units->first.varyings;
	const auto other = std::ranges::find (others, varying.name, &Variable::name);
	return other != others.end () && *other != varying;
    });
}

std::pair<std::string, std::string> translate (const std::string& vertex, const std::string& fragment) {
    const auto units = readUnits (vertex, fragment);
    if (!units.has_value ()) {
	return { "", "" };
    }

    const auto& [vertexUnit, fragmentUnit] = *units;
    std::vector<Variable> varyings = vertexUnit.varyings;
    for (const auto& varying : fragmentUnit.varyings) {
	if (std::ranges::find (varyings, varying.name, &Variable::name) == varyings.end ()) {
	    varyings.push_back (varying);
	}
    }

    const auto vertexShader = parse (EShLangVertex, makeVertex (vertexUnit, varyings));
    const auto fragmentShader = parse (EShLangFragment, makeFragment (fragmentUnit, varyings));
    if (vertexShader == nullptr || fragmentShader == nullptr) {
	return { "", "" };
    }

    try {
	return { makeGlsl (*vertexShader, EShLangVertex, vertexUnit.attributes, varyings),
		 makeGlsl (*fragmentShader, EShLangFragment, varyings, {}) };
    } catch (const std::exception& e) {
	sLog.error ("Cannot translate a shader from HLSL: ", e.what ());
	return { "", "" };
    }
}

namespace {
    /** Reads the condition of an #if up to where it stops making sense */
    class Condition {
    public:
	explicit Condition (const std::string& text) {
	    static const std::regex token (
		R"(\s+|/\*.*?\*/|//.*|(\w+(?:\.\d*)?)|(&&|\|\||[=!<>]=|<<|>>|[-+*/%<>!~&|^()])|(.))"
	    );
	    for (auto it = std::sregex_iterator (text.begin (), text.end (), token); it != std::sregex_iterator ();
		 ++it) {
		if ((*it)[1].matched || (*it)[2].matched || (*it)[3].matched) {
		    this->m_tokens.push_back (it->str ());
		}
	    }
	}

	/** The condition as other compilers accept it, empty when it's fine already */
	std::string clean () {
	    const auto result = this->readBinary (0);
	    if (this->m_position == this->m_tokens.size () && !this->m_changed && result.has_value ()) {
		return "";
	    }
	    return result.value_or ("0");
	}

    private:
	[[nodiscard]] std::string peek () const {
	    return this->m_position < this->m_tokens.size () ? this->m_tokens[this->m_position] : "";
	}

	static int getPrecedence (const std::string& token) {
	    static const std::map<std::string, int> precedences
		= { { "||", 1 }, { "&&", 2 }, { "|", 3 }, { "^", 4 },  { "&", 5 },  { "==", 6 },
		    { "!=", 6 }, { "<", 7 },  { ">", 7 }, { "<=", 7 }, { ">=", 7 }, { "<<", 8 },
		    { ">>", 8 }, { "+", 9 },  { "-", 9 }, { "*", 10 }, { "/", 10 }, { "%", 10 } };
	    const auto found = precedences.find (token);
	    return found == precedences.end () ? 0 : found->second;
	}

	std::optional<std::string> readBinary (const int precedence) {
	    auto left = this->readValue ();
	    while (left.has_value ()) {
		const std::string sign = this->peek ();
		const int found = getPrecedence (sign);
		if (found == 0 || found <= precedence) {
		    break;
		}
		this->m_position++;
		const auto right = this->readBinary (found);
		if (!right.has_value ()) {
		    return std::nullopt;
		}
		*left += " " + sign + " " + *right;
	    }
	    return left;
	}

	std::optional<std::string> readValue () {
	    const std::string token = this->peek ();
	    this->m_position++;

	    if (token == "!" || token == "-" || token == "+" || token == "~") {
		const auto value = this->readValue ();
		return value.has_value () ? std::optional (token + *value) : std::nullopt;
	    }

	    if (token == "(") {
		const auto value = this->readBinary (0);
		if (this->peek () == ")") {
		    this->m_position++;
		} else {
		    this->m_changed = true;
		}
		return value.has_value () ? std::optional ("(" + *value + ")") : std::nullopt;
	    }

	    if (token == "defined") {
		const bool parentheses = this->peek () == "(";
		this->m_position += parentheses ? 1 : 0;
		const std::string name = this->peek ();
		this->m_position++;
		if (parentheses && this->peek () == ")") {
		    this->m_position++;
		}
		return name.empty () ? std::nullopt : std::optional ("defined(" + name + ")");
	    }

	    if (token.empty () || (!std::isalnum (static_cast<unsigned char> (token[0])) && token[0] != '_')) {
		return std::nullopt;
	    }

	    // numbers have no decimals, and names no members
	    const size_t dot = token.find ('.');
	    this->m_changed |= dot != std::string::npos;
	    const std::string value = token.substr (0, dot);

	    return value;
	}

	std::vector<std::string> m_tokens = {};
	size_t m_position = 0;
	bool m_changed = false;
    };
} // namespace

static std::string readWord (const std::string& text, const size_t start) {
    size_t end = start;
    while (end < text.size () && (std::isalnum (static_cast<unsigned char> (text[end])) || text[end] == '_')) {
	end++;
    }
    return text.substr (start, end - start);
}

/** A directive about conditions: everything before its name, the name, and what comes after it. Without patterns, as
 *  this is done for every line of every shader */
static std::optional<std::tuple<std::string, std::string, std::string>> readDirective (const std::string& line) {
    static const std::set<std::string> KINDS = { "if", "elif", "else", "endif", "ifdef", "ifndef" };
    const auto skipSpaces = [&line] (size_t position) {
	while (position < line.size () && std::isspace (static_cast<unsigned char> (line[position]))) {
	    position++;
	}
	return position;
    };
    const size_t hash = skipSpaces (0);
    if (hash == line.size () || line[hash] != '#') {
	return std::nullopt;
    }

    const size_t start = skipSpaces (hash + 1);
    const std::string kind = readWord (line, start);
    if (!KINDS.contains (kind)) {
	return std::nullopt;
    }

    std::string rest = line.substr (start + kind.size ());
    if (rest.ends_with ('\r')) {
	rest.pop_back ();
    }
    if (rest.find ('\r') != std::string::npos) {
	return std::nullopt;
    }
    return std::tuple { line.substr (0, start), kind, std::move (rest) };
}

static bool usesMacro (const std::string& condition, const std::string& source) {
    static const std::regex call (R"(\b(\w+)\s*\()");
    for (auto it = std::sregex_iterator (condition.begin (), condition.end (), call); it != std::sregex_iterator ();
	 ++it) {
	if (source.find ("#define " + (*it)[1].str () + "(") != std::string::npos) {
	    return true;
	}
    }
    return false;
}

size_t findConditional (const std::string& source, size_t start, std::string& kind) {
    while ((start = source.find ('#', start)) != std::string::npos) {
	kind = readWord (source, start + 1);
	if (kind == "if" || kind == "ifdef" || kind == "ifndef" || kind == "endif") {
	    return start;
	}
	start++;
    }
    return start;
}

std::string cleanDirectives (const std::string& source) {
    std::istringstream lines (source);
    std::string result;
    int depth = 0;

    for (std::string line; std::getline (lines, line);) {
	if (const auto directive = readDirective (line); directive.has_value ()) {
	    const auto& [start, kind, rest] = *directive;

	    if (kind == "if" || kind == "elif") {
		// lines that go on and macros with parameters are fine or stay broken
		const bool readable = !rest.ends_with ('\\') && !usesMacro (rest, source);
		if (const auto condition = Condition (rest).clean (); readable && !condition.empty ()) {
		    line = start + kind + " " + condition;
		}
	    } else if (kind == "else" || kind == "endif") {
		line = start + kind;
	    }

	    if (kind.starts_with ("if")) {
		depth++;
	    } else if (kind == "endif" && --depth < 0) {
		line = "// #endif without #if";
		depth = 0;
	    }
	}
	result += line + "\n";
    }

    for (; depth > 0; depth--) {
	result += "#endif\n";
    }
    return result;
}
} // namespace WallpaperEngine::Render::Shaders::HlslTranslator
