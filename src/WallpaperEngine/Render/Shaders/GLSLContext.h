#pragma once

#include <memory>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace WallpaperEngine::Render::Shaders {
class GLSLContext {
public:
    /**
     * Types of shaders
     */
    enum UnitType { UnitType_Vertex = 0, UnitType_Fragment = 1 };

    GLSLContext ();
    ~GLSLContext ();

    /**
     * Compiles both shaders for OpenGL
     *
     * @param vertex The vertex shader made ready for GLSL
     * @param fragment The fragment shader made ready for GLSL
     * @param vertexSource The vertex shader like its author wrote it, for when it isn't valid GLSL
     * @param fragmentSource The fragment shader like its author wrote it
     */
    [[nodiscard]] std::pair<std::string, std::string> toGlsl (
	const std::string& vertex, const std::string& fragment, const std::string& vertexSource,
	const std::string& fragmentSource
    );

    [[nodiscard]] static GLSLContext& get ();

private:
    [[nodiscard]] static std::pair<std::string, std::string>
    compileGlsl (const std::string& vertex, const std::string& fragment);

    static std::unique_ptr<GLSLContext> sInstance;
};
} // namespace WallpaperEngine::Render::Shaders