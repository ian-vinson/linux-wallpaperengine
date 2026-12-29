#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Camera.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;

Camera::Camera (Wallpapers::CScene& scene, const SceneData::Camera& camera) :
    m_width (0), m_height (0), m_eye (camera.configuration.eye), m_camera (camera), m_scene (scene) {
    // get the lookat position
    // TODO: ENSURE THIS IS ONLY USED WHEN NOT DOING AN ORTOGRAPHIC CAMERA AS IT THROWS OFF POINTS
    this->m_lookat = glm::lookAt (this->getEye (), this->getCenter (), this->getUp ());

    this->m_sceneView = { this->getEye (), this->getCenter (), this->getUp () };
}

Camera::~Camera () = default;

const glm::vec3& Camera::getCenter () const { return this->m_camera.configuration.center; }

const glm::vec3& Camera::getEye () const { return this->m_eye; }

const glm::vec3& Camera::getUp () const { return this->m_camera.configuration.up; }

const glm::mat4& Camera::getProjection () const { return this->m_projection; }

const glm::mat4& Camera::getLookAt () const { return this->m_lookat; }

namespace {
/** Measured: flat scenes show this much to the front and to the back, whatever they say about their camera */
constexpr float FlatDepth = 2000.0f;
} // namespace

bool Camera::isOrthogonal () const { return this->m_isOrthogonal; }

Wallpapers::CScene& Camera::getScene () const { return this->m_scene; }

float Camera::getWidth () const { return this->m_width; }

float Camera::getHeight () const { return this->m_height; }

float Camera::getFov () const { return this->m_camera.projection.fov->value->getFloat (); }

float Camera::getNearZ () const { return this->m_camera.projection.nearz->value->getFloat (); }

float Camera::getFarZ () const { return this->m_camera.projection.farz->value->getFloat (); }

void Camera::setOrthogonalProjection (const float width, const float height) {
    this->m_width = width;
    this->m_height = height;

    this->m_projection = glm::ortho<float> (-width / 2.0, width / 2.0, -height / 2.0, height / 2.0, -FlatDepth, FlatDepth);
    this->m_projection = glm::translate (this->m_projection, this->getEye ());
    this->m_isOrthogonal = true;
    // the position stored in flat scenes has no effect
    this->m_sceneView = {};
}

void Camera::setPerspectiveProjection (const float width, const float height, const float fov, const float near, const float far) {
    this->m_width = width;
    this->m_height = height;
    const float aspect = width / height;
    // like flat scenes, this is drawn upside down and turned around when it goes to the screen
    this->m_projection = glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f))
	* glm::perspective (glm::radians (fov), aspect, near, far);
    this->m_isOrthogonal = false;
}

void Camera::setView (const glm::vec2& offset, float zoom) {
    if (!this->m_isOrthogonal) {
	return;
    }
    if (zoom <= 0.0f) {
	zoom = 1.0f;
    }
    // measured with scenes of our own, see docs/origin
    if (const float sceneZoom = this->m_camera.projection.zoom->value->getFloat (); sceneZoom > 0.0f) {
	zoom *= sceneZoom;
    }

    this->m_offset = offset + glm::vec2 (this->m_shake);
    const glm::vec2 half = glm::vec2 (this->m_width, this->m_height) / (2.0f * zoom);

    // the scene is drawn upside down, so up is negative here
    this->m_projection = glm::ortho<float> (-half.x, half.x, -half.y, half.y, -FlatDepth, FlatDepth);
    this->m_projection = glm::translate (this->m_projection, this->getEye () - glm::vec3 (this->m_offset.x, -this->m_offset.y, 0.0f));
}

void Camera::setView (const glm::mat4& world, const float fov) {
    if (this->m_isOrthogonal) {
	return;
    }

    // whatever it belongs to can be scaled, that must not change the picture
    glm::mat4 view (1.0f);
    for (int axis = 0; axis < 3; axis++) {
	view[axis] = glm::vec4 (glm::normalize (glm::vec3 (world[axis])), 0.0f);
    }
    view[3] = world[3] + glm::vec4 (this->m_shake, 0.0f);

    this->m_eye = glm::vec3 (view[3]);
    this->m_lookat = glm::inverse (view);
    this->setPerspectiveProjection (this->m_width, this->m_height, fov, this->getNearZ (), this->getFarZ ());
}

void Camera::setShake (const glm::vec3& shake) { this->m_shake = shake; }

void Camera::resetView () {
    const auto& [eye, center, up, zoom] = this->m_sceneView;
    const glm::mat4 view = glm::lookAt (eye, center, up);

    if (!this->m_isOrthogonal) {
	this->setView (glm::inverse (view), this->getFov ());
	return;
    }

    this->setView (glm::vec2 (0.0f), zoom);

    // scripts count from the lower left corner and upwards, this is drawn from the middle and upside down
    const glm::vec3 middle (this->m_width / 2.0f, this->m_height / 2.0f, 0.0f);
    const glm::mat4 toScreen
	= glm::translate (glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f)), -middle);
    const glm::mat4 stored = glm::translate (glm::mat4 (1.0f), this->getEye ());
    this->m_projection
	= this->m_projection * glm::inverse (stored) * toScreen * view * glm::inverse (toScreen) * stored;
}

const glm::vec2& Camera::getOffset () const { return this->m_offset; }

const SceneView& Camera::getSceneView () const { return this->m_sceneView; }

void Camera::setSceneView (const SceneView& view) { this->m_sceneView = view; }
