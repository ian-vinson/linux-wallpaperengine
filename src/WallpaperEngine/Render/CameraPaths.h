#pragma once

#include <random>
#include <vector>

#include "WallpaperEngine/Data/Model/Object.h"

namespace WallpaperEngine::Render {
/** Flies a camera along its paths, one after the other */
class CameraPaths {
public:
    struct View {
	glm::vec3 eye = {};
	glm::vec3 center = {};
	glm::vec3 up = {};
	/** Vertical field of view in degrees, 0 if the path doesn't have any */
	float fov = 0.0f;
    };

    CameraPaths (const Data::Model::CameraPathQueue& queue, uint32_t seed);

    /** Only while the camera is the one that's used, it waits otherwise */
    void advance (double seconds);
    /** Whether there is any path to follow */
    [[nodiscard]] bool isEmpty () const { return this->m_order.empty (); }
    /** Whether all paths are done, it stays at the end of the last one then */
    [[nodiscard]] bool isFinished () const { return this->m_finished; }
    [[nodiscard]] View getView () const;

private:
    /** Puts the paths in the order for the next round */
    void shuffle ();

    const Data::Model::CameraPathQueue& m_queue;
    std::vector<const Data::Model::CameraPath*> m_order = {};
    size_t m_current = 0;
    Data::Model::AnimationPosition m_position = {};
    bool m_started = false;
    bool m_finished = false;
    std::mt19937 m_random;
};
}
