#pragma once

#include "WallpaperEngine/Render/Lights.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Objects {
/** Shines on layers and models with lighting. It can only be seen itself if it has beams */
class CLight final : public Scripting::ScriptableObject {
public:
    CLight (Wallpapers::CScene& scene, const Data::Model::LightObject& light);

    /** Adds the light the way it is now, unless it's hidden */
    void collect (Lights& lights) const;
    /** Draws the beams, in the place the light has between the layers */
    void render () override;

private:
    [[nodiscard]] bool isShown () const;
    [[nodiscard]] LightState readState () const;

    const Data::Model::LightObject& m_light;
};
}
