#pragma once

#include <optional>
#include <string>
#include <vector>

#include <glm/mat4x4.hpp>

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Parsers/PuppetParser.h"

namespace WallpaperEngine::Render::Objects {
/**
 * The bones of a puppet or a 3D model, and the animations that play on them. Scripts know these as animation layers,
 * the numbers here are their places in the list of the scene.
 */
class Skeleton {
public:
    explicit Skeleton (const std::vector<Data::Model::ImageAnimationLayerUniquePtr>& layers);

    void setModel (Data::Parsers::PuppetModel model);
    [[nodiscard]] const Data::Parsers::PuppetModel& getModel () const { return this->m_model; }
    [[nodiscard]] const std::vector<Data::Model::ImageAnimationLayerUniquePtr>& getLayers () const {
	return this->m_layers;
    }

    /** @return nullptr if the model doesn't have it */
    [[nodiscard]] const Data::Parsers::PuppetAnimation* findAnimation (size_t layer) const;
    void play (size_t layer);
    void pause (size_t layer);
    [[nodiscard]] bool isPlaying (size_t layer) const;
    [[nodiscard]] float getFrame (size_t layer) const;
    void setFrame (size_t layer, float frame);
    /** Lets the visible ones go on, called once per frame. @return The events they passed */
    std::vector<Data::Model::AnimationEvent> advance (float seconds);
    /** How often it came to its end since it started */
    [[nodiscard]] int getEnds (size_t layer) const;

    /** Every visible layer, they all play at once */
    [[nodiscard]] std::vector<Data::Parsers::PuppetPlayback> getPlaying () const;
    /** Where the bones are now, seen from the middle of the object (y up) */
    [[nodiscard]] std::vector<glm::mat4> getBones () const {
	return this->m_model.boneTransforms (this->getPlaying ());
    }
    [[nodiscard]] std::optional<glm::mat4> getAttachment (const std::string& name) const;

private:
    struct Playback {
	/** In seconds of the animation, at its normal speed */
	double position = 0.0;
	bool playing = true;
	/** The first frame shows where it begins, however long loading took */
	bool started = false;
	/** The same place, for the events on the way */
	Data::Model::AnimationPosition passed = {};
    };

    const std::vector<Data::Model::ImageAnimationLayerUniquePtr>& m_layers;
    std::vector<Playback> m_playback;
    Data::Parsers::PuppetModel m_model = {};
};
}
