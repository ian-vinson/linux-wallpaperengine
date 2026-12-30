#pragma once

#include "WallpaperEngine/Audio/Spectrum.h"

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PlaybackRecorder {
public:
    virtual ~PlaybackRecorder () = default;

    virtual void update ();

    Bands bands {};
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders