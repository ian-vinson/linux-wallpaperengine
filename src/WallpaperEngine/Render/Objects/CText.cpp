#include "CText.h"
#include "CImage.h"

#include <algorithm>
#include <map>
#include <vector>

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
/** The names behind the fonts of the system that the editor offers */
const std::map<std::string, std::string> SYSTEM_FONTS = {
    { "arial", "Arial" },       { "calibri", "Calibri" },
    { "cambria", "Cambria" },   { "comicsans", "Comic Sans MS" },
    { "consolas", "Consolas" }, { "sansserif", "Microsoft Sans Serif" },
    { "segoe", "Segoe UI" },    { "verdana", "Verdana" },
};
const std::string SYSTEM_FONT = "systemfont_";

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
uniform bool uBackground;
out vec4 FragColor;
void main() {
    vec4 letters = uBackground ? vec4(1.0) : texture(uTexture, vUV);
    FragColor = uColor * letters;
}
)glsl";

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
    this->registerProperty ("padding", *text.padding->value);
    this->registerProperty ("spacing", *text.spacing->value);
    this->registerProperty ("limituseellipsis", *text.ellipsis->value);
    this->registerProperty ("blockalign", *text.blockAlign->value);
    this->registerProperty ("outline", *text.outline->value);
    this->registerProperty ("outlinecolor", *text.outlineColor->value);
    this->registerProperty ("outlinethickness", *text.outlineThickness->value);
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
}

void CText::setup () {
    this->refresh ();

    if (m_text.image != nullptr && m_texture != nullptr) {
	m_image = std::make_unique<CImage> (getScene (), *m_text.image, *this, m_texture, this->findMiddle ());
	this->updateImage ();
	if (m_usedByOthers) {
	    m_image->setUsedByOthers ();
	}
	m_image->setup ();
    }
}

void CText::loadFont (const std::string& font) {
    m_font = font;
    m_layout = nullptr;

    if (!font.empty () && !font.starts_with (SYSTEM_FONT)) {
	try {
	    const auto stream = getAssetLocator ().read (font);
	    m_layout = std::make_unique<TextLayout> (
		std::vector<uint8_t> (std::istreambuf_iterator<char> (*stream), std::istreambuf_iterator<char> ())
	    );
	    return;
	} catch (const std::exception& e) {
	    sLog.error ("Cannot use font '", font, "', taking one of the system: ", e.what ());
	}
    }

    // measured: the real program takes Arial for fonts it can't find
    const auto name = font.starts_with (SYSTEM_FONT) ? SYSTEM_FONTS.find (font.substr (SYSTEM_FONT.size ())) : SYSTEM_FONTS.end ();
    try {
	m_layout = std::make_unique<TextLayout> (name != SYSTEM_FONTS.end () ? name->second : "Arial");
    } catch (const std::exception& e) {
	sLog.error ("No font for text ", m_text.name, ": ", e.what ());
    }
}

std::string CText::readText () const {
    const auto& value = *m_text.text->value;
    return value.getType () == DynamicValue::String ? value.getString () : value.getSourceText ().value_or (value.getString ());
}

TextStyle CText::readStyle () const {
    return {
	.pointSize = m_text.pointSize->value->getFloat (),
	.align = this->findProperty ("horizontalalign")->getString (),
	.spacing = m_text.spacing->value->getVec2 (),
	.maxWidth = m_text.limitWidth->value->getBool () ? m_text.maxWidth->value->getFloat () : 0.0f,
	.maxRows = m_text.limitRows->value->getBool () ? m_text.maxRows->value->getInt () : 0,
	.ellipsis = m_text.ellipsis->value->getBool (),
	.justify = m_text.blockAlign->value->getBool (),
	// measured: never less than a pixel
	.outline = m_text.outline->value->getBool () ? std::max (1.0f, m_text.outlineThickness->value->getFloat ()) : 0.0f,
    };
}

glm::vec2 CText::readPadding () const {
    const auto& value = *m_text.padding->value;
    const bool single = value.getType () == DynamicValue::Float || value.getType () == DynamicValue::Int;
    return single ? glm::vec2 (value.getFloat ()) : value.getVec2 ();
}

void CText::updateImage () {
    const auto& image = *m_text.image;
    const auto copy = [] (const UserSettingUniquePtr& from, const UserSettingUniquePtr& to) {
	to->value->update (*from->value, DynamicValue::UpdateSource::Initialization);
    };
    copy (m_text.origin, image.origin);
    copy (m_text.scale, image.scale);
    copy (m_text.groupAngles, image.angles);
    copy (m_text.parallaxDepth, image.parallaxDepth);
    copy (m_text.visible, image.visible);
    copy (m_text.alpha, image.alpha);
    if (this->isOutlined ()) {
	// the texture has the colors in it
	image.color->value->update (glm::vec3 (1.0f), DynamicValue::UpdateSource::Initialization);
    } else {
	copy (m_text.color, image.color);
    }
    m_text.image->parent = m_text.parent;
    m_text.image->attachment = m_text.attachment;
    m_image->setMiddle (this->findMiddle ());
}

void CText::buildShader () {
    glGenVertexArrays (1, &m_vao);
    glGenBuffers (1, &m_vbo);
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glEnableVertexAttribArray (0);
    glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), nullptr);
    glEnableVertexAttribArray (1);
    glVertexAttribPointer (1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (2 * sizeof (float)));
    glBindVertexArray (0);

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
    m_uBackground = glGetUniformLocation (m_program, "uBackground");
}

void CText::drawQuad (const glm::vec2& from, const glm::vec2& to, const glm::vec4& color, const bool background) const {
    const float vertices[] = {
	from.x, from.y, 0.0f, 0.0f, to.x, from.y, 1.0f, 0.0f, to.x,   to.y, 1.0f, 1.0f,
	from.x, from.y, 0.0f, 0.0f, to.x, to.y,   1.0f, 1.0f, from.x, to.y, 0.0f, 1.0f,
    };

    glUniform4f (m_uColor, color.r, color.g, color.b, color.a);
    glUniform1i (m_uBackground, background ? 1 : 0);
    glBufferData (GL_ARRAY_BUFFER, sizeof (vertices), vertices, GL_DYNAMIC_DRAW);
    glDrawArrays (GL_TRIANGLES, 0, 6);
}

bool CText::refresh () {
    if (const auto& font = this->findProperty ("font")->getString (); m_font != font) {
	this->loadFont (font);
	m_lastText = std::nullopt;
    }
    if (m_layout == nullptr) {
	return false;
    }

    auto text = this->readText ();
    auto style = this->readStyle ();
    const auto padding = this->readPadding ();
    const std::array colors = { m_text.color->value->getVec3 (), m_text.outlineColor->value->getVec3 () };
    if (m_lastText != text || m_lastStyle != style || m_lastPadding != padding
	|| (this->isOutlined () && m_lastColors != colors)) {
	const auto picture = m_layout->draw (text, style);
	m_size = { picture.width, picture.height };
	m_below = static_cast<float> (picture.below);
	if (m_texture == nullptr) {
	    m_texture = std::make_shared<TextTexture> ();
	}
	// the background is drawn on its own, but effects need the room
	m_margin = picture.margin;
	m_texture->upload (
	    picture, m_text.image != nullptr ? glm::ivec2 (padding) : glm::ivec2 (m_margin), colors[0], colors[1]
	);
	m_lastColors = colors;
	m_lastPadding = padding;
	m_lastText = std::move (text);
	m_lastStyle = std::move (style);
    }

    return m_size.x > 0.0f;
}

std::optional<glm::vec2> CText::findSize () {
    // measured in the real program: it's never nothing
    return this->refresh () ? m_size : glm::vec2 (2.0f);
}

glm::vec2 CText::findMiddle () {
    if (!this->refresh ()) {
	return {};
    }
    const auto middle = this->findCorner () + m_size / 2.0f;
    return { middle.x, -middle.y };
}

glm::vec2 CText::findCorner () const {
    const auto& horizontal = this->findProperty ("horizontalalign")->getString ();
    const auto& vertical = this->findProperty ("verticalalign")->getString ();
    // measured: what is below the last baseline doesn't count for the middle
    return {
	horizontal == "left" ? 0.0f : horizontal == "right" ? -m_size.x : m_size.x / -2.0f,
	vertical == "top" ? 0.0f : vertical == "bottom" ? -m_size.y : (m_size.y - m_below) / -2.0f,
    };
}

void CText::render () {
    const bool shown = m_text.visible->value->getBool () && this->ancestorsVisible (m_text);
    if ((!shown && !m_usedByOthers) || !this->refresh ()) {
	return;
    }
    const bool hasBackground = m_text.opaqueBackground->value->getBool ();
    if (m_image != nullptr) {
	this->updateImage ();
	if (m_image->hasBackdrop ()) {
	    m_image->setBackColor (
		hasBackground
		    ? glm::vec4 (m_text.backgroundColor->value->getVec3 (), m_text.alpha->value->getFloat ())
		    : glm::vec4 (0.0f)
	    );
	}
	if (!shown || m_image->showsBackdrop () || !hasBackground) {
	    m_image->render ();
	    return;
	}
    }
    if (!shown) {
	return;
    }
    if (m_vao == 0) {
	this->buildShader ();
    }
    if (m_program == 0) {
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
	0.0f,
    };

    glm::mat4 model = glm::translate (glm::mat4 (1.0f), gl_origin);
    if (transform.angle != 0.0f) {
	// Negate to account for the Y-flipped coordinate system, matching CImage's convention.
	model = glm::rotate (model, -transform.angle, glm::vec3 (0.0f, 0.0f, 1.0f));
    }
    model = glm::scale (model, scale);
    if (!getScene ().getCamera ().isOrthogonal ()) {
	model = glm::scale (this->worldMatrix (this->getObject ()), glm::vec3 (1.0f, -1.0f, 1.0f));
    }

    const glm::mat4 mvp = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt () * model;

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // whatever was drawn before can have left anything here
    if (getScene ().getCamera ().isOrthogonal ()) {
	glDisable (GL_DEPTH_TEST);
    } else {
	glEnable (GL_DEPTH_TEST);
	glDepthFunc (GL_LEQUAL);
    }
    glDepthMask (false);
    glDisable (GL_CULL_FACE);

    glUseProgram (m_program);
    glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (mvp));
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, m_texture->getTextureID (0));
    glUniform1i (m_uTexture, 0);

    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);

    const auto from = this->findCorner ();
    const auto to = from + m_size;
    if (hasBackground) {
	const auto padding = this->readPadding ();
	this->drawQuad (from - padding, to + padding, glm::vec4 (m_text.backgroundColor->value->getVec3 (), alpha), true);
    }
    if (m_image == nullptr) {
	const glm::vec3 letters = this->isOutlined () ? glm::vec3 (1.0f) : glm::vec3 (color);
	const glm::vec2 margin (static_cast<float> (m_margin));
	this->drawQuad (from - margin, to + margin, glm::vec4 (letters, color.a * alpha), false);
    }
    glBindVertexArray (0);
    if (m_image != nullptr) {
	m_image->render ();
    }
#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}
