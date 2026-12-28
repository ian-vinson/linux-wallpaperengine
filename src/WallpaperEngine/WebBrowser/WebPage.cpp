#include "WebPage.h"

#include <cctype>
#include <string_view>
#include <strings.h>

namespace WallpaperEngine::WebBrowser::WebPage {
std::string encodePath (const std::string& path) {
    constexpr auto digits = "0123456789ABCDEF";
    std::string result;

    for (const unsigned char c : path) {
	if (std::isalnum (c) != 0 || std::string_view ("/-_.!~*'()").find (static_cast<char> (c)) != std::string_view::npos) {
	    result += static_cast<char> (c);
	} else {
	    result += { '%', digits[c >> 4], digits[c & 15] };
	}
    }

    return result;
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

} // namespace WallpaperEngine::WebBrowser::WebPage
