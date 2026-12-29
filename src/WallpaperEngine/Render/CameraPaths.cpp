#include "CameraPaths.h"

#include <algorithm>
#include <tuple>
#include <utility>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

CameraPaths::CameraPaths (const CameraPathQueue& queue, const uint32_t seed) : m_queue (queue), m_random (seed) {
    for (const auto& path : queue.paths) {
	if (path.visible) {
	    this->m_order.push_back (&path);
	}
    }
    this->shuffle ();
}

void CameraPaths::shuffle () {
    if (!this->m_queue.random || this->m_order.size () < 2) {
	return;
    }

    const auto* last = this->m_started ? this->m_order.back () : nullptr;
    std::ranges::shuffle (this->m_order, this->m_random);

    // measured: every round has all of them once, and none comes twice in a row
    if (this->m_order.front () == last) {
	std::swap (this->m_order.front (), this->m_order.back ());
    }
}

void CameraPaths::advance (const double seconds) {
    if (this->isEmpty () || this->m_finished) {
	return;
    }
    if (!std::exchange (this->m_started, true)) {
	return;
    }

    if (!this->m_position.playing) {
	if (this->m_current + 1 < this->m_order.size ()) {
	    this->m_current++;
	} else if (this->m_queue.repeat) {
	    this->shuffle ();
	    this->m_current = 0;
	} else {
	    this->m_finished = true;
	    return;
	}
	this->m_position = {};
	return;
    }

    const auto& way = this->m_order[this->m_current]->eye;
    // those that loop or go back and forth never come to an end, so the ones after them don't get their turn
    std::ignore = this->m_position.advance (seconds * way.fps, way.mode, way.length, way.events);
}

CameraPaths::View CameraPaths::getView () const {
    const auto& path = *this->m_order[this->m_current];
    const auto at = [this] (const AnimationTimeline& timeline) {
	return timeline.evaluateFrame (static_cast<float> (this->m_position.frame), timeline.wrapAt ());
    };

    return { .eye = at (path.eye),
	     .center = at (path.center),
	     .up = at (path.up),
	     .fov = path.fov.channels.empty () ? 0.0f : at (path.fov).x };
}
