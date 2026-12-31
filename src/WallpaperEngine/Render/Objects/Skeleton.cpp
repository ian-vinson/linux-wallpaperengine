#include "Skeleton.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Render::Objects;

Skeleton::Skeleton (const std::vector<ImageAnimationLayerUniquePtr>& layers) :
    m_layers (layers), m_playback (layers.size ()) { }

void Skeleton::setModel (PuppetModel model) { this->m_model = std::move (model); }

std::vector<PuppetPlayback> Skeleton::getPlaying () const {
    std::vector<PuppetPlayback> playing;

    // every visible animation layer plays at once, e.g. blinking on top of breathing
    for (size_t i = 0; i < this->m_layers.size (); i++) {
	const auto& layer = this->m_layers[i];
	if (!layer->visible->value->getBool ()) {
	    continue;
	}

	const auto* animation = this->findAnimation (i);
	if (animation == nullptr) {
	    continue;
	}

	playing.push_back (
	    {
		.animation = animation,
		.framePosition = this->getFrame (i),
		.weight = glm::clamp (layer->blend->value->getFloat (), 0.0f, 1.0f),
		.additive = layer->additive,
	    }
	);
    }

    return playing;
}

const PuppetAnimation* Skeleton::findAnimation (const size_t layer) const {
    const auto& settings = *this->m_layers[layer];
    return this->m_model.findAnimation (static_cast<uint32_t> (settings.animation->value->getInt ()));
}

std::vector<AnimationEvent> Skeleton::advance (const float seconds) {
    std::vector<AnimationEvent> events;

    for (size_t i = 0; i < this->m_playback.size (); i++) {
	auto& state = this->m_playback[i];
	const auto& layer = *this->m_layers[i];

	// measured in the real program: hidden ones stand still
	if (!state.playing || !layer.visible->value->getBool ()) {
	    continue;
	}

	const double passed = std::exchange (state.started, true) ? seconds * layer.rate->value->getFloat () : 0.0;
	state.position += passed;

	if (const auto* animation = this->findAnimation (i); animation != nullptr && !animation->events.empty ()) {
	    const auto mode = animation->mode == PuppetPlayMode::Single ? AnimationMode::Single
		: animation->mode == PuppetPlayMode::Mirror             ? AnimationMode::Mirror
									: AnimationMode::Loop;
	    std::ranges::move (
		state.passed.advance (
		    passed * animation->fps, mode, static_cast<double> (animation->tracks.front ().size () - 1),
		    animation->events
		),
		std::back_inserter (events)
	    );
	}
    }

    return events;
}

bool Skeleton::isPlaying (const size_t layer) const {
    const auto* animation = this->findAnimation (layer);
    if (animation == nullptr || !this->m_playback[layer].playing) {
	return false;
    }

    // the others go on forever
    const auto last = static_cast<float> (animation->tracks.front ().size () - 1);
    return animation->mode == PuppetPlayMode::Loop || animation->mode == PuppetPlayMode::Mirror
	|| this->m_playback[layer].position * animation->fps < last;
}

void Skeleton::play (const size_t layer) {
    if (this->isPlaying (layer)) {
	return;
    }

    auto& state = this->m_playback[layer];
    if (state.playing) {
	// it came to its end
	state.position = 0.0;
	state.passed = {};
    }
    state.playing = true;
}

void Skeleton::pause (const size_t layer) { this->m_playback[layer].playing = false; }

float Skeleton::getFrame (const size_t layer) const {
    const auto* animation = this->findAnimation (layer);
    return animation != nullptr ? animation->framePosition (static_cast<float> (this->m_playback[layer].position), 1.0f)
				: 0.0f;
}

int Skeleton::getEnds (const size_t layer) const {
    const auto* animation = this->findAnimation (layer);
    if (animation == nullptr || animation->tracks.front ().size () < 2) {
	return 0;
    }

    const auto last = static_cast<float> (animation->tracks.front ().size () - 1);
    const auto ends = static_cast<float> (this->m_playback[layer].position * animation->fps / last);
    // a mirrored one is only at its end every other time
    return static_cast<int> (
	animation->mode == PuppetPlayMode::Single       ? (ends >= 1.0f ? 1.0f : 0.0f)
	    : animation->mode == PuppetPlayMode::Mirror ? std::floor ((ends + 1.0f) / 2.0f)
							: std::floor (ends)
    );
}

void Skeleton::setFrame (const size_t layer, const float frame) {
    if (const auto* animation = this->findAnimation (layer); animation != nullptr && animation->fps > 0.0f) {
	auto& state = this->m_playback[layer];
	state.position = frame / animation->fps;
	state.passed.jump (frame);
	state.passed.playing = true;
    }
}

std::optional<glm::mat4> Skeleton::getAttachment (const std::string& name) const {
    return this->m_model.attachment (name, this->getPlaying ());
}
