#include "CreationParser.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <list>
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

// what effects have in common, besides their settings. Lengths are parts of the layer's width, so that nothing looks
// squeezed
constexpr auto EFFECT = R"(
varying vec2 v_Place;
uniform sampler2D g_Texture0;
uniform sampler2D g_Texture1; // what was painted, from 0 to 1
uniform float g_Time;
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

// Light: what was painted gets brighter in a color, and some of it reaches into the air around. The places for that
// lie on a spiral, and the versions of the mask that are smaller and softer fill the gaps between them.
constexpr auto GLOW = R"(
void main() {
    float beat = 1.0 - u_Pulse * 0.01 * (0.5 - 0.5 * cos(g_Time * u_Speed * 0.02));
    float light = u_Strength * 0.01 * beat;
    float painted = texture(g_Texture1, v_Place).r;
    float around = 0.0;

    if (u_Spread > 0.0) {
	float reach = u_Spread * 0.0012;
	float soft = log2(max(1.0, reach * 0.3 * float(textureSize(g_Texture1, 0).x)));
	float all = 0.0;

	for (int i = 0; i < 20; i++) {
	    float far = sqrt((float(i) + 0.5) / 20.0);
	    float turn = float(i) * 2.399963;
	    float share = exp(-2.5 * far * far);
	    vec2 place = v_Place + vec2(cos(turn), sin(turn) * u_Shape) * far * reach;
	    around += share * textureLod(g_Texture1, place, soft).r;
	    all += share;
	}

	// something small lights up the air around it, too
	around = 1.0 - exp(-4.0 * around / all);
    }

    vec4 color = texture(g_Texture0, v_Place);
    color.rgb *= 1.0 + 0.5 * painted * light;
    vec3 shine = u_Colour * light * (0.45 * painted + 0.5 * around * (1.0 - painted));
    color.rgb = 1.0 - (1.0 - min(color.rgb, vec3(1.0))) * (1.0 - min(shine, vec3(1.0)));
    gl_FragColor = color;
}
)";

// Colors. The order and the weights are the ones of the engine's last step, so that the same numbers look the same.
constexpr auto COLOUR = R"(
void main() {
    vec4 before = texture(g_Texture0, v_Place);
    vec3 color = before.rgb;
    float turn = u_Hue * 0.0174533;
    // hueRotate from the W3C's Filter Effects: https://www.w3.org/TR/filter-effects-1/#feColorMatrixElement
    vec3 grey = vec3(0.213, 0.715, 0.072);
    vec3 whole = color;
    color = vec3(dot(whole, grey)) + cos(turn) * (whole - vec3(dot(whole, grey)))
	+ sin(turn) * vec3(dot(whole, vec3(-0.213, -0.715, 0.928)), dot(whole, vec3(0.143, 0.140, -0.283)),
			   dot(whole, vec3(-0.787, 0.715, 0.072)));
    color = mix(vec3(dot(color, vec3(0.2126, 0.7152, 0.0722))), color, u_Saturation * 0.01);
    color = (color - 0.5) * u_Contrast * 0.01 + 0.5;
    color = clamp(color * u_Brightness * 0.01, 0.0, 1.0);
    // dark places stay dark and bright ones bright, and the color is in between
    float light = dot(color, vec3(0.2126, 0.7152, 0.0722));
    vec3 tinted = light < 0.5 ? u_Colour * 2.0 * light : mix(u_Colour, vec3(1.0), 2.0 * light - 1.0);
    color = mix(color, tinted, u_Tint * 0.01);
    gl_FragColor = vec4(mix(before.rgb, color, texture(g_Texture1, v_Place).r), before.a);
}
)";

// A body that breathes: it rises and sinks as a whole, in a shorter and a longer part. What is around it is stretched
// over a distance that is five times as long as the way, so nothing tears and nothing is folded, however hard the edge
// is that was painted. It comes to rest at the edges of the picture, because there is nothing behind them.
constexpr auto BREATHE = R"(
void main() {
    float wide = max(u_Strength * 0.01, 0.01) * 0.06;
    float soft = log2(max(1.0, wide * 0.3 * float(textureSize(g_Texture1, 0).x)));
    float all = 0.0, sum = 0.0, squares = 0.0;

    for (int i = 0; i < 28; i++) {
	float far = sqrt((float(i) + 0.5) / 28.0);
	float turn = float(i) * 2.399963;
	float share = 1.0 - 0.7 * far * far;
	float here = textureLod(g_Texture1, v_Place + vec2(cos(turn), sin(turn) * u_Shape) * far * wide, soft).r;
	all += share;
	sum += share * here;
	squares += share * here * here;
    }

    // all of it moves as far as it was painted, up to its edge, where half of the places around are painted
    float painted = min(squares / max(sum, 0.0001), 2.0 * sum / all);
    vec2 edge = min(v_Place, 1.0 - v_Place) * vec2(1.0, 1.0 / u_Shape) / wide;
    painted *= clamp(min(edge.x, edge.y), 0.0, 1.0);

    float time = g_Time * u_Speed * 0.0157;
    float breath = 0.5 - 0.5 * cos(time + 0.35 * sin(time));
    float angle = u_Direction * 0.0174533;
    vec2 way = vec2(cos(angle), -sin(angle) * u_Shape) * u_Strength * 0.01 * 0.012;

    gl_FragColor = texture(g_Texture0, v_Place - way * painted * breath);
}
)";

// Clouds, rivers and smoke: two copies of the picture move on and begin again in turn, each while it can't be seen.
// They begin at different times in different places, so the whole picture never does it at once. The change is short,
// because whatever is larger than the way seems to go back while it lasts. What comes from a
// place that wasn't painted is left out, so a river doesn't take its banks along.
constexpr auto FLOW = R"(
void main() {
    float painted = texture(g_Texture1, v_Place).r;
    vec4 still = texture(g_Texture0, v_Place);
    float angle = u_Direction * 0.0174533;
    float far = u_Distance * 0.002;
    vec2 way = vec2(cos(angle), -sin(angle) * u_Shape) * far * painted;
    vec2 place = vec2(v_Place.x, v_Place.y / u_Shape);
    float shift = 0.16 * sin(place.x * 11.0 + place.y * 7.0) + 0.14 * sin(place.y * 17.0 - place.x * 5.0 + 1.7);
    float turn = fract(g_Time * u_Speed * 0.0004 / far) + shift;
    vec4 color = vec4(0.0);
    float all = 0.0;

    for (int i = 0; i < 2; i++) {
	float phase = fract(turn + 0.5 * float(i));
	vec2 from = v_Place - way * (phase - 0.5);
	from = 1.0 - abs(1.0 - abs(from)); // the edge of the picture is a mirror
	float share = smoothstep(0.2, 0.8, 1.0 - abs(2.0 * phase - 1.0)) * smoothstep(0.02, 0.4, texture(g_Texture1, from).r);
	color += texture(g_Texture0, from) * share;
	all += share;
    }

    gl_FragColor = color + still * (1.0 - all);
}
)";

struct Setting {
    const char* name;
    double low;
    double high;
    double usual;
};
/** A color isn't a number, so it has no limits */
constexpr Setting COLOUR_SETTING = { "colour", 0, 0, 0 };
constexpr Setting STRENGTH = { "strength", 0, 100, 40 };
constexpr Setting SPEED = { "speed", 5, 400, 60 };
constexpr Setting DIRECTION = { "direction", 0, 360, 0 };

struct Kind {
    const char* name;
    const char* code;
    std::vector<Setting> settings;
    /** Whether it also needs smaller and softer versions of its mask */
    bool isSoft = false;

    [[nodiscard]] std::string shader () const {
	std::string result = EFFECT;

	for (const auto& setting : this->settings) {
	    std::string name = setting.name;
	    name.front () = static_cast<char> (std::toupper (name.front ()));
	    const std::string about = " u_" + name + R"(; // {"material":")" + setting.name + "\"";
	    result += std::string_view (setting.name) == COLOUR_SETTING.name
		? "uniform vec3" + about + R"(,"type":"color","default":"1 1 1"})" + "\n"
		: "uniform float" + about + ",\"default\":" + std::to_string (setting.usual) + "}\n";
	}

	return result + this->code;
    }
};

/** In the order of EFFECTS */
const std::vector<Kind>& kinds () {
    static const std::vector<Kind> all = {
	{ "sway", SWAY, { STRENGTH, SPEED, { "waves", 0.5, 10, 2 }, DIRECTION } },
	{ "waves", WAVES, { STRENGTH, SPEED, { "waves", 0.5, 10, 2 }, DIRECTION } },
	{ "glow", GLOW, { STRENGTH, SPEED, { "pulse", 0, 100, 70 }, { "spread", 0, 100, 40 }, COLOUR_SETTING }, true },
	{ "colour",
	  COLOUR,
	  { { "brightness", 0, 200, 100 },
	    { "contrast", 0, 200, 100 },
	    { "saturation", 0, 200, 100 },
	    { "hue", -180, 180, 0 },
	    { "tint", 0, 100, 0 },
	    COLOUR_SETTING } },
	{ "breathe", BREATHE, { STRENGTH, SPEED, DIRECTION }, true },
	{ "flow", FLOW, { SPEED, DIRECTION, { "distance", 10, 100, 40 } } },
    };
    return all;
}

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

/** One version of a picture, the next ones are always half as large */
struct Version {
    int width = 0;
    int height = 0;
    std::string_view data;
};

/** A file the way the texture loader knows it */
std::string texture (const TextureFormat format, const int kind, const std::vector<Version>& versions) {
    const auto& [width, height, all] = versions.front ();
    std::string result ("TEXV0005\0TEXI0001\0", 18);
    const auto add = [&result] (const std::initializer_list<std::int32_t> numbers) {
	for (const auto value : numbers) {
	    result.append (reinterpret_cast<const char*> (&value), sizeof (value));
	}
    };

    add ({ format, TextureFlags_ClampUVs, width, height, width, height, 0 });
    result.append ("TEXB0003\0", 9);
    add ({ 1, kind, static_cast<std::int32_t> (versions.size ()) });

    for (const auto& version : versions) {
	add ({ version.width, version.height, 0, 0, static_cast<std::int32_t> (version.data.size ()) });
	result.append (version.data);
    }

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

    return texture (TextureFormat_ARGB8888, png ? FIF_PNG : FIF_JPEG, { { width, height, data } });
}

/** @return What was painted as texture, one byte for each pixel, so that the editor can change parts of it */
std::string maskTexture (const std::string& name, const std::string& data, const bool isSoft) {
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

    std::vector<Version> versions
	= { { width, height, { reinterpret_cast<const char*> (grey.get ()), static_cast<std::size_t> (width) * height } } };
    std::list<std::string> made; // they stay where they are

    while (isSoft && (versions.back ().width > 1 || versions.back ().height > 1)) {
	const auto [wide, high, from] = versions.back ();
	const int newWide = std::max (1, wide / 2), newHigh = std::max (1, high / 2);
	auto& next = made.emplace_back ();
	next.reserve (static_cast<std::size_t> (newWide) * newHigh);

	// every pixel of the larger one counts, also the last of an odd number
	for (int y = 0; y < newHigh; y++) {
	    for (int x = 0; x < newWide; x++) {
		const int left = x * wide / newWide, right = std::max (left + 1, (x + 1) * wide / newWide);
		const int top = y * high / newHigh, bottom = std::max (top + 1, (y + 1) * high / newHigh);
		int sum = 0;

		for (int row = top; row < bottom; row++) {
		    for (int column = left; column < right; column++) {
			sum += static_cast<unsigned char> (from[static_cast<std::size_t> (row) * wide + column]);
		    }
		}

		next.push_back (static_cast<char> (sum / ((right - left) * (bottom - top))));
	    }
	}

	versions.push_back ({ newWide, newHigh, next });
    }

    return texture (TextureFormat_R8, FIF_UNKNOWN, versions);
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

/** @return The three parts from 0 to 1 */
std::string colour (const Json& data, const char* name, const std::string& where) {
    const auto value = text (data, name, where);

    if (value.size () != 7 || value.front () != '#'
	|| value.find_first_not_of ("0123456789abcdefABCDEF", 1) != std::string::npos) {
	wrong (where + ": " + name + " has to be a colour like #203040");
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

    for (const auto& kind : kinds ()) {
	files.add ("shaders/mural/" + std::string (kind.name) + ".vert", CORNERS);
	files.add ("shaders/mural/" + std::string (kind.name) + ".frag", kind.shader ());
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

	    if (!effect.is_object ()) {
		wrong (here + " has to be an object");
	    }

	    const auto wanted = text (effect, "kind", here);
	    const auto kind = std::ranges::find_if (kinds (), [&wanted] (const Kind& one) { return one.name == wanted; });

	    if (kind == kinds ().end ()) {
		wrong (here + " is of a kind this engine doesn't know");
	    }

	    std::set<std::string> known = { "name", "kind", "mask" };

	    for (const auto& setting : kind->settings) {
		known.emplace (setting.name);
	    }

	    onlyKnown (effect, here, known);

	    const auto mask = text (effect, "mask", here);
	    const auto called = name + "-" + std::to_string (number_);
	    const auto painted = called + "-mask-" + std::to_string (++masks);
	    Json values = { { "shape", wide / high } };

	    // the editor changes them while the wallpaper moves, the way options are changed
	    for (const auto& [setting, low, most, usual] : kind->settings) {
		const auto key = called + "-" + setting;
		const bool isColour = std::string_view (setting) == COLOUR_SETTING.name;
		const Json value = isColour ? Json (colour (effect, setting, here))
					    : Json (number (effect, setting, low, most, here));
		values[setting] = { { "user", key }, { "value", value } };
		properties[key] = isColour
		    ? Json { { "type", "color" }, { "text", key }, { "value", value } }
		    : Json { { "type", "slider" }, { "text", key },    { "min", low },
			     { "max", most },      { "value", value }, { "fraction", true } };
	    }

	    files.add (maskFile (index, number_), painted);
	    files.add (
		"materials/" + painted + ".tex", maskTexture (mask, readBeside (folder, mask, MOST_PICTURE_BYTES), kind->isSoft)
	    );
	    files.add ("materials/" + called + ".json", material (wanted, "normal", Json::array ({ nullptr, painted })));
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
		   { "clearcolor", made.contains ("background") ? colour (made, "background", "the scene") : "0 0 0" },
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
