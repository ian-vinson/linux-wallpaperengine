#pragma once

#include <string>
#include <utility>
#include <vector>

namespace WallpaperEngine::Render::Shaders {
/** One stage of a program that is written in HLSL from beginning to end, not in Wallpaper Engine's own mix */
struct HlslStage {
    enum Type { Type_Vertex, Type_Geometry, Type_Fragment };

    /** For OpenGL. The values of its buffer are the uniforms "lwe.<name>" */
    std::string glsl;
    /** The name of each sampler and the number of the texture it reads */
    std::vector<std::pair<std::string, int>> samplers;

    /**
     * @param source The shader with its #defines
     * @param input Start of the names of what comes from the stage before, the end is the location. The vertex shader
     *              has attributes with that location instead
     * @param output The same for what the next stage gets
     * @param flip Turns the picture upside down, for the last stage before the fragment shader
     * @throws std::runtime_error if it can't be translated
     */
    static HlslStage translate (
	Type type, const std::string& source, const std::string& input, const std::string& output, bool flip = false
    );
};
} // namespace WallpaperEngine::Render::Shaders
