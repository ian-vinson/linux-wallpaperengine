#include "CCamera.h"

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Render/Camera.h"

using namespace WallpaperEngine::Render::Objects;

CCamera::CCamera (Wallpapers::CScene& scene, const Data::Model::CameraObject& camera) :
    CObject (scene, camera), ScriptableObject (scene, camera), m_camera (camera) {
    this->registerProperty ("zoom", *camera.zoom->value);
    this->registerProperty ("fov", *camera.fov->value);
}

bool CCamera::isActive () const {
    return this->m_camera.groupVisible->value->getBool () && this->ancestorsVisible (this->m_camera);
}

void CCamera::apply () const {
    auto& camera = this->getScene ().getCamera ();

    if (camera.isOrthogonal ()) {
	camera.setView (
	    glm::vec2 (this->resolveTransform (this->m_camera).origin), this->m_camera.zoom->value->getFloat ()
	);
    } else {
	camera.setView (this->worldMatrix (this->m_camera), this->m_camera.fov->value->getFloat ());
    }
}
