#pragma once

#include "WallpaperEngine/Data/Model/Types.h"

#include <array>
#include <quickjs.h>

namespace WallpaperEngine::Scripting {
class ScriptEngine;
}

namespace WallpaperEngine::Scripting::Adapters {
/** Makes the vectors that scripts get, instances of the classes in builtins.js */
template <int components> class VectorAdapter {
public:
    explicit VectorAdapter (ScriptEngine& engine);

    /** @return A new vector with the values of the source, a change to it changes nothing else */
    JSValue instantiate (const Data::Model::DynamicValue& source);
    /** @return A new vector of zeros */
    JSValue instantiate ();

    /** Has to be called after the classes were defined */
    void loadClass ();
    /** Has to be called before the context goes */
    void releaseBeforeRuntimeShutdown ();

private:
    JSValue create (const std::array<double, components>& values);

    ScriptEngine& m_engine;
    JSValue m_prototype = JS_UNDEFINED;
};
}
