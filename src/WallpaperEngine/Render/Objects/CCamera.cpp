#include "CCamera.h"

#include <glm/gtc/matrix_transform.hpp>
#include <random>

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Render/Camera.h"

using namespace WallpaperEngine::Render::Objects;

extern float g_Time;
extern float g_TimeLast;

CCamera::CCamera (Wallpapers::CScene& scene, const Data::Model::CameraObject& camera) :
    CObject (scene, camera), ScriptableObject (scene, camera), m_camera (camera),
    m_paths (camera.paths, std::random_device {} ()) {
    this->registerProperty ("zoom", *camera.zoom->value);
    this->registerProperty ("fov", *camera.fov->value);
}

bool CCamera::isActive () const {
    return this->m_camera.groupVisible->value->getBool () && this->ancestorsVisible (this->m_camera);
}

void CCamera::apply () {
    auto& camera = this->getScene ().getCamera ();

    if (camera.isOrthogonal ()) {
	camera.setView (
	    glm::vec2 (this->resolveTransform (this->m_camera).origin), this->m_camera.zoom->value->getFloat ()
	);
    } else if (!this->m_paths.isEmpty ()) {
	const bool wasFinished = this->m_paths.isFinished ();
	this->m_paths.advance (static_cast<double> (g_Time - g_TimeLast));
	// scripts can switch it on again, it's still at the end then
	if (!wasFinished && this->m_paths.isFinished () && this->m_camera.paths.disableAfterwards) {
	    this->m_camera.groupVisible->value->update (false, Data::Model::DynamicValue::UpdateSource::Script);
	}

	const auto view = this->m_paths.getView ();
	// measured: the place of the camera itself doesn't count, only what it belongs to
	camera.setView (
	    this->parentMatrix (this->m_camera) * glm::inverse (glm::lookAt (view.eye, view.center, view.up)),
	    view.fov > 0.0f ? view.fov : this->m_camera.fov->value->getFloat ()
	);
    } else {
	camera.setView (this->worldMatrix (this->m_camera), this->m_camera.fov->value->getFloat ());
    }
}
