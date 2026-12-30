#include "PulseAudioPlaybackRecorder.h"
#include "WallpaperEngine/Logging/Log.h"

namespace WallpaperEngine::Audio::Drivers::Recorders {
void pa_stream_notify_cb (pa_stream* stream, void* /*userdata*/) {
    switch (pa_stream_get_state (stream)) {
	case PA_STREAM_FAILED:
	    sLog.error ("Cannot open stream for capture. Audio processing is disabled");
	    break;
	case PA_STREAM_READY:
	    sLog.debug ("Capture stream ready");
	    break;
	default:
	    break;
    }
}

void pa_stream_read_cb (pa_stream* stream, const size_t /*nbytes*/, void* userdata) {
    auto* recorder = static_cast<PulseAudioPlaybackRecorder::PulseAudioData*> (userdata);

    // Careful when to pa_stream_peek() and pa_stream_drop()!
    // c.f. https://www.freedesktop.org/software/pulseaudio/doxygen/stream_8h.html#ac2838c449cde56e169224d7fe3d00824
    const uint8_t* data = nullptr;
    size_t currentSize;
    if (pa_stream_peek (stream, reinterpret_cast<const void**> (&data), &currentSize) != 0) {
	sLog.error ("Failed to peek at stream data...");
	return;
    }

    if (data == nullptr && currentSize == 0) {
	// No data in the buffer, ignore.
	return;
    }

    // without data it's a hole in the buffer, which only has to be dropped
    if (data != nullptr) {
	recorder->spectrum.add ({ reinterpret_cast<const float*> (data), currentSize / sizeof (float) });
    }

    if (pa_stream_drop (stream) != 0) {
	sLog.error ("Failed to drop data after peeking");
    }
}

void pa_server_info_cb (pa_context* ctx, const pa_server_info* info, void* userdata) {
    if (info == nullptr) {
	return;
    }

    auto* recorder = static_cast<PulseAudioPlaybackRecorder::PulseAudioData*> (userdata);

    pa_sample_spec spec;
    spec.format = PA_SAMPLE_FLOAT32NE;
    spec.rate = Spectrum::RATE;
    spec.channels = 2;

    std::string monitor_name (info->default_sink_name);
    monitor_name += ".monitor";

    // Every sink/source event lands here; keep a healthy stream that already
    // records the default sink's monitor instead of opening another one.
    if (recorder->captureStream) {
	const pa_stream_state_t state = pa_stream_get_state (recorder->captureStream);
	// A ready stream can be moved to another source: check where it records now.
	// One still connecting is checked against the source it was asked for.
	const char* device = state == PA_STREAM_READY ? pa_stream_get_device_name (recorder->captureStream) : nullptr;
	const bool current = state == PA_STREAM_READY
	    ? (device != nullptr && monitor_name == device)
	    : (state == PA_STREAM_CREATING && recorder->monitorName == monitor_name);
	if (current) {
	    return;
	}
    }

    // unref alone leaves a connected stream recording on the server: disconnect first.
    if (recorder->captureStream) {
	pa_stream_disconnect (recorder->captureStream);
	pa_stream_unref (recorder->captureStream);
	recorder->captureStream = nullptr;
    }
    recorder->monitorName = monitor_name;

    recorder->captureStream = pa_stream_new (ctx, "output monitor", &spec, nullptr);

    pa_stream_set_state_callback (recorder->captureStream, &pa_stream_notify_cb, userdata);
    pa_stream_set_read_callback (recorder->captureStream, &pa_stream_read_cb, userdata);

    // setup latency
    pa_buffer_attr attr {};

    // small pieces, so what's seen is close to what's heard. Up to a second is kept while no pictures are drawn
    const size_t bytesPerSec = pa_bytes_per_second (&spec);
    attr.fragsize = bytesPerSec / 100;
    attr.maxlength = bytesPerSec;

    if (pa_stream_connect_record (recorder->captureStream, monitor_name.c_str (), &attr, PA_STREAM_ADJUST_LATENCY)
	!= 0) {
	sLog.error ("Failed to connect to input for recording");
    }
}

void pa_context_subscribe_cb (pa_context* ctx, pa_subscription_event_type_t t, uint32_t idx, void* userdata) {
    // sink changes mean re-take the stream
    pa_operation* o = pa_context_get_server_info (ctx, &pa_server_info_cb, userdata);
    if (o) {
	pa_operation_unref (o);
    }
}

void pa_context_notify_cb (pa_context* ctx, void* userdata) {
    switch (pa_context_get_state (ctx)) {
	case PA_CONTEXT_READY:
	    {
		// set callback
		pa_context_set_subscribe_callback (ctx, pa_context_subscribe_cb, userdata);
		// set events mask and enable event callback.
		pa_operation* o = pa_context_subscribe (
		    ctx, static_cast<pa_subscription_mask_t> (PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE),
		    nullptr, nullptr
		);

		if (o) {
		    pa_operation_unref (o);
		}

		// context being ready means to fetch the sink too
		pa_operation* o2 = pa_context_get_server_info (ctx, &pa_server_info_cb, userdata);

		if (o2) {
		    pa_operation_unref (o2);
		}

		break;
	    }
	case PA_CONTEXT_FAILED:
	    sLog.error ("PulseAudio context initialization failed. Audio processing is disabled");
	    break;
	default:
	    break;
    }
}

PulseAudioPlaybackRecorder::PulseAudioPlaybackRecorder () {
    this->m_mainloop = pa_mainloop_new ();
    this->m_mainloopApi = pa_mainloop_get_api (this->m_mainloop);
    this->m_context = pa_context_new (this->m_mainloopApi, "wallpaperengine-audioprocessing");

    pa_context_set_state_callback (this->m_context, &pa_context_notify_cb, &this->m_captureData);

    if (pa_context_connect (this->m_context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
	sLog.error ("PulseAudio connection failed! Audio processing is disabled");
	return;
    }

    // wait until the context is ready
    while (pa_context_get_state (this->m_context) != PA_CONTEXT_READY) {
	pa_mainloop_iterate (this->m_mainloop, 1, nullptr);
    }
}

PulseAudioPlaybackRecorder::~PulseAudioPlaybackRecorder () {
    if (m_captureData.captureStream) {
	pa_stream_disconnect (m_captureData.captureStream);
	pa_stream_unref (m_captureData.captureStream);
    }

    pa_context_disconnect (this->m_context);
    pa_context_unref (this->m_context);
    pa_mainloop_free (this->m_mainloop);
}

void PulseAudioPlaybackRecorder::update () {
    // everything that arrived since the last picture
    while (pa_mainloop_iterate (this->m_mainloop, 0, nullptr) > 0) { }

    const auto now = std::chrono::steady_clock::now ();

    this->m_captureData.spectrum.update (std::chrono::duration<float> (now - this->m_lastUpdate).count ());
    this->m_lastUpdate = now;
    this->bands = this->m_captureData.spectrum.getBands ();
}
} // namespace WallpaperEngine::Audio::Drivers::Recorders