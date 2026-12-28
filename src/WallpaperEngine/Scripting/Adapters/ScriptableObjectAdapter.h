#pragma once

#include "ObjectAdapter.h"

#include <map>

namespace WallpaperEngine::Scripting::Adapters {
/** Makes the layers scripts get. They always get the same object for a layer, and can keep things of their own in it */
class ScriptableObjectAdapter : public ObjectAdapter {
public:
    explicit ScriptableObjectAdapter (ScriptEngine& engine);

    JSValue instantiate (ScriptableObject& object) override;
    JSValue instantiate (Data::Model::DynamicValue& value) override;

    /** Drops the object of a layer that is about to go. Scripts that still have it find nothing in it from then on */
    void forget (int id);
    /** Has to be called before the context goes */
    void releaseBeforeRuntimeShutdown ();

    /**
     * Unwraps an ILayer JSValue (as returned by instantiate()) back into its underlying
     * ScriptableObject, or nullptr if the value is not a valid ILayer instance.
     */
    static ScriptableObject* extract (JSValueConst value);

private:
    JSValue getPrototype (const ScriptableObject& object);

    /** By the kind of layer, scripts find different things on each */
    std::map<int, JSValue> m_prototypes;
    std::map<int, JSValue> m_layers;
};
}
