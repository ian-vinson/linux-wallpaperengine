#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Camera.h"

#include <algorithm>
#include <cmath>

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

const glm::mat4& Camera::getSceneProjection () const {
    return this->m_projections.empty () ? this->m_projection : this->m_projections.front ();
}

void Camera::pushPicture (const glm::mat4& place) {
    // how near things are stays the same, or those in front of the layer would be cut off
    glm::mat4 flat = place;
    for (int column = 0; column < 4; column++) {
	flat[column].z = column == 2 ? 1.0f : 0.0f;
    }
    this->m_projections.push_back (this->m_projection);
    this->m_projection = flat * this->m_projection;
}

void Camera::popPicture () {
    this->m_projection = this->m_projections.back ();
    this->m_projections.pop_back ();
}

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

    this->m_projection
	= glm::ortho<float> (-width / 2.0, width / 2.0, -height / 2.0, height / 2.0, -FlatDepth, FlatDepth);
    this->m_projection = glm::translate (this->m_projection, this->getEye ());
    this->m_isOrthogonal = true;
    // the position stored in flat scenes has no effect
    this->m_sceneView = {};
}

void Camera::setPerspectiveProjection (
    const float width, const float height, const float fov, const float near, const float far
) {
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

    this->m_zoom = zoom;
    this->m_offset = offset + glm::vec2 (this->m_shake);
    const glm::vec2 half = glm::vec2 (this->m_width, this->m_height) / (2.0f * zoom);

    // the scene is drawn upside down, so up is negative here
    this->m_projection = glm::ortho<float> (-half.x, half.x, -half.y, half.y, -FlatDepth, FlatDepth);
    this->m_projection
	= glm::translate (this->m_projection, this->getEye () - glm::vec3 (this->m_offset.x, -this->m_offset.y, 0.0f));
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
    const glm::mat4 toScreen = glm::translate (glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f)), -middle);
    const glm::mat4 stored = glm::translate (glm::mat4 (1.0f), this->getEye ());
    this->m_projection
	= this->m_projection * glm::inverse (stored) * toScreen * view * glm::inverse (toScreen) * stored;
}

float Camera::getPerspectiveDistance () const {
    const float fov = this->m_scene.getScene ().camera.projection.perspectiveOverrideFov;

    if (fov <= 0.0f || fov >= 180.0f) {
	return 0.0f;
    }

    // measured: it's the part on the screen that has this field of view
    return this->m_visibleHeight * this->m_height / (2.0f * this->m_zoom * std::tan (glm::radians (fov) / 2.0f));
}

glm::mat4 Camera::getPerspectiveView () const {
    glm::mat4 view = this->m_projection * this->m_lookat;

    if (const float distance = this->getPerspectiveDistance (); distance > 0.0f) {
	// measured: seen from the eye, the limits of the scene don't count
	const float fov = this->m_scene.getScene ().camera.projection.perspectiveOverrideFov;
	view = Camera::addPerspective (view, distance, 9.0f / std::tan (glm::radians (fov) / 2.0f), 15000.0f);
    }

    return view;
}

glm::mat4 Camera::addPerspective (glm::mat4 view, const float distance, const float near, const float far) {
    // x and y stay, and are divided by how far away the point is. That is 1 at depth 0
    const float range = std::max (far - near, 0.001f);
    const float depth = (far + near) / range;

    for (int column = 0; column < 4; column++) {
	view[column].z = view[column].w = 0.0f;
    }

    view[2].z = -depth / distance;
    view[3].z = depth - 2.0f * far * near / range / distance;
    view[2].w = -1.0f / distance;
    view[3].w = 1.0f;

    return view;
}

glm::vec3 Camera::seenAt (const glm::mat4& view, const glm::vec2& place) {
    // the scene is drawn upside down
    const glm::vec4 point = glm::inverse (view) * glm::vec4 (place.x * 2.0f - 1.0f, 1.0f - place.y * 2.0f, 1.0f, 1.0f);

    return glm::vec3 (point) / (point.w == 0.0f ? 1.0f : point.w);
}

const glm::vec2& Camera::getOffset () const { return this->m_offset; }

const SceneView& Camera::getSceneView () const { return this->m_sceneView; }

void Camera::setSceneView (const SceneView& view) { this->m_sceneView = view; }
