#include "VectorAdapter.h"

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

#include <string>

using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Scripting::Adapters;

static constexpr std::array COMPONENTS { "x", "y", "z", "w" };

template <int components> VectorAdapter<components>::VectorAdapter (ScriptEngine& engine) : m_engine (engine) { }

template <int components> void VectorAdapter<components>::loadClass () {
    JSContext* ctx = this->m_engine.getContext ();
    const JSValue global = JS_GetGlobalObject (ctx);
    const JSValue constructor = JS_GetPropertyStr (ctx, global, ("Vec" + std::to_string (components)).c_str ());

    this->m_prototype = JS_GetPropertyStr (ctx, constructor, "prototype");

    JS_FreeValue (ctx, constructor);
    JS_FreeValue (ctx, global);
}

template <int components> void VectorAdapter<components>::releaseBeforeRuntimeShutdown () {
    JS_FreeValue (this->m_engine.getContext (), this->m_prototype);
    this->m_prototype = JS_UNDEFINED;
}

template <int components> JSValue VectorAdapter<components>::instantiate (const DynamicValue& source) {
    std::array<double, components> values {};

    for (int i = 0; i < components; i++) {
	if constexpr (components == 2) {
	    values[i] = source.getVec2 ()[i];
	} else if constexpr (components == 3) {
	    values[i] = source.getVec3 ()[i];
	} else {
	    values[i] = source.getVec4 ()[i];
	}
    }

    return this->create (values);
}

template <int components> JSValue VectorAdapter<components>::instantiate () { return this->create ({}); }

template <int components> JSValue VectorAdapter<components>::create (const std::array<double, components>& values) {
    JSContext* ctx = this->m_engine.getContext ();
    const JSValue result = JS_NewObjectProto (ctx, this->m_prototype);

    for (int i = 0; i < components; i++) {
	JS_DefinePropertyValueStr (ctx, result, COMPONENTS[i], JS_NewFloat64 (ctx, values[i]), JS_PROP_C_W_E);
    }

    return result;
}

namespace WallpaperEngine::Scripting::Adapters {
template class VectorAdapter<2>;
template class VectorAdapter<3>;
template class VectorAdapter<4>;
}
