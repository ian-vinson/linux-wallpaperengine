#include "WebPage.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <ranges>
#include <vector>

#include <stb_image.h>
#include <strings.h>

using namespace WallpaperEngine::Media;

namespace WallpaperEngine::WebBrowser::WebPage {
// Everything in here that isn't __mural is part of Wallpaper Engine's documented interface for web pages:
// https://docs.wallpaperengine.io/en/web/overview.html
const char* const SCRIPT = R"js((function () {
const w = window;
// a mistake in one function of the page must not keep the others from being called
const call = (self, f, args) => {
    if (typeof f !== "function") return;
    try { f.apply(self, args); } catch (e) { setTimeout(() => { throw e; }); }
};
const listeners = {}, state = { Status: { enabled: true } }, files = {}, queues = {};
let audio = null;
Object.defineProperty(w, "__mural", { value: {
    send(name, ...args) { const l = w.wallpaperPropertyListener; if (l) call(l, l[name], args); },
    media(events) {
	for (const k in events) { state[k] = events[k]; call(w, listeners[k], [{ ...events[k] }]); }
    },
    audio(values) { if (audio) call(w, audio, [values]); },
    files(name, now) {
	const old = files[name] || [];
	files[name] = now;
	delete queues[name];
	if (old.length) this.send("userDirectoryFilesRemoved", name, old.map(f => f.url));
	if (now.length) this.send("userDirectoryFilesAddedOrChanged", name, now.map(f => f.url));
    }
} });
w.wallpaperMediaIntegration = { PLAYBACK_STOPPED: 0, PLAYBACK_PLAYING: 1, PLAYBACK_PAUSED: 2 };
for (const k of ["Status", "Properties", "Thumbnail", "Playback", "Timeline"]) {
    w["wallpaperRegisterMedia" + k + "Listener"] = f => {
	listeners[k] = f;
	setTimeout(() => { if (state[k] && listeners[k] === f) call(w, f, [{ ...state[k] }]); });
    };
}
w.wallpaperRegisterAudioListener = f => { audio = f; };
w.wallpaperGetUtilities = () => ({ isScreensaver: () => false, isWallpaper: () => true });
// every file once in a random order, then again
w.wallpaperRequestRandomFileForProperty = (name, f) => setTimeout(() => {
    const all = files[name] || [];
    let q = queues[name];
    if (!q || !q.left.length) {
	q = { left: [...all], last: q && q.last };
	for (let i = q.left.length - 1; i > 0; i--) {
	    const j = Math.floor(Math.random() * (i + 1));
	    [q.left[i], q.left[j]] = [q.left[j], q.left[i]];
	}
	if (q.left.length > 1 && q.left[q.left.length - 1] === q.last) q.left.unshift(q.left.pop());
	queues[name] = q;
    }
    q.last = q.left.pop();
    call(w, f, [name, q.last ? q.last.path : ""]);
});
})();)js";

std::string encodePath (const std::string& path) {
    constexpr auto digits = "0123456789ABCDEF";
    std::string result;

    for (const unsigned char c : path) {
	if (std::isalnum (c) != 0
	    || std::string_view ("/-_.!~*'()").find (static_cast<char> (c)) != std::string_view::npos) {
	    result += static_cast<char> (c);
	} else {
	    result += { '%', digits[c >> 4], digits[c & 15] };
	}
    }

    return result;
}

std::string language (const std::string& locale) {
    std::string name = locale.substr (0, locale.find_first_of (".@"));
    std::ranges::transform (name, name.begin (), [] (const unsigned char c) {
	return c == '_' ? '-' : static_cast<char> (std::tolower (c));
    });

    if (name.empty () || name == "c" || name == "posix") {
	return "en-us";
    }
    if (name.starts_with ("zh")) {
	return name == "zh-tw" || name == "zh-hk" || name == "zh-mo" || name.starts_with ("zh-hant") ? "zh-cht"
												     : "zh-chs";
    }

    return name.find ('-') != std::string::npos ? name : name + "-" + (name == "en" ? "us" : name);
}

std::optional<std::filesystem::path>
findIgnoringCase (const std::filesystem::path& folder, const std::filesystem::path& file) {
    std::filesystem::path found;
    std::error_code error;

    for (const auto& part : file.lexically_normal ()) {
	if (part.empty () || part == "/" || part == ".") {
	    continue;
	}
	if (part == "..") {
	    return std::nullopt;
	}
	if (std::filesystem::exists (folder / found / part, error)) {
	    found /= part;
	    continue;
	}

	auto it = std::filesystem::directory_iterator (folder / found, error);
	for (; !error && it != std::filesystem::directory_iterator (); it.increment (error)) {
	    if (strcasecmp (it->path ().filename ().c_str (), part.c_str ()) == 0) {
		break;
	    }
	}
	if (error || it == std::filesystem::directory_iterator ()) {
	    return std::nullopt;
	}
	found /= it->path ().filename ();
    }

    return found.empty () ? std::nullopt : std::optional (found);
}

std::optional<std::filesystem::path> findFile (const std::filesystem::path& folder, const std::filesystem::path& file) {
    const auto name = findIgnoringCase (folder, file);

    if (!name.has_value ()) {
	return std::nullopt;
    }

    std::error_code error;
    const auto root = std::filesystem::canonical (folder, error);
    const auto found = error ? std::filesystem::path () : std::filesystem::canonical (root / *name, error);

    if (error || !std::filesystem::is_regular_file (found, error)
	|| std::ranges::mismatch (root, found).in1 != root.end ()) {
	return std::nullopt;
    }

    return found;
}

nlohmann::json mediaEvents (const MediaSource::MediaInfo& media, const std::optional<MediaSource::MediaInfo>& last) {
    const auto properties = [] (const MediaSource::MediaInfo& info) {
	return nlohmann::json { { "title", info.title },
				{ "artist", info.artist },
				{ "subTitle", "" },
				{ "albumTitle", info.album },
				{ "albumArtist", info.albumArtist.empty () ? info.artist : info.albumArtist },
				{ "genres", info.genres },
				{ "contentType", info.title.empty () ? "" : "music" } };
    };
    const auto playback
	= [] (const MediaSource::MediaInfo& info) { return nlohmann::json { { "state", info.playbackState } }; };
    const auto timeline = [] (const MediaSource::MediaInfo& info) {
	// players give microseconds, pages get whole seconds
	return nlohmann::json { { "position", std::llround (info.position / 1e6) },
				{ "duration", std::llround (info.duration / 1e6) } };
    };
    nlohmann::json events = nlohmann::json::object ();
    const auto add = [&] (const char* name, const auto& read) {
	if (const auto now = read (media); !last.has_value () || read (*last) != now) {
	    events[name] = now;
	}
    };

    add ("Properties", properties);
    add ("Playback", playback);
    add ("Timeline", timeline);

    return events;
}

namespace {
    using Color = std::array<int, 3>;

    std::string hex (const Color& color) {
	char text[8];
	std::snprintf (text, sizeof (text), "#%02X%02X%02X", color[0], color[1], color[2]);
	return text;
    }

    int brightness (const Color& c) { return (c[0] * 299 + c[1] * 587 + c[2] * 114) / 1000; }

    int difference (const Color& a, const Color& b) {
	return std::abs (a[0] - b[0]) + std::abs (a[1] - b[1]) + std::abs (a[2] - b[2]);
    }

    /** @return The three most common colors that aren't too similar. How Wallpaper Engine picks them isn't documented
     */
    std::array<Color, 3> commonColors (const unsigned char* pixels, const int count) {
	std::map<int, std::pair<int, std::array<long, 3>>> groups;

	for (int i = 0; i < count; i++) {
	    const auto* p = pixels + i * 3;
	    auto& [size, sum] = groups[(p[0] >> 5) << 6 | (p[1] >> 5) << 3 | p[2] >> 5];
	    size++;
	    for (int c = 0; c < 3; c++) {
		sum[c] += p[c];
	    }
	}

	std::vector<std::pair<int, Color>> sorted;
	for (const auto& [size, sum] : groups | std::views::values) {
	    const auto mean = [&] (const int c) { return static_cast<int> (sum[c] / size); };
	    sorted.emplace_back (size, Color { mean (0), mean (1), mean (2) });
	}
	std::ranges::sort (sorted, std::greater ());

	std::vector<Color> chosen;
	for (const auto& color : sorted | std::views::values) {
	    if (chosen.size () < 3
		&& std::ranges::all_of (chosen, [&] (const auto& other) { return difference (color, other) >= 96; })) {
		chosen.push_back (color);
	    }
	}
	while (chosen.size () < 3) {
	    chosen.push_back (chosen.empty () ? Color {} : chosen.back ());
	}

	return { chosen[0], chosen[1], chosen[2] };
    }

    std::string base64 (const std::vector<unsigned char>& data) {
	constexpr auto letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string result;

	for (std::size_t i = 0; i < data.size (); i += 3) {
	    const unsigned bits = data[i] << 16 | (i + 1 < data.size () ? data[i + 1] << 8 : 0)
		| (i + 2 < data.size () ? data[i + 2] : 0);
	    result += letters[bits >> 18];
	    result += letters[bits >> 12 & 63];
	    result += i + 1 < data.size () ? letters[bits >> 6 & 63] : '=';
	    result += i + 2 < data.size () ? letters[bits & 63] : '=';
	}

	return result;
    }

    std::string decode (const std::string& url) {
	std::string result;

	for (std::size_t i = 0; i < url.size (); i++) {
	    if (url[i] == '%' && i + 2 < url.size () && std::isxdigit (static_cast<unsigned char> (url[i + 1])) != 0
		&& std::isxdigit (static_cast<unsigned char> (url[i + 2])) != 0) {
		result += static_cast<char> (std::stoi (url.substr (i + 1, 2), nullptr, 16));
		i += 2;
	    } else {
		result += url[i];
	    }
	}

	return result;
    }
} // namespace

nlohmann::json thumbnailEvent (const std::optional<std::string>& url) {
    constexpr std::uintmax_t MAX_SIZE = 16 * 1024 * 1024;
    nlohmann::json event = { { "thumbnail", "data:image/png;base64," },
			     { "primaryColor", "#000000" },
			     { "secondaryColor", "#000000" },
			     { "tertiaryColor", "#000000" },
			     { "textColor", "#000000" },
			     { "highContrastColor", "#000000" } };

    if (!url.has_value () || url->empty ()) {
	return event;
    }
    if (url->starts_with ("https://") || url->starts_with ("http://")) {
	// pages only show it, so the address does as well. The colors stay unknown
	event["thumbnail"] = *url;
	event["textColor"] = event["highContrastColor"] = "#FFFFFF";
	return event;
    }
    if (!url->starts_with ("file://")) {
	return event;
    }

    const std::filesystem::path path = decode (url->substr (7));
    std::error_code error;
    if (!std::filesystem::is_regular_file (path, error) || std::filesystem::file_size (path, error) > MAX_SIZE) {
	return event;
    }

    std::ifstream file (path, std::ios::binary);
    const std::vector<unsigned char> data (std::istreambuf_iterator<char> (file), {});
    int width = 0, height = 0, channels = 0;
    auto* pixels = stbi_load_from_memory (data.data (), static_cast<int> (data.size ()), &width, &height, &channels, 3);

    if (pixels == nullptr) {
	return event;
    }

    const auto [primary, secondary, tertiary] = commonColors (pixels, width * height);
    stbi_image_free (pixels);

    const Color contrast = brightness (primary) < 128 ? Color { 255, 255, 255 } : Color { 0, 0, 0 };
    // one of the picture's own colors, if it can be read on the first one
    const auto readable = [&] (const Color& c) { return std::abs (brightness (c) - brightness (primary)) >= 110; };
    const Color text = readable (secondary) ? secondary : readable (tertiary) ? tertiary : contrast;

    event["thumbnail"] = std::string ("data:image/") + (data[0] == 0xFF ? "jpeg" : "png") + ";base64," + base64 (data);
    event["primaryColor"] = hex (primary);
    event["secondaryColor"] = hex (secondary);
    event["tertiaryColor"] = hex (tertiary);
    event["textColor"] = hex (text);
    event["highContrastColor"] = hex (contrast);

    return event;
}

bool isBlank (const void* pixels, const int width, const int height) {
    const auto* bytes = static_cast<const char*> (pixels);
    const std::size_t size = static_cast<std::size_t> (std::max (width, 0)) * std::max (height, 0) * 4;

    // all the same if every pixel is like the one after it
    return size <= 4 || std::memcmp (bytes, bytes + 4, size - 4) == 0;
}
} // namespace WallpaperEngine::WebBrowser::WebPage
