#pragma once

#include <istream>
#include <vector>

namespace WallpaperEngine::Data::Utils {
/**
 * Everything in a file, in one go and without other copies of it. Models can have more than 50 MB
 *
 * @tparam T A type for bytes
 */
template <typename T> std::vector<T> readAll (std::istream& stream) {
    static_assert (sizeof (T) == 1);

    stream.seekg (0, std::ios::end);
    const std::streamoff size = stream.tellg ();
    stream.seekg (0, std::ios::beg);

    std::vector<T> result (size > 0 ? static_cast<size_t> (size) : 0);
    stream.read (reinterpret_cast<char*> (result.data ()), static_cast<std::streamsize> (result.size ()));
    result.resize (static_cast<size_t> (stream.gcount ()));
    return result;
}
} // namespace WallpaperEngine::Data::Utils
