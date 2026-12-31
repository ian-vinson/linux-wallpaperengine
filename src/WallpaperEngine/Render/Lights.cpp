#include "Lights.h"

#include <algorithm>
#include <cmath>

#include <glm/trigonometric.hpp>

using namespace WallpaperEngine::Render;

// everything in here was measured in the real program, see docs/origin

void Lights::clear () {
    this->count = 0;
    this->legacyCount = 0;
    this->m_directionalUsed = 0;
    this->m_directionalShadowUsed = 0;
    this->shadowCasters.clear ();
    this->legacyPositions = {};
    this->legacyColors = {};
}

void Lights::add (const LightState& light) {
    const glm::vec3 position = light.world[3];

    if (light.type == Data::Model::LightType::Legacy) {
	const int slot = this->legacyCount++ % MaxLegacy;
	const glm::vec3 color = light.color * light.radius * light.radius;

	this->legacyPositions[slot] = position;
	if (slot < MaxLegacy - 1) {
	    this->legacyColors[slot] = glm::vec4 (color, this->legacyColors[slot].w);
	} else {
	    for (int channel = 0; channel < 3; channel++) {
		this->legacyColors[channel].w = color[channel];
	    }
	}
	return;
    }

    if (this->count >= Max) {
	return;
    }
    const bool directional = light.type == Data::Model::LightType::Directional;
    const Place place = directional ? this->takeDirectionalPlace (light.castShadow) : Place::Plain;
    if (place == Place::None) {
	return;
    }

    glm::vec4* target = &this->data[this->count++ * VectorsPerLight];
    // they shine along their x axis. It keeps the length it has by the scale: that makes directional ones brighter
    const glm::vec3 direction = light.world[0];

    target[0] = glm::vec4 (position, static_cast<float> (light.type));
    target[1] = glm::vec4 (light.color, light.radius);
    target[2] = glm::vec4 (direction, light.exponent);

    if (light.type == Data::Model::LightType::Tube) {
	target[3] = light.world * glm::vec4 (light.controlPoint, 1.0f);
    } else if (directional) {
	const bool shadows = place == Place::Shadow && this->shadowCasters.size () < MaxShadows;
	if (shadows) {
	    this->shadowCasters.push_back (light);
	}
	target[3] = glm::vec4 (shadows ? static_cast<float> (this->shadowCasters.size ()) : 0.0f, 0.0f, 0.0f, 0.0f);
    } else {
	// the part in the middle can't be larger than the whole
	const float outer = std::cos (glm::radians (light.outerCone));
	const float inner = std::max (std::cos (glm::radians (light.innerCone)), outer + 1e-5f);
	target[3] = glm::vec4 (inner, outer, 0.0f, 0.0f);
    }
}

Lights::Place Lights::takeDirectionalPlace (const bool castShadow) {
    if (castShadow
	&& this->m_directionalShadowUsed < std::min (this->directionalShadowPlaces, this->directionalPlaces)) {
	this->m_directionalShadowUsed++;
	return Place::Shadow;
    }
    if (this->m_directionalUsed < this->directionalPlaces - this->directionalShadowPlaces) {
	this->m_directionalUsed++;
	return Place::Plain;
    }
    return Place::None;
}
