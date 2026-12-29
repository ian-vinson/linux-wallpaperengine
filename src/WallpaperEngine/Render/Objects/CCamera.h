#pragma once

#include "WallpaperEngine/Render/CameraPaths.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Objects {
/** A camera placed in the scene. Scripts and timelines can move it. */
class CCamera final : public Scripting::ScriptableObject {
public:
    CCamera (Wallpapers::CScene& scene, const Data::Model::CameraObject& camera);

    /** Whether the scene is to be seen through it now */
    [[nodiscard]] bool isActive () const;
    /** Moves the scene's camera to where this one is */
    void apply ();

private:
    const Data::Model::CameraObject& m_camera;
    CameraPaths m_paths;
};
}
