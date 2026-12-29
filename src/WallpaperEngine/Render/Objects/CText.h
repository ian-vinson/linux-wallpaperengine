#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/TextLayout.h"
#include "WallpaperEngine/Render/TextTexture.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

class CImage;

/** A layer with text, drawn as one picture. An image layer of its own draws those with effects */
class CText final : virtual public CObject, public Scripting::ScriptableObject {
public:
    CText (Wallpapers::CScene& scene, const Text& text);
    ~CText () override;

    void setup () override;
    void render () override;
    [[nodiscard]] std::optional<glm::vec2> findSize () override;
    [[nodiscard]] glm::vec2 findMiddle () override;
    [[nodiscard]] const Text& getText () const { return m_text; }
    /** Others need the picture, also while the text is hidden. Has to be known before the setup */
    void setUsedByOthers () { m_usedByOthers = true; }

private:
    /** Draws the text again if something about it changed. @return Whether there is something to see */
    bool refresh ();
    void loadFont (const std::string& font);
    [[nodiscard]] TextStyle readStyle () const;
    [[nodiscard]] std::string readText () const;
    [[nodiscard]] glm::vec2 readPadding () const;
    /** Hands the settings on to the image layer */
    void updateImage ();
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
    glm::vec2 m_lastPadding = {};
    /** The colors in the texture if there is an outline: of the letters, and of the outline */
    std::array<glm::vec3, 2> m_lastColors = {};
    /** How much larger than the text the texture is on every side if it's drawn without an image */
    int m_margin = 0;
    [[nodiscard]] bool isOutlined () const { return m_lastStyle.outline > 0.0f; }

    bool m_usedByOthers = false;
    glm::vec2 m_size = {};
    float m_below = 0.0f;

    std::shared_ptr<TextTexture> m_texture = nullptr;
    std::unique_ptr<CImage> m_image;
    GLuint m_program = 0;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;

    GLint m_uMVP = -1;
    GLint m_uColor = -1;
    GLint m_uTexture = -1;
    GLint m_uBackground = -1;
};
} // namespace WallpaperEngine::Render::Objects
