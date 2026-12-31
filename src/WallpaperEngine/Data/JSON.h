#pragma once

#include "Builders/ColorBuilder.h"

#include <glm/detail/qualifier.hpp>
#include <glm/detail/type_vec1.hpp>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include "WallpaperEngine/Data/Builders/UserSettingBuilder.h"
#include "WallpaperEngine/Data/Builders/VectorBuilder.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Data/Utils/SFINAE.h"
#include "WallpaperEngine/Logging/Log.h"

namespace WallpaperEngine::Data::JSON {
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Utils::SFINAE;

class JsonExtensions;

using JSON = nlohmann::basic_json<
    std::map, std::vector, std::string, bool, std::int64_t, std::uint64_t, double, std::allocator,
    nlohmann::adl_serializer, std::vector<std::uint8_t>, JsonExtensions>;

/**
 * Small extensions class that is used as base class of nlohmann's implementation.
 *
 * Provides shorthand methods to reduce the amount of handling required for specific situations
 * (mainly throwing readable exceptions when a value is missing, optional/default values, user settings...)
 */
class JsonExtensions {
public:
    using base_type = JSON;

    template <typename T, typename std::enable_if_t<is_glm_vec<T>::value, int> = 0> [[nodiscard]] T get () const {
	constexpr int length = GlmVecTraits<T>::length;
	constexpr glm::qualifier qualifier = GlmVecTraits<T>::qualifier;

	// call the specialized version of the function
	return get<length, typename GlmVecTraits<T>::type, qualifier> ();
    }
    template <int length, typename type, glm::qualifier qualifier>
    [[nodiscard]] glm::vec<length, type, qualifier> get () const {
	const auto& base = this->base ();

	// Wallpaper Engine writes vectors as "x y z" strings, but it is not consistent about it:
	// the same field can come through as a bare scalar (padding: 32 vs padding: "32.0 32.0"),
	// which means the same value on every component. Accept both instead of throwing.
	if (base.is_number ()) {
	    return glm::vec<length, type, qualifier> (base.get<type> ());
	}

	return VectorBuilder::parse<length, type, qualifier> (base.get<std::string> ());
    }
    [[nodiscard]] Model::Color get () const { return ColorBuilder::parse (this->base ().get<std::string> ()); }
    [[nodiscard]] base_type require (const std::string& key, const std::string& message) const {
	auto base = this->base ();
	const auto it = base.find (key);

	if (it == base.end ()) {
	    sLog.exception (message, ". Contents: ", base.dump ());
	}

	return *it;
    }
    template <typename T> [[nodiscard]] T require (const std::string& key, const std::string& message) const {
	auto base = this->base ();
	const auto it = base.find (key);

	if (it == base.end ()) {
	    sLog.exception (message, ". Contents: ", base.dump ());
	}

	return (*it);
    }
    [[nodiscard]] std::optional<base_type> optional (const std::string& key) const noexcept {
	auto base = this->base ();
	const auto it = base.find (key);
	auto result = std::optional<base_type> {};

	if (it != base.end () && !it->is_null ()) {
	    result.emplace (*it);
	}

	return result;
    }
    // Coerces obviously-intended values that don't exactly match the requested type (a "bool"
    // property authored as 0/1, a string-typed field authored as true/false or a bare number) —
    // this is the one place practically every property parser (color/bool/slider/text/file/...)
    // ultimately routes through, so fixing it here covers all of them at once. Returns false if
    // there's no sensible interpretation, leaving the caller to fall back to a default.
    template <typename T> [[nodiscard]] static bool coerce (const base_type& value, T& out) noexcept {
	if constexpr (std::is_same_v<T, bool>) {
	    if (value.is_number ()) {
		out = value.template get<double> () != 0.0;
		return true;
	    }
	} else if constexpr (std::is_same_v<T, std::string>) {
	    if (value.is_boolean ()) {
		out = value.template get<bool> () ? "true" : "false";
		return true;
	    }
	    if (value.is_number ()) {
		out = value.dump ();
		return true;
	    }
	}

	return false;
    }

    template <typename T> [[nodiscard]] std::optional<T> optional (const std::string& key) const noexcept {
	auto base = this->base ();
	const auto it = base.find (key);

	if (it == base.end () || it->is_null ()) {
	    return std::nullopt;
	}

	try {
	    // static_cast (rather than .get<T>()) so this goes through exactly the same
	    // conversion path (including the custom operator T()/glm-vector overloads below)
	    // that a plain `return (*it);` would have used.
	    return static_cast<T> (*it);
	} catch (const nlohmann::json::exception& e) {
	    T coerced {};

	    if (coerce (*it, coerced)) {
		return coerced;
	    }

	    sLog.error (
		"Property '", key, "' has an unexpected value type (", it->type_name (), "), ignoring: ", e.what ()
	    );

	    return std::nullopt;
	}
    }
    template <typename T> [[nodiscard]] T optional (const std::string& key, T defaultValue) const noexcept {
	auto base = this->base ();
	const auto it = base.find (key);

	if (it == base.end () || it->is_null ()) {
	    return defaultValue;
	}

	try {
	    // static_cast (rather than .get<T>()) so this goes through exactly the same
	    // conversion path (including the custom operator T()/glm-vector overloads below)
	    // that a plain `return (*it);` would have used.
	    return static_cast<T> (*it);
	} catch (const nlohmann::json::exception& e) {
	    T coerced {};

	    if (coerce (*it, coerced)) {
		return coerced;
	    }

	    sLog.error (
		"Property '", key, "' has an unexpected value type (", it->type_name (),
		"), using default value instead: ", e.what ()
	    );

	    return defaultValue;
	}
    }
    [[nodiscard]] UserSettingUniquePtr user (const std::string& key, const Properties& properties) const;
    template <typename T>
    [[nodiscard]] UserSettingUniquePtr
    user (const std::string& key, const Properties& properties, T defaultValue) const {
	static_assert (std::is_same_v<T, Color> == false, "Use color() for color properties");
	const auto value = this->optional (key);

	if (!value.has_value ()) {
	    return UserSettingBuilder::fromValue<T> (defaultValue);
	}

	// performs a second lookup, but handles the actual call to UserSettingParser outside of this header
	// this resolving the include loop
	return this->user (key, properties);
    }
    [[nodiscard]] UserSettingUniquePtr color (const std::string& key, const Properties& properties) const;
    [[nodiscard]] UserSettingUniquePtr
    color (const std::string& key, const Properties& properties, Color defaultValue) const {
	const auto value = this->optional (key);

	if (!value.has_value ()) {
	    return UserSettingBuilder::fromValue<Color> (defaultValue);
	}

	// performs a second lookup, but handles the actual call to UserSettingParser outside of this header
	// this resolving the include loop
	return this->color (key, properties);
    }

    template <int length, typename type, glm::qualifier qualifier> operator glm::vec<length, type, qualifier> () const {
	return get<length, type, qualifier> ();
    }
    template <typename T, typename std::enable_if_t<is_glm_vec<T>::value> = 0> operator T () const {
	constexpr int length = GlmVecTraits<T>::length;
	constexpr glm::qualifier qualifier = GlmVecTraits<T>::qualifier;

	// call the specialized version of the function
	return operator glm::vec<length, typename GlmVecTraits<T>::type, qualifier> ();
    }

private:
    /**
     * @return The base json object to be used by the extension methods
     */
    [[nodiscard]] const base_type& base () const { return *static_cast<const base_type*> (this); }
};

/**
 * Parses WE content JSON, tolerating trailing commas before a closing ']'/'}' and numbers that start with 0 --
 * nlohmann::json has no built-in flag for this (only allow_exceptions/ignore_comments), and real-world bundled
 * Wallpaper Engine content (including the engine's own stock effects, not just workshop content)
 * ships with them. Strict parsing is tried first; the lenient retry only kicks in on a parse
 * failure, and only actually returns successfully if one of these two was what's wrong --
 * any other malformed JSON still throws the original error unchanged.
 */
[[nodiscard]] JSON parseLenient (const std::string& text);

} // namespace WallpaperEngine::Data::JSON
