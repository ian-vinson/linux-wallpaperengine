#pragma once

#include "kiss_fftr.h"
#include <array>
#include <memory>
#include <span>
#include <vector>

namespace WallpaperEngine::Audio {
/** What wallpapers get to see of the sound. The short lists hold the loudest of their neighbours in the long one */
struct Bands {
    std::array<float, 64> left64 {};
    std::array<float, 64> right64 {};
    std::array<float, 32> left32 {};
    std::array<float, 32> right32 {};
    std::array<float, 16> left16 {};
    std::array<float, 16> right16 {};
};

/**
 * Turns sound into bands like Wallpaper Engine does, with the volume evened out: a steady sound ends up just below 1,
 * no matter how loud it is. All numbers are measured, see docs/origin/README.md
 */
class Spectrum {
public:
    /** Samples per second it has to be fed with */
    static constexpr int RATE = 44100;

    Spectrum ();

    /** Takes any amount of samples, left and right in turns */
    void add (std::span<const float> samples);
    /** Moves the bands on by this many seconds */
    void update (float seconds);

    [[nodiscard]] const Bands& getBands () const { return m_bands; }

private:
    static constexpr int WINDOW = 1280;
    static constexpr int STEP = 640;
    static constexpr int FFT = 1920;
    static constexpr int GROUPS = 8;

    struct Channel {
	/** How loud each band is in the latest piece of sound */
	std::array<float, 64> target {};
	/** The same, but moving smoothly */
	std::array<float, 64> current {};
	/** The volume that counts as 1, for every 8 bands */
	std::array<float, GROUPS> reference {};
    };

    void analyze ();
    void step (float seconds);

    std::unique_ptr<std::remove_pointer_t<kiss_fftr_cfg>, decltype (&kiss_fftr_free)> m_fft;
    /** Where each band starts in the result of the FFT, and where the last one ends */
    std::array<int, 65> m_edges {};
    std::array<float, FFT / 2 + 1> m_weights {};
    std::array<Channel, 2> m_channels {};
    std::vector<float> m_samples = {};
    /** Seconds since the last sound came in */
    float m_idle = 0.0f;
    Bands m_bands {};
};
} // namespace WallpaperEngine::Audio
