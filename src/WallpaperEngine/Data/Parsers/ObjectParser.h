#pragma once

#include <vector>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Object.h"

namespace WallpaperEngine::Data::Model {
struct ObjectData;
}

namespace WallpaperEngine::Data::Parsers {
using JSON = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class ObjectParser {
public:
    /** @param usedByOthers Whether another object needs the picture of this one */
    static ObjectUniquePtr parse (const JSON& it, const Project& project, bool usedByOthers = false);
    static std::vector<int> parseDependencies (const JSON& it);

private:
    static SoundUniquePtr parseSound (const JSON& it, const Project& project, ObjectData base);
    static ImageUniquePtr
    parseImage (const JSON& it, const Project& project, ObjectData base, const std::string& image);
    static ParticleUniquePtr parseParticle (const JSON& it, const Project& project, ObjectData base, int depth = 0);
    static TextUniquePtr parseText (const JSON& it, const Project& project, ObjectData base, bool usedByOthers);
    /** What draws a text with effects, or one that others need the picture of */
    static ImageUniquePtr parseShape (const JSON& it, const Project& project, ObjectData base);
    static ImageUniquePtr
    parseTextImage (const JSON& it, const Project& project, const ObjectData& base, bool usedByOthers);
    static CameraObjectUniquePtr parseCamera (const JSON& it, const Project& project, ObjectData base);
    static CameraPathQueue parseCameraPaths (const JSON& it, const Project& project);
    static LightObjectUniquePtr parseLight (const JSON& it, const Project& project, ObjectData base, LightType type);
    // Returns nullptr (falls through to the existing typeless placeholder, unchanged) when the
    // referenced .mdl carries an "MDLS" skeleton section -- rigged/animated models are explicitly
    // out of scope. Also returns nullptr if the asset can't be read/parsed at all.
    static Model3DUniquePtr
    parseModel3D (const JSON& it, const Project& project, ObjectData base, const std::string& modelPath);
    static std::vector<ImageEffectUniquePtr> parseEffects (const JSON& it, const Project& project);
    static ImageEffectUniquePtr parseEffect (const JSON& it, const Project& project);
    static std::vector<ImageEffectPassOverrideUniquePtr>
    parseEffectPassOverrides (const JSON& it, const Project& project);
    static ImageEffectPassOverrideUniquePtr parseEffectPass (const JSON& it, const Project& project);
    static ComboMap parseComboMap (const JSON& it);
    static std::vector<ImageAnimationLayerUniquePtr> parseAnimationLayers (const JSON& it, const Project& project);
    static ImageAnimationLayerUniquePtr parseAnimationLayer (const JSON& it, const Project& project);

    // Particle parsing helpers
    static ParticleEmitter parseParticleEmitter (const JSON& it);
    static ParticleInitializerUniquePtr parseParticleInitializer (const JSON& it, const Properties& properties);
    static ParticleOperatorUniquePtr parseParticleOperator (const JSON& it, const Properties& properties);
    static ParticleRenderer parseParticleRenderer (const JSON& it);
    static ParticleControlPoint parseParticleControlPoint (const JSON& it);
    static ParticleChild parseParticleChild (const JSON& it, const Project& project, int depth);
    static ParticleInstanceOverride parseParticleInstanceOverride (const JSON& it, const Properties& properties);
};
} // namespace WallpaperEngine::Data::Parsers
