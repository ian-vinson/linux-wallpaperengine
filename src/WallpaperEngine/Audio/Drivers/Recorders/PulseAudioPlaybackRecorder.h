#pragma once

#include "PlaybackRecorder.h"
#include <chrono>
#include <pulse/pulseaudio.h>
#include <string>

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PlaybackRecorder;

class PulseAudioPlaybackRecorder final : public PlaybackRecorder {
public:
    /**
     * Struct that contains all the required data for the PulseAudio callbacks
     */
    struct PulseAudioData {
	Spectrum spectrum;
	pa_stream* captureStream = nullptr;
	std::string monitorName;
    };

    PulseAudioPlaybackRecorder ();
    ~PulseAudioPlaybackRecorder () override;

    void update () override;

private:
    pa_mainloop* m_mainloop;
    pa_mainloop_api* m_mainloopApi;
    pa_context* m_context;
    PulseAudioData m_captureData;
    std::chrono::steady_clock::time_point m_lastUpdate = std::chrono::steady_clock::now ();
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders
