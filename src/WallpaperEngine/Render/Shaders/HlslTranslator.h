#pragma once

#include <string>
#include <utility>

namespace WallpaperEngine::Render::Shaders::HlslTranslator {
/**
 * Wallpaper Engine turns its GLSL-like shaders into HLSL and compiles those. This does the same for the shaders
 * that aren't valid GLSL: numbers used as conditions, vectors cut to the size that's needed, inputs that are
 * changed, float2x2, names that are reserved in GLSL...
 *
 * The varyings have the types the vertex shader gives them, whatever the fragment shader says, and the fragment
 * shader knows all of them.
 *
 * @param vertex The vertex shader with its combos, without the header for GLSL
 * @param fragment The fragment shader with its combos, without the header for GLSL
 *
 * @return Both shaders for OpenGL, empty when they can't be compiled this way either
 */
[[nodiscard]] std::pair<std::string, std::string> translate (const std::string& vertex, const std::string& fragment);

/**
 * @return Whether a varying has another type in the fragment shader than in the vertex shader
 */
[[nodiscard]] bool haveDifferentVaryings (const std::string& vertex, const std::string& fragment);

/**
 * Rewrites the preprocessor directives other compilers don't accept the way Wallpaper Engine reads them: only the
 * part of a condition that makes sense counts, without decimals, and whatever comes after it is ignored.
 */
[[nodiscard]] std::string cleanDirectives (const std::string& source);

/**
 * Finds the next #if, #ifdef, #ifndef or #endif without a space after the #
 *
 * @param kind Which one it is, without the #
 *
 * @return Where the # is, std::string::npos if there are no more
 */
[[nodiscard]] size_t findConditional (const std::string& source, size_t start, std::string& kind);
} // namespace WallpaperEngine::Render::Shaders::HlslTranslator
