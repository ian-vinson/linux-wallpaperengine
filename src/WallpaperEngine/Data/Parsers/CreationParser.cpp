#include "CreationParser.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

#include <stb_image.h>

#include "WallpaperEngine/Data/Assets/Texture.h"
#include "WallpaperEngine/Data/JSON.h"

using namespace WallpaperEngine::Data::Assets;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::FileSystem::Adapters;
using Json = WallpaperEngine::Data::JSON::JSON;

namespace {
constexpr auto FILE_NAME = "mural.json";
constexpr std::size_t MOST_JSON_BYTES = 256 * 1024;
constexpr std::size_t MOST_PICTURE_BYTES = 320 * 1024 * 1024;
constexpr std::size_t MOST_LAYERS = 32;
constexpr std::size_t MOST_EFFECTS = 40;
constexpr std::size_t MOST_EFFECTS_ON_LAYER = 8;
constexpr int MOST_PICTURE_SIDE = 8192;
constexpr int MOST_MASK_SIDE = 2048;
constexpr std::int64_t MOST_PIXELS = 100'000'000;

// the same corners for everything
constexpr auto CORNERS = R"(
uniform mat4 g_ModelViewProjectionMatrix;
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
varying vec2 v_Place;

void main() {
    gl_Position = g_ModelViewProjectionMatrix * vec4(a_Position, 1.0);
    v_Place = a_TexCoord;
}
)";

constexpr auto PICTURE = R"(
varying vec2 v_Place;
uniform sampler2D g_Texture0;

void main() {
    gl_FragColor = texture(g_Texture0, v_Place);
}
)";

// what effects have in common. Lengths are parts of the layer's width, so that nothing looks squeezed
constexpr auto EFFECT = R"(
varying vec2 v_Place;
uniform sampler2D g_Texture0;
uniform sampler2D g_Texture1; // what was painted, from 0 to 1
uniform float g_Time;
uniform float u_Strength; // {"material":"strength","default":40}
uniform float u_Speed; // {"material":"speed","default":60}
uniform float u_Waves; // {"material":"waves","default":2}
uniform float u_Direction; // {"material":"direction","default":0}
uniform float u_Shape; // {"material":"shape","default":1}
)";

// To and fro, like a branch in the wind. Two slow waves of different length run over the picture, so neighbouring
// places move almost together and it never repeats quickly. How much was painted is how far a place moves, which makes
// soft edges join what stands still.
constexpr auto SWAY = R"(
void main() {
    float painted = texture(g_Texture1, v_Place).r * u_Strength * 0.01;
    float time = g_Time * u_Speed * 0.02;
    float angle = u_Direction * 0.0174533;
    float along = (v_Place.x + 0.35 * v_Place.y) * u_Waves * 6.2832;
    float swing = 0.7 * sin(time + along) + 0.3 * sin(time * 2.3 + along * 1.7);
    vec2 reach = vec2(cos(angle), -sin(angle) * u_Shape) * 0.03;

    gl_FragColor = texture(g_Texture0, v_Place + reach * painted * swing);
}
)";

// Water: crests that run in one direction, a second row across them, and a little light on them. Shorter waves are
// also lower, so the picture is never folded over itself.
constexpr auto WAVES = R"(
void main() {
    float painted = texture(g_Texture1, v_Place).r * u_Strength * 0.01;
    float time = g_Time * u_Speed * 0.03;
    float angle = u_Direction * 0.0174533;
    vec2 forward = vec2(cos(angle), -sin(angle));
    vec2 place = vec2(v_Place.x, v_Place.y / u_Shape);
    float often = u_Waves * 37.7;
    float along = dot(place, forward) * often;
    float across = dot(place, vec2(-forward.y, forward.x)) * often;
    float first = sin(along - time + 0.8 * sin(across * 0.35 + time * 0.3));
    float second = sin(along * 1.73 + across * 0.6 - time * 1.4);
    vec2 reach = vec2(forward.x, forward.y * u_Shape) * 0.6 / often;

    vec4 color = texture(g_Texture0, v_Place + reach * painted * (0.65 * first + 0.35 * second));
    color.rgb *= 1.0 + 0.12 * painted * (0.6 * first + 0.4 * second);
    gl_FragColor = color;
}
)";

struct Setting {
    const char* name;
    double low;
    double high;
};
constexpr std::array SETTINGS = { Setting { "strength", 0, 100 }, Setting { "speed", 5, 400 },
				  Setting { "waves", 0.5, 10 }, Setting { "direction", 0, 360 } };

[[noreturn]] void wrong (const std::string& what) {
    throw std::runtime_error ("This wallpaper can't be used: " + what);
}

void onlyKnown (const Json& data, const std::string& where, const std::set<std::string>& known) {
    if (!data.is_object ()) {
	wrong (where + " has to be an object");
    }

    for (const auto& item : data.items ()) {
	if (!known.contains (item.key ())) {
	    wrong (where + " has something that isn't known");
	}
    }
}

double number (const Json& data, const char* name, const double low, const double high, const std::string& where) {
    const auto found = data.find (name);

    if (found == data.end () || !found->is_number ()) {
	wrong (where + ": " + name + " has to be a number");
    }

    const double value = found->get<double> ();

    if (!std::isfinite (value) || value < low || value > high) {
	wrong (where + ": " + name + " is outside of its limits");
    }

    return value;
}

std::string text (const Json& data, const char* name, const std::string& where) {
    const auto found = data.find (name);

    if (found == data.end () || !found->is_string ()) {
	wrong (where + ": " + name + " has to be a text");
    }

    return found->get<std::string> ();
}

/** Reads a file that is right beside the mural.json, and not one that a link leads to */
std::string readBeside (const std::filesystem::path& folder, const std::string& name, const std::size_t most) {
    if (name.empty () || name.size () > 255 || name.front () == '.' || name.find_first_of ("/\\:") != std::string::npos
	|| name.find ('\0') != std::string::npos) {
	wrong ("a file has to be the name of one beside " + std::string (FILE_NAME));
    }

    const auto path = folder / name;
    std::error_code error;

    if (!std::filesystem::is_regular_file (std::filesystem::symlink_status (path, error))) {
	wrong (name + " is missing, or it isn't a file");
    }

    std::ifstream file (path, std::ios::binary);
    std::string data;
    data.resize (std::min<std::uintmax_t> (std::filesystem::file_size (path, error), most + 1));
    file.read (data.data (), static_cast<std::streamsize> (data.size ()));

    if (!file || error || data.size () > most) {
	wrong (name + " can't be read, or it's too large");
    }

    return data;
}

const stbi_uc* bytes (const std::string& data) { return reinterpret_cast<const stbi_uc*> (data.data ()); }

/** A file the way the texture loader knows it */
std::string
texture (const TextureFormat format, const int kind, const int width, const int height, const std::string_view data) {
    std::string result ("TEXV0005\0TEXI0001\0", 18);
    const auto add = [&result] (const std::initializer_list<std::int32_t> numbers) {
	for (const auto value : numbers) {
	    result.append (reinterpret_cast<const char*> (&value), sizeof (value));
	}
    };

    add ({ format, TextureFlags_ClampUVs, width, height, width, height, 0 });
    result.append ("TEXB0003\0", 9);
    add ({ 1, kind, 1, width, height, 0, 0, static_cast<std::int32_t> (data.size ()) });
    result.append (data);
    return result;
}

/** @return The picture as texture. It stays packed until it's needed */
std::string pictureTexture (const std::string& name, const std::string& data, std::int64_t& pixels) {
    const bool png = data.starts_with ("\x89PNG\r\n\x1a\n");
    int width = 0, height = 0, channels = 0;

    if ((!png && !data.starts_with ("\xff\xd8\xff"))
	|| !stbi_info_from_memory (bytes (data), static_cast<int> (data.size ()), &width, &height, &channels)) {
	wrong (name + " has to be a PNG or JPG picture");
    }

    if (width < 1 || height < 1 || width > MOST_PICTURE_SIDE || height > MOST_PICTURE_SIDE) {
	wrong (name + " is too large");
    }

    if ((pixels += static_cast<std::int64_t> (width) * height) > MOST_PIXELS) {
	wrong ("all pictures together are too large");
    }

    return texture (TextureFormat_ARGB8888, png ? FIF_PNG : FIF_JPEG, width, height, data);
}

/** @return What was painted as texture, one byte for each pixel, so that the editor can change parts of it */
std::string maskTexture (const std::string& name, const std::string& data) {
    int width = 0, height = 0, channels = 0;
    const int size = static_cast<int> (data.size ());

    if (!data.starts_with ("\x89PNG\r\n\x1a\n")
	|| !stbi_info_from_memory (bytes (data), size, &width, &height, &channels) || channels != 1
	|| stbi_is_16_bit_from_memory (bytes (data), size)) {
	wrong (name + " has to be a grey PNG picture");
    }

    if (width < 1 || height < 1 || width > MOST_MASK_SIDE || height > MOST_MASK_SIDE) {
	wrong (name + " is too large");
    }

    const std::unique_ptr<stbi_uc, decltype (&stbi_image_free)> grey (
	stbi_load_from_memory (bytes (data), size, &width, &height, &channels, 1), &stbi_image_free
    );

    if (grey == nullptr) {
	wrong (name + " is damaged");
    }

    return texture (
	TextureFormat_R8, FIF_UNKNOWN, width, height,
	{ reinterpret_cast<const char*> (grey.get ()), static_cast<std::size_t> (width) * height }
    );
}

Json material (const std::string& shader, const char* blending, const Json& textures) {
    return { { "passes",
	       Json::array (
		   { Json { { "shader", "mural/" + shader },
			    { "blending", blending },
			    { "cullmode", "nocull" },
			    { "depthtest", "disabled" },
			    { "depthwrite", "disabled" },
			    { "textures", textures } } }
	       ) } };
}

std::string colour (const Json& data) {
    const auto value = data.contains ("background") ? text (data, "background", "the scene") : "#000000";

    if (value.size () != 7 || value.front () != '#'
	|| value.find_first_not_of ("0123456789abcdefABCDEF", 1) != std::string::npos) {
	wrong ("background has to be a colour like #203040");
    }

    std::string result;

    for (const int place : { 1, 3, 5 }) {
	result
	    += (result.empty () ? "" : " ") + std::to_string (std::stoi (value.substr (place, 2), nullptr, 16) / 255.0);
    }

    return result;
}
} // namespace

bool CreationParser::isCreation (const std::filesystem::path& folder) {
    std::error_code error;
    return std::filesystem::exists (folder / FILE_NAME, error)
	&& !std::filesystem::exists (folder / "project.json", error);
}

std::string CreationParser::maskFile (const std::size_t layer, const std::size_t effect) {
    return "mural/mask-" + std::to_string (layer) + "-" + std::to_string (effect);
}

void CreationParser::load (const std::filesystem::path& folder, VirtualAdapter& files) {
    Json made;

    try {
	made = Json::parse (readBeside (folder, FILE_NAME, MOST_JSON_BYTES));
    } catch (const Json::exception&) {
	wrong (std::string (FILE_NAME) + " isn't correct JSON");
    }

    if (!made.is_object () || !made.contains ("mural-format") || !made["mural-format"].is_number_integer ()) {
	wrong ("mural-format is missing");
    }

    if (made["mural-format"] != VERSION || made.value ("type", Json ()) != "scene") {
	wrong ("this engine only knows scenes of format " + std::to_string (VERSION));
    }

    const auto& size = made["size"];

    if (!size.is_array () || size.size () != 2 || !size[0].is_number_integer () || !size[1].is_number_integer ()) {
	wrong ("size has to be width and height");
    }

    const auto width = size[0].get<std::int64_t> (), height = size[1].get<std::int64_t> ();

    if (width < 16 || height < 16 || width > MOST_PICTURE_SIDE || height > MOST_PICTURE_SIDE) {
	wrong ("size is outside of its limits");
    }

    const auto& layers = made["layers"];

    if (!layers.is_array () || layers.empty () || layers.size () > MOST_LAYERS) {
	wrong ("layers has to be a list of 1 to " + std::to_string (MOST_LAYERS));
    }

    static std::atomic<std::uint64_t> masks = 0;
    Json objects = Json::array (), properties = Json::object ();
    std::int64_t pixels = 0;
    std::size_t together = 0;

    files.add ("shaders/mural/picture.vert", CORNERS);
    files.add ("shaders/mural/picture.frag", PICTURE);

    for (const auto& [name, code] : { std::pair (EFFECTS[0], SWAY), std::pair (EFFECTS[1], WAVES) }) {
	files.add ("shaders/mural/" + std::string (name) + ".vert", CORNERS);
	files.add ("shaders/mural/" + std::string (name) + ".frag", std::string (EFFECT) + code);
    }

    for (std::size_t index = 0; index < layers.size (); index++) {
	const auto& layer = layers[index];
	const auto where = "layer " + std::to_string (index + 1);

	onlyKnown (layer, where, { "id", "name", "kind", "file", "x", "y", "width", "height", "visible", "effects" });

	if (text (layer, "kind", where) != "picture") {
	    wrong (where + " is of a kind this engine doesn't know");
	}

	const double x = number (layer, "x", -16384, 16384, where), y = number (layer, "y", -16384, 16384, where);
	const double wide = number (layer, "width", 1, 16384, where), high = number (layer, "height", 1, 16384, where);
	const auto shown = layer.value ("visible", Json (true));
	const auto effects = layer.value ("effects", Json::array ());

	if (!shown.is_boolean ()) {
	    wrong (where + ": visible has to be true or false");
	}

	if (!effects.is_array () || effects.size () > MOST_EFFECTS_ON_LAYER
	    || (together += effects.size ()) > MOST_EFFECTS) {
	    wrong (where + " has too many effects");
	}

	const auto file = text (layer, "file", where);
	const auto name = PREFIX + std::to_string (index);
	std::error_code error;
	const auto changed = std::filesystem::last_write_time (folder / file, error).time_since_epoch ().count ();
	const auto picture = name + "-" + file + "-" + std::to_string (changed);
	const int id = static_cast<int> (index + 1) * 1000;
	Json described = Json::array ();

	files.add (
	    "materials/" + picture + ".tex",
	    pictureTexture (file, readBeside (folder, file, MOST_PICTURE_BYTES), pixels)
	);
	files.add ("materials/" + name + ".json", material ("picture", "translucent", Json::array ({ picture })));
	files.add ("models/" + name + ".json", Json { { "material", "materials/" + name + ".json" } });

	for (std::size_t number_ = 0; number_ < effects.size (); number_++) {
	    const auto& effect = effects[number_];
	    const auto here = where + ", effect " + std::to_string (number_ + 1);

	    onlyKnown (effect, here, { "name", "kind", "mask", "strength", "speed", "waves", "direction" });

	    const auto kind = text (effect, "kind", here);

	    if (std::ranges::find (EFFECTS, kind) == EFFECTS.end ()) {
		wrong (here + " is of a kind this engine doesn't know");
	    }

	    const auto mask = text (effect, "mask", here);
	    const auto called = name + "-" + std::to_string (number_);
	    const auto painted = called + "-mask-" + std::to_string (++masks);
	    Json values = { { "shape", wide / high } };

	    // the editor changes them while the wallpaper moves, the way options are changed
	    for (const auto& [setting, low, most] : SETTINGS) {
		const auto key = called + "-" + setting;
		const double value = number (effect, setting, low, most, here);
		values[setting] = { { "user", key }, { "value", value } };
		properties[key] = { { "type", "slider" }, { "text", key },    { "min", low },
				    { "max", most },      { "value", value }, { "fraction", true } };
	    }

	    files.add (maskFile (index, number_), painted);
	    files.add (
		"materials/" + painted + ".tex", maskTexture (mask, readBeside (folder, mask, MOST_PICTURE_BYTES))
	    );
	    files.add ("materials/" + called + ".json", material (kind, "normal", Json::array ({ nullptr, painted })));
	    files.add (
		"effects/" + called + ".json",
		Json { { "name", called },
		       { "passes",
			 Json::array (
			     { Json { { "material", "materials/" + called + ".json" },
				      { "bind", Json::array ({ Json { { "name", "previous" }, { "index", 0 } } }) } } }
			 ) } }
	    );
	    described.push_back (
		Json { { "id", id + 1 + 2 * number_ },
		       { "name", called },
		       { "file", "effects/" + called + ".json" },
		       { "passes",
			 Json::array (
			     { Json { { "id", id + 2 + 2 * number_ },
				      { "textures", Json::array ({ nullptr, painted }) },
				      { "constantshadervalues", values } } }
			 ) } }
	    );
	}

	if (shown.get<bool> ()) {
	    objects.push_back (
		Json {
		    { "id", id },
		    { "name", name },
		    { "image", "models/" + name + ".json" },
		    { "size", std::to_string (wide) + " " + std::to_string (high) },
		    { "origin", std::to_string (x) + " " + std::to_string (static_cast<double> (height) - y) + " 0" },
		    { "effects", described } }
	    );
	}
    }

    const auto title = made.value ("name", Json ());

    files.add (
	"project.json",
	Json { { "file", "scene.json" },
	       { "type", "scene" },
	       { "title", title.is_string () ? title : Json ("") },
	       { "general", { { "properties", properties } } } }
    );
    files.add (
	"scene.json",
	Json { { "version", 1 },
	       { "camera", { { "eye", "0 0 0" }, { "center", "0 0 -1" }, { "up", "0 1 0" } } },
	       { "objects", objects },
	       { "general",
		 { { "ambientcolor", "1 1 1" },
		   { "skylightcolor", "1 1 1" },
		   { "clearcolor", colour (made) },
		   { "clearenabled", true },
		   { "nearz", 0.01 },
		   { "farz", 100.0 },
		   { "fov", 50.0 },
		   { "bloom", false },
		   { "cameraparallax", false },
		   { "camerashake", false },
		   { "orthogonalprojection", { { "width", width }, { "height", height } } } } } }
    );
}
