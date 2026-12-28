#include "CText.h"

#include <filesystem>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

using namespace WallpaperEngine::Render::Objects;

namespace {
const std::vector<std::string> kFontCandidates = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
};

const char* kVertexShader = R"glsl(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
uniform mat4 uMVP;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)glsl";

const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
uniform sampler2D uTexture;
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    float coverage = texture(uTexture, vUV).r;
    FragColor = vec4(uColor.rgb, uColor.a * coverage);
}
)glsl";

// Decode a UTF-8 string into Unicode codepoints for FT_Load_Char.
// Iterating raw bytes passes individual continuation bytes (0x80–0xBF) as
// codepoints, producing garbage for any multi-byte character (CJK, custom
// stylized glyphs, etc.).
std::vector<FT_ULong> utf8ToCodepoints (const std::string& s) {
    std::vector<FT_ULong> cps;
    cps.reserve (s.size ());
    for (size_t i = 0; i < s.size ();) {
        const auto c = static_cast<unsigned char> (s[i]);
        FT_ULong cp;
        int bytes;
        if (c < 0x80) {
            cp = c;
            bytes = 1;
        } else if (c < 0xE0) {
            cp = c & 0x1F;
            bytes = 2;
        } else if (c < 0xF0) {
            cp = c & 0x0F;
            bytes = 3;
        } else {
            cp = c & 0x07;
            bytes = 4;
        }
        for (int j = 1; j < bytes && i + static_cast<size_t> (j) < s.size (); ++j) {
            cp = (cp << 6) | (static_cast<unsigned char> (s[i + j]) & 0x3F);
        }
        cps.push_back (cp);
        i += static_cast<size_t> (bytes);
    }
    return cps;
}

GLuint compileShader (GLenum type, const char* source) {
    GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);

    GLint status = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("CText shader compile failed: ", log);
	glDeleteShader (shader);
	return 0;
    }
    return shader;
}
} // namespace

CText::CText (Wallpapers::CScene& scene, const Text& text) :
    CObject (scene, text), ScriptableObject (scene, text), m_text (text) {
    this->registerProperty ("color", *text.color->value);
    this->registerProperty ("alpha", *text.alpha->value);
    this->registerProperty ("origin", *text.origin->value);
    this->registerProperty ("scale", *text.scale->value);
    this->registerProperty ("visible", *text.visible->value);

    // a text like "1, 2" was read as a vector, and an empty one can be nothing at all
    if (auto& value = *text.text->value; value.getScriptSource ().has_value ()
	&& value.getType () != DynamicValue::String) {
	value.update (value.getSourceText ().value_or (value.getString ()), DynamicValue::UpdateSource::Initialization);
    }
    this->registerProperty ("text", *text.text->value);
    this->registerProperty ("pointsize", *text.pointSize->value);
    this->registerProperty ("solid", *text.solid->value);
    this->registerProperty ("perspective", *text.perspective->value);
    this->registerProperty ("opaquebackground", *text.opaqueBackground->value);
    this->registerProperty ("backgroundcolor", *text.backgroundColor->value);
    this->registerProperty ("limitrows", *text.limitRows->value);
    this->registerProperty ("maxrows", *text.maxRows->value);
    this->registerProperty ("limitwidth", *text.limitWidth->value);
    this->registerProperty ("maxwidth", *text.maxWidth->value);
    this->addProperty ("font", text.font);
    this->addProperty ("horizontalalign", text.alignment);
    this->addProperty ("verticalalign", text.verticalalign);
    this->addProperty ("anchor", std::string ("none"));
    this->addProperty ("padding", glm::vec2 (static_cast<float> (text.padding)));
}

CText::~CText () {
    if (m_vbo != 0) {
	glDeleteBuffers (1, &m_vbo);
    }
    if (m_vao != 0) {
	glDeleteVertexArrays (1, &m_vao);
    }
    if (m_program != 0) {
	glDeleteProgram (m_program);
    }
    if (m_texture != 0) {
	glDeleteTextures (1, &m_texture);
    }
    if (m_ftFace != nullptr) {
	FT_Done_Face (m_ftFace);
    }
    if (m_ftLibrary != nullptr) {
	FT_Done_FreeType (m_ftLibrary);
    }
}

void CText::setup () {
    // an empty one can get its text from a script of another layer later
    if (!m_text.text->value->getString ().empty () || m_text.text->value->getScriptSource ().has_value ()) {
	this->prepare ();
    }
}

void CText::prepare () {
    m_prepared = true;

    const auto& text = m_text.text->value->getString ();

    if (!initFreeType ()) {
	return;
    }

    if (!loadEmbeddedFont () && !loadSystemFont ()) {
	return;
    }

    m_lastPixelSize = computeEffectivePixelSize ();
    FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));

    buildShader ();
    // Scripted text may have an empty placeholder; use a single space so the
    // glyph texture has non-zero dimensions until the script produces a value.
    rebuildTextureFrom (text.empty () ? std::string (" ") : text);

    m_valid = m_texture != 0 && m_program != 0 && m_vao != 0;
}

bool CText::initFreeType () {
    if (FT_Init_FreeType (&m_ftLibrary) == 0) {
	return true;
    }
    sLog.error ("CText: FT_Init_FreeType failed for object ", m_text.name);
    return false;
}

bool CText::loadEmbeddedFont () {
    // Wallpapers packed in .pkg don't expose physical paths, so we read the font
    // into memory and use FT_New_Memory_Face. m_fontData must outlive the face.
    // `systemfont_*` references signal "use a system font"; let the fallback handle them.
    if (m_text.font.empty () || m_text.font.rfind ("systemfont_", 0) == 0) {
	return false;
    }

    try {
	auto stream = getAssetLocator ().read (m_text.font);
	stream->seekg (0, std::ios::end);
	const auto size = stream->tellg ();
	stream->seekg (0, std::ios::beg);
	m_fontData.resize (static_cast<size_t> (size));
	stream->read (reinterpret_cast<char*> (m_fontData.data ()), size);

	if (FT_New_Memory_Face (
		m_ftLibrary, m_fontData.data (), static_cast<FT_Long> (m_fontData.size ()), 0, &m_ftFace
	    )
	    == 0) {
	    FT_Select_Charmap (m_ftFace, FT_ENCODING_UNICODE);
	    return true;
	}

	sLog.error ("CText: FT_New_Memory_Face failed for '", m_text.font, "', falling back to system font");
    } catch (const std::exception& e) {
	sLog.error ("CText: cannot read font '", m_text.font, "': ", e.what (), ", falling back to system font");
    }

    m_fontData.clear ();
    return false;
}

bool CText::loadSystemFont () {
    std::string fontPath;
    for (const auto& candidate : kFontCandidates) {
	if (std::filesystem::exists (candidate)) {
	    fontPath = candidate;
	    break;
	}
    }
    if (fontPath.empty ()) {
	sLog.error ("CText: no usable system font found");
	return false;
    }
    if (FT_New_Face (m_ftLibrary, fontPath.c_str (), 0, &m_ftFace) != 0) {
	sLog.error ("CText: FT_New_Face failed for ", fontPath);
	return false;
    }
    FT_Select_Charmap (m_ftFace, FT_ENCODING_UNICODE);
    return true;
}

unsigned int CText::computeEffectivePixelSize () const {
    // WE pointsize is in scene units relative to a 540-unit reference height.
    // Scale by scene_h/540 so the glyph is rasterised at the right pixel density
    // for the current scene resolution (1080p → ×2, 4K → ×4, etc.).
    const float sceneH = static_cast<float> (getScene ().getCamera ().getHeight ());
    const float scaleH = (sceneH > 0.0f) ? sceneH / 540.0f : 1.0f;
    const float pt = m_text.pointSize->value->getFloat ();
    return std::max<unsigned int> (1u, static_cast<unsigned int> (std::min (pt * scaleH, 4096.0f)));
}

void CText::rebuildTextureFrom (const std::string& text) {
    // Two-pass rasterization: first measure the bounding box, then rasterize
    // every glyph into a single grayscale bitmap. Phase 1 renders one line —
    // multi-line wrapping, alignment, and padding come with Phase 2.
    //
    // Safe to call repeatedly: GL handles (texture, VAO, VBO) are reused when
    // already allocated, so dynamic/scripted text can regenerate the glyph
    // bitmap every time the rendered string changes without leaking.
    FT_GlyphSlot slot = m_ftFace->glyph;

    const auto codepoints = utf8ToCodepoints (text);

    int penX = 0;
    int maxAscent = 0;
    int maxDescent = 0;
    int inkRight = 0; // rightmost ink pixel (may exceed advance for the last glyph)

    for (const FT_ULong cp : codepoints) {
	if (FT_Load_Char (m_ftFace, cp, FT_LOAD_RENDER) != 0) {
	    continue;
	}
	inkRight = std::max (inkRight, penX + slot->bitmap_left + static_cast<int> (slot->bitmap.width));
	penX += slot->advance.x >> 6;
	maxAscent = std::max (maxAscent, slot->bitmap_top);
	maxDescent = std::max (maxDescent, static_cast<int> (slot->bitmap.rows) - slot->bitmap_top);
    }

    const int width = std::max (1, std::max (penX, inkRight));
    const int height = std::max (1, maxAscent + maxDescent);
    std::vector<uint8_t> pixels (static_cast<size_t> (width) * height, 0);

    penX = 0;
    for (const FT_ULong cp : codepoints) {
	if (FT_Load_Char (m_ftFace, cp, FT_LOAD_RENDER) != 0) {
	    continue;
	}

	const auto& bmp = slot->bitmap;
	const int originX = penX + slot->bitmap_left;
	const int originY = maxAscent - slot->bitmap_top;

	for (unsigned int row = 0; row < bmp.rows; ++row) {
	    for (unsigned int col = 0; col < bmp.width; ++col) {
		const int dstX = originX + static_cast<int> (col);
		const int dstY = originY + static_cast<int> (row);
		if (dstX < 0 || dstX >= width || dstY < 0 || dstY >= height) {
		    continue;
		}
		pixels[static_cast<size_t> (dstY) * width + dstX] = bmp.buffer[row * bmp.pitch + col];
	    }
	}

	penX += slot->advance.x >> 6;
    }

    const bool firstUpload = (m_texture == 0);
    if (firstUpload) {
	glGenTextures (1, &m_texture);
    }
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RED, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    if (firstUpload) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    m_textureSize = { width, height };

    // Each FT pixel maps 1:1 to one scene unit. The font was rasterised at
    // pointsize × (scene_h/540) pixels = the natural scene-unit size at this DPI.
    m_quadSize = { static_cast<float> (width), static_cast<float> (height) };

    m_lastRenderedText = text;

    uploadQuadVertices ();
}

void CText::buildShader () {
    GLuint vs = compileShader (GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compileShader (GL_FRAGMENT_SHADER, kFragmentShader);
    if (vs == 0 || fs == 0) {
	if (vs) {
	    glDeleteShader (vs);
	}
	if (fs) {
	    glDeleteShader (fs);
	}
	return;
    }

    m_program = glCreateProgram ();
    glAttachShader (m_program, vs);
    glAttachShader (m_program, fs);
    glLinkProgram (m_program);
    glDeleteShader (vs);
    glDeleteShader (fs);

    GLint status = GL_FALSE;
    glGetProgramiv (m_program, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetProgramInfoLog (m_program, sizeof (log), nullptr, log);
	sLog.error ("CText program link failed: ", log);
	glDeleteProgram (m_program);
	m_program = 0;
	return;
    }

    m_uMVP = glGetUniformLocation (m_program, "uMVP");
    m_uColor = glGetUniformLocation (m_program, "uColor");
    m_uTexture = glGetUniformLocation (m_program, "uTexture");
}

void CText::uploadQuadVertices () {
    // Quad centered at the origin, sized in pixels. Scene-space placement is
    // done via the model matrix using the object's origin/scale. VBO contents
    // are re-uploaded whenever the glyph bitmap is rebuilt so the quad always
    // matches the current texture dimensions.
    const float hx = m_quadSize.x * 0.5f;
    const float hy = m_quadSize.y * 0.5f;
    // With vflip=true (Wayland/GLFW), GL y- = screen top. So the quad bottom (y=-hy,
    // lower GL y) appears at screen top. UV.v=0 here = FT glyph top → shows at screen top ✓
    const float verts[] = {
	// pos        // uv
	-hx, -hy, 0.0f, 0.0f, hx, -hy, 1.0f, 0.0f, hx,  hy, 1.0f, 1.0f,
	-hx, -hy, 0.0f, 0.0f, hx, hy,  1.0f, 1.0f, -hx, hy, 0.0f, 1.0f,
    };

    const bool firstUpload = (m_vao == 0);
    if (firstUpload) {
	glGenVertexArrays (1, &m_vao);
	glGenBuffers (1, &m_vbo);
    }
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (GL_ARRAY_BUFFER, sizeof (verts), verts, GL_DYNAMIC_DRAW);
    if (firstUpload) {
	glEnableVertexAttribArray (0);
	glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (0));
	glEnableVertexAttribArray (1);
	glVertexAttribPointer (
	    1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (2 * sizeof (float))
	);
    }
    glBindVertexArray (0);
}

bool CText::refresh () {
    if (!m_prepared && !m_text.text->value->getString ().empty ()) {
	this->prepare ();
    }
    if (!m_valid) {
	return false;
    }

    std::string renderedText = m_lastRenderedText;
    if (m_text.text->value->getType () == DynamicValue::String) {
	const std::string& current = m_text.text->value->getString ();
	renderedText = current.empty () ? std::string (" ") : current;
    }

    const unsigned int pixelSize = computeEffectivePixelSize ();
    if (pixelSize != m_lastPixelSize) {
	m_lastPixelSize = pixelSize;
	FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));
	rebuildTextureFrom (renderedText);
    } else if (renderedText != m_lastRenderedText) {
	rebuildTextureFrom (renderedText);
    }

    return true;
}

std::optional<glm::vec2> CText::findSize () {
    // measured in the real program: it's never nothing
    if (m_text.text->value->getString ().empty () || !this->refresh ()) {
	return glm::vec2 (2.0f);
    }
    return m_quadSize;
}

void CText::render () {
    if (!m_text.visible->value->getBool () || !this->ancestorsVisible (m_text) || !this->refresh ()) {
	return;
    }

#if !NDEBUG
    std::string str = "Text " + this->getObject ().name + " (" + std::to_string (this->getObject ().id) + ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */
    const glm::vec4 color = m_text.color->value->getVec4 ();
    const float alpha = m_text.alpha->value->getFloat ();

    // Compose this object's own origin/scale/angle with its parent chain's (see CObject::
    // resolveTransform) instead of reading them as absolute scene coordinates -- a nested text
    // widget's own values are authored relative to its parent, same as CImage already handles.
    const auto transform = this->resolveTransform (this->getObject ());
    const glm::vec3 scale = transform.scale;
    const glm::vec3 origin = transform.origin;

    const float scene_w = getScene ().getCamera ().getWidth ();
    const float scene_h = getScene ().getCamera ().getHeight ();
    const glm::vec2 shift = this->parallaxShift (this->getObject ());
    const glm::vec3 gl_origin = {
	origin.x - scene_w * 0.5f + shift.x,
	scene_h * 0.5f - origin.y + shift.y,
	origin.z,
    };

    glm::mat4 model = glm::translate (glm::mat4 (1.0f), gl_origin);
    if (transform.angle != 0.0f) {
	// Negate to account for the Y-flipped coordinate system, matching CImage's convention.
	model = glm::rotate (model, -transform.angle, glm::vec3 (0.0f, 0.0f, 1.0f));
    }
    model = glm::scale (model, scale);

    const glm::mat4 mvp = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt () * model;

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glUseProgram (m_program);
    glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (mvp));
    glUniform4f (m_uColor, color.r, color.g, color.b, color.a * alpha);

    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glUniform1i (m_uTexture, 0);

    glBindVertexArray (m_vao);
    glDrawArrays (GL_TRIANGLES, 0, 6);
    glBindVertexArray (0);
#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}
