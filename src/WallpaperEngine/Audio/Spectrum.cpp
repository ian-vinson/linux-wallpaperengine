#include "Spectrum.h"

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace WallpaperEngine::Audio;

namespace {
/** The volume that counts as 1 after silence */
constexpr float REFERENCE_START = 0.2f;
/** How fast that volume follows louder and quieter sound, per second */
constexpr float REFERENCE_UP = 0.2f;
constexpr float REFERENCE_DOWN = 0.1f;
/** No group counts as quieter than this part of the loudest one */
constexpr float REFERENCE_SHARE = 1.0f / 3.0f;
/** Where a steady sound ends up. Some particles wait for a full 1, so only for what gets louder */
constexpr float STEADY = 0.992f;
/** How fast bands follow the sound */
constexpr float SMOOTHING = 25.0f;
constexpr float SILENCE = 0.001f;
/** Turns the result of the FFT into the amplitude of a 1000 Hz tone */
constexpr float GAIN = 1.17f / (640.0f * 0.16f);
/** A sound server can stop sending when nothing plays */
constexpr float IDLE = 0.25f;
constexpr float LONGEST_STEP = 1.0f / 60.0f;

template <size_t N> void loudest (const std::array<float, 64>& from, std::array<float, N>& to) {
    constexpr size_t count = 64 / N;

    for (size_t i = 0; i < N; i++) {
	to[i] = *std::max_element (from.begin () + i * count, from.begin () + (i + 1) * count);
    }
}
} // namespace

Spectrum::Spectrum () : m_fft (kiss_fftr_alloc (FFT, 0, nullptr, nullptr), &kiss_fftr_free) {
    this->m_edges[0] = 1;

    for (int i = 1; i <= 64; i++) {
	const int edge = static_cast<int> (640.0 * std::pow (i / 64.0, 4.0)) + 2;

	this->m_edges[i] = std::max (this->m_edges[i - 1] + 1, edge);
    }

    // high sounds count more
    for (size_t i = 0; i < this->m_weights.size (); i++) {
	const float slope = 0.000145f * RATE / std::numbers::pi_v<float>
	    * std::sin (std::numbers::pi_v<float> * static_cast<float> (i) / FFT);

	this->m_weights[i] = std::hypot (0.0655f, slope) * GAIN;
    }

    for (auto& channel : this->m_channels) {
	channel.reference.fill (REFERENCE_START);
    }
}

void Spectrum::add (std::span<const float> samples) {
    if (samples.empty ()) {
	return;
    }

    this->m_idle = 0.0f;
    this->m_samples.insert (this->m_samples.end (), samples.begin (), samples.end ());

    // only the latest piece matters, the ones before it would be replaced right away
    const size_t frames = this->m_samples.size () / 2;

    if (frames < WINDOW) {
	return;
    }

    const size_t skip = (frames - WINDOW) / STEP * STEP;

    this->m_samples.erase (this->m_samples.begin (), this->m_samples.begin () + skip * 2);
    this->analyze ();
    this->m_samples.erase (this->m_samples.begin (), this->m_samples.begin () + STEP * 2);
}

void Spectrum::analyze () {
    std::array<float, FFT> input {};
    std::array<kiss_fft_cpx, FFT / 2 + 1> output {};

    for (size_t side = 0; side < 2; side++) {
	for (size_t i = 0; i < WINDOW; i++) {
	    input[i] = this->m_samples[i * 2 + side];
	}

	kiss_fftr (this->m_fft.get (), input.data (), output.data ());

	for (size_t band = 0; band < 64; band++) {
	    float peak = 0.0f;

	    for (int i = this->m_edges[band]; i < this->m_edges[band + 1]; i++) {
		peak = std::max (peak, std::hypot (output[i].r, output[i].i) * this->m_weights[i]);
	    }

	    this->m_channels[side].target[band] = peak;
	}
    }
}

void Spectrum::update (float seconds) {
    this->m_idle += seconds;

    if (this->m_idle > IDLE) {
	this->m_samples.clear ();

	for (auto& channel : this->m_channels) {
	    channel.target.fill (0.0f);
	}
    }

    // after a long break everything has settled anyway
    for (float left = std::min (seconds, 5.0f); left > 0.0f; left -= LONGEST_STEP) {
	this->step (std::min (left, LONGEST_STEP));
    }

    float highest = 0.0f;

    for (const auto& channel : this->m_channels) {
	highest = std::max (highest, std::ranges::max (channel.reference));
    }

    for (size_t side = 0; side < 2; side++) {
	const auto& channel = this->m_channels[side];
	auto& bands = side == 0 ? this->m_bands.left64 : this->m_bands.right64;

	for (size_t i = 0; i < 64; i++) {
	    bands[i] = STEADY * channel.current[i]
		/ std::max ({ channel.reference[i / 8], highest * REFERENCE_SHARE, 0.0001f });
	}
    }

    loudest (this->m_bands.left64, this->m_bands.left32);
    loudest (this->m_bands.left64, this->m_bands.left16);
    loudest (this->m_bands.right64, this->m_bands.right32);
    loudest (this->m_bands.right64, this->m_bands.right16);
}

void Spectrum::step (float seconds) {
    const float follow = 1.0f - std::exp (-SMOOTHING * seconds);
    bool silent = true;

    for (auto& channel : this->m_channels) {
	for (size_t i = 0; i < 64; i++) {
	    channel.current[i] += (channel.target[i] - channel.current[i]) * follow;
	    silent = silent && channel.current[i] < SILENCE;
	}
    }

    for (auto& channel : this->m_channels) {
	for (size_t group = 0; group < GROUPS; group++) {
	    const auto first = channel.current.begin () + group * 8;
	    const float wanted = silent ? REFERENCE_START : *std::max_element (first, first + 8);
	    float& reference = channel.reference[group];

	    reference += std::clamp (wanted - reference, -REFERENCE_DOWN * seconds, REFERENCE_UP * seconds);
	}
    }
}
