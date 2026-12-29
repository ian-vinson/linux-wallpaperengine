#pragma once

#include "WallpaperEngine/Render/Lights.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Objects {
/** Shines on layers and models with lighting. Nothing of it can be seen itself. */
class CLight final : public Scripting::ScriptableObject {
public:
    CLight (Wallpapers::CScene& scene, const Data::Model::LightObject& light);

    /** Adds the light the way it is now, unless it's hidden */
    void collect (Lights& lights) const;

private:
    const Data::Model::LightObject& m_light;
};
}
