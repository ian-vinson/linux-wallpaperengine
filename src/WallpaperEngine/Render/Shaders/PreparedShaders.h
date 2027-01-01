#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "WallpaperEngine/Data/Model/Types.h"

namespace WallpaperEngine::Render::Shaders {
/**
 * Shaders that are ready for OpenGL. Preparing one takes longer than everything else a pass does, and scenes use the
 * same ones for hundreds of them. Each is only prepared once, and forgotten when the last pass that uses it is gone.
 */
class PreparedShaders {
public:
    /** Everything the result depends on. Both stages belong together, as they change each other */
    struct Key {
	/** The name is part of the result */
	std::string file;
	/** The code of both stages, with all the files they include and the options of the material and the textures */
	std::string vertex;
	std::string fragment;
	/** The options by where they are from, since some parts only look at one of them */
	Data::Model::ComboMap combos;
	Data::Model::ComboMap overrideCombos;
	/** For drivers that don't accept the usual result */
	bool alternative = false;

	auto operator<=> (const Key&) const = default;
    };

    /** The vertex and the fragment shader */
    using Result = std::pair<std::string, std::string>;

    static PreparedShaders& get ();

    /**
     * @param prepare Called if nobody has this one. What it throws is passed on, and nothing is kept then
     *
     * @return Has to be held as long as others should find it
     */
    [[nodiscard]] std::shared_ptr<const Result> find (Key key, const std::function<Result ()>& prepare);

    /** @return How many there are right now */
    [[nodiscard]] size_t size () const;

private:
    std::map<Key, std::weak_ptr<const Result>> m_known = {};
};
} // namespace WallpaperEngine::Render::Shaders
