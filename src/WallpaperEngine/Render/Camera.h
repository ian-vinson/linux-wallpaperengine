#pragma once

#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <vector>

#include "WallpaperEngine/Data/Model/Wallpaper.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render {
/** How a scene is seen while no camera placed in it is switched on. Scripts can change it. */
struct SceneView {
    /** In a flat scene, the point that's in the lower left corner */
    glm::vec3 eye = { 0.0f, 0.0f, 0.0f };
    glm::vec3 center = { 0.0f, 0.0f, -1.0f };
    glm::vec3 up = { 0.0f, 1.0f, 0.0f };
    /** Only for flat scenes, around the middle of the screen */
    float zoom = 1.0f;
};

using namespace WallpaperEngine::Data::Model;

class Camera {
public:
    Camera (Wallpapers::CScene& scene, const SceneData::Camera& camera);
    ~Camera ();

    void setOrthogonalProjection (float width, float height);
    void setPerspectiveProjection (
	const float width, const float height, const float fov, const float near, const float far
    );

    /** Looks at another part of a flat scene. The offset is from the scene's centre, up is positive. */
    void setView (const glm::vec2& offset, float zoom);
    /** Looks from another place in a 3D scene, along the negative Z axis of the given matrix */
    void setView (const glm::mat4& world, float fov);
    /** Moves the camera away from wherever it is, y up. In flat scenes only x and y count. Used by the next setView */
    void setShake (const glm::vec3& shake);
    /** Back to how the scene is seen without a camera placed in it */
    void resetView ();

    /**
     * For everything in a flat scene that is marked as perspective: at depth 0 the same as the normal view, but bigger
     * and further from the middle the closer it is. Includes the look at matrix.
     */
    [[nodiscard]] glm::mat4 getPerspectiveView () const;
    /** How far in front of depth 0 the eye of that view is, 0 if it's flat as well */
    [[nodiscard]] float getPerspectiveDistance () const;
    /** How much of the height of a flat scene fits on the screen, 0..1 */
    void setVisibleHeight (float part) { this->m_visibleHeight = part; }
    /** The point farthest away that is seen at a place of the picture, 0..1 from the lower left corner */
    [[nodiscard]] static glm::vec3 seenAt (const glm::mat4& view, const glm::vec2& place);
    /** @return A flat view as seen from this far in front of depth 0 */
    [[nodiscard]] static glm::mat4 addPerspective (glm::mat4 view, float distance, float near, float far);

    /** How far the camera is from the middle of a flat scene, y up */
    [[nodiscard]] const glm::vec2& getOffset () const;
    [[nodiscard]] const SceneView& getSceneView () const;
    void setSceneView (const SceneView& view);

    [[nodiscard]] const glm::vec3& getCenter () const;
    [[nodiscard]] const glm::vec3& getEye () const;
    [[nodiscard]] const glm::vec3& getUp () const;
    [[nodiscard]] const glm::mat4& getProjection () const;
    /** The same, also while something is drawn into the picture of a layer */
    [[nodiscard]] const glm::mat4& getSceneProjection () const;
    /** Puts everything somewhere else in the picture, on top of what's there already. For while a frame is drawn */
    void pushPicture (const glm::mat4& place);
    void popPicture ();
    [[nodiscard]] const glm::mat4& getLookAt () const;
    [[nodiscard]] Wallpapers::CScene& getScene () const;
    [[nodiscard]] bool isOrthogonal () const;
    [[nodiscard]] float getWidth () const;
    [[nodiscard]] float getHeight () const;
    [[nodiscard]] float getFov () const;
    [[nodiscard]] float getNearZ () const;
    [[nodiscard]] float getFarZ () const;

private:
    float m_width;
    float m_height;
    float m_zoom = 1.0f;
    glm::vec2 m_offset = {};
    glm::vec3 m_shake = {};
    bool m_isOrthogonal = false;
    glm::vec3 m_eye = {};
    SceneView m_sceneView = {};
    float m_visibleHeight = 1.0f;
    glm::mat4 m_projection = {};
    /** The projections before every pushPicture */
    std::vector<glm::mat4> m_projections = {};
    glm::mat4 m_lookat = {};
    const SceneData::Camera& m_camera;
    Wallpapers::CScene& m_scene;
};
} // namespace WallpaperEngine::Render
