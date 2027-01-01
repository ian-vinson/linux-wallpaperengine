#include "PreparedShaders.h"

using namespace WallpaperEngine::Render::Shaders;

PreparedShaders& PreparedShaders::get () {
    // never cleaned up, wallpapers can let go of theirs at the very end of the program
    static auto* instance = new PreparedShaders ();

    return *instance;
}

std::shared_ptr<const PreparedShaders::Result>
PreparedShaders::find (Key key, const std::function<Result ()>& prepare) {
    if (const auto known = this->m_known.find (key); known != this->m_known.end ()) {
	return known->second.lock ();
    }

    auto result = std::make_unique<const Result> (prepare ());
    const auto place = this->m_known.emplace (std::move (key), std::weak_ptr<const Result> ()).first;
    const std::shared_ptr<const Result> shared (result.release (), [this, place] (const Result* old) {
	this->m_known.erase (place);
	delete old;
    });

    place->second = shared;
    return shared;
}

size_t PreparedShaders::size () const { return this->m_known.size (); }
