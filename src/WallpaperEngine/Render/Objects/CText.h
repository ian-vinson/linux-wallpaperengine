#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/TextLayout.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

/** A layer with text, drawn as one picture. TODO: its effects */
class CText final : virtual public CObject, public Scripting::ScriptableObject {
public:
    CText (Wallpapers::CScene& scene, const Text& text);
    ~CText () override;

    void setup () override;
    void render () override;
    [[nodiscard]] std::optional<glm::vec2> findSize () override;
    [[nodiscard]] glm::vec2 findMiddle () override;

private:
    /** Draws the text again if something about it changed. @return Whether there is something to see */
    bool refresh ();
    void loadFont (const std::string& font);
    [[nodiscard]] TextStyle readStyle () const;
    [[nodiscard]] std::string readText () const;
    void upload (const TextPicture& picture);
    void buildShader ();
    /** The part of the layer from one corner to the other, seen from its origin (y down) */
    void drawQuad (const glm::vec2& from, const glm::vec2& to, const glm::vec4& color, bool background) const;
    /** The top left corner of the text, seen from its origin (y down) */
    [[nodiscard]] glm::vec2 findCorner () const;

    const Text& m_text;
    std::unique_ptr<TextLayout> m_layout = nullptr;
    /** What the picture was made of */
    std::optional<std::string> m_font = std::nullopt;
    std::optional<std::string> m_lastText = std::nullopt;
    TextStyle m_lastStyle = {};

    glm::vec2 m_size = {};
    float m_below = 0.0f;

    GLuint m_texture = 0;
    GLuint m_program = 0;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;

    GLint m_uMVP = -1;
    GLint m_uColor = -1;
    GLint m_uTexture = -1;
    GLint m_uBackground = -1;
};
} // namespace WallpaperEngine::Render::Objects
