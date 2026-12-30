#include "HlslStage.h"

#include <regex>
#include <stdexcept>

#include "SPIRV/GlslangToSpv.h"
#include "glslang/Public/ResourceLimits.h"
#include "glslang/Public/ShaderLang.h"
#include "spirv_glsl.hpp"

extern TBuiltInResource BuiltInResource;

namespace WallpaperEngine::Render::Shaders {
HlslStage HlslStage::translate (
    const Type type, const std::string& source, const std::string& input, const std::string& output, const bool flip
) {
    const auto stage = type == Type_Vertex ? EShLangVertex : type == Type_Geometry ? EShLangGeometry : EShLangFragment;
    const auto messages = static_cast<EShMessages> (EShMsgReadHlsl | EShMsgSpvRules);
    const char* text = source.c_str ();

    glslang::TShader shader (stage);
    shader.setStrings (&text, 1);
    shader.setEntryPoint ("main");
    shader.setEnvInput (glslang::EShSourceHlsl, stage, glslang::EShClientOpenGL, 330);
    shader.setEnvClient (glslang::EShClientOpenGL, glslang::EShTargetOpenGL_450);
    shader.setEnvTarget (glslang::EShTargetSpv, glslang::EShTargetSpv_1_5);
    shader.setAutoMapLocations (true);
    shader.setAutoMapBindings (true);
    if (!shader.parse (&BuiltInResource, 100, false, messages)) {
	throw std::runtime_error (std::string ("Cannot read the HLSL shader: ") + shader.getInfoLog ());
    }

    glslang::TProgram program;
    program.addShader (&shader);
    if (!program.link (messages) || !program.mapIO ()) {
	throw std::runtime_error (std::string ("Cannot link the HLSL shader: ") + program.getInfoLog ());
    }

    std::vector<uint32_t> spirv;
    glslang::GlslangToSpv (*program.getIntermediate (stage), spirv);

    spirv_cross::CompilerGLSL compiler (spirv);
    spirv_cross::CompilerGLSL::Options options;
    options.version = 330;
    options.es = false;
    options.emit_uniform_buffer_as_plain_uniforms = true;
    options.vertex.flip_vert_y = flip && type == Type_Vertex;
    compiler.set_common_options (options);
    compiler.build_combined_image_samplers ();

    HlslStage result;
    for (const auto& sampler : compiler.get_combined_image_samplers ()) {
	const std::string name = "lwe_sampler" + std::to_string (result.samplers.size ());
	compiler.set_name (sampler.combined_id, name);
	result.samplers.emplace_back (
	    name, static_cast<int> (compiler.get_decoration (sampler.image_id, spv::DecorationBinding))
	);
    }

    // without locations the stages find each other by name
    const auto resources = compiler.get_shader_resources ();
    const auto rename = [&compiler] (const auto& variables, const std::string& prefix) {
	for (const auto& variable : variables) {
	    const auto location = compiler.get_decoration (variable.id, spv::DecorationLocation);
	    compiler.set_name (variable.id, prefix + std::to_string (location));
	}
    };
    rename (resources.stage_inputs, input);
    rename (resources.stage_outputs, output);

    for (const auto& buffer : resources.uniform_buffers) {
	compiler.set_name (buffer.id, "lwe");
	compiler.set_name (buffer.base_type_id, "lweValues");
	const auto& type_ = compiler.get_type (buffer.base_type_id);
	for (uint32_t i = 0; i < type_.member_types.size (); i++) {
	    // matrices are uploaded column by column, and the rows of HLSL are the columns of GLSL
	    compiler.unset_member_decoration (buffer.base_type_id, i, spv::DecorationRowMajor);
	    compiler.set_member_decoration (buffer.base_type_id, i, spv::DecorationColMajor);
	}
    }

    result.glsl = compiler.compile ();
    if (flip && type == Type_Geometry) {
	// the library does it once at the end, when all of them are out already
	static const std::regex emit (R"(\bEmitVertex\s*\(\s*\)\s*;)");
	result.glsl = std::regex_replace (result.glsl, emit, "gl_Position.y = -gl_Position.y;\n    $&");
    }
    return result;
}
} // namespace WallpaperEngine::Render::Shaders
