#include "audio/Output.h"
#include "core/Log.h"
#include <SDL3/SDL.h>
#include <algorithm>

namespace mp
{
	Output::Output(Engine::Handler handler)
	{
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_NAME, "Music");
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Music");
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_ICON_NAME, "music-player");
		// 43 ms per step: a busy machine (a game next to the player) does not cause dropouts
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "2048");
		int rate = 48000;
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
		{
			log::error("audio", std::string("no sound system: ") + SDL_GetError());
		}
		else
		{
			SDL_AudioSpec spec{};
			if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr) && spec.freq >= 44100 && spec.freq <= 192000)
			{
				rate = spec.freq;
			}
		}
		m_engine = std::make_unique<Engine>(rate, std::move(handler));
		m_engine->onDevice = [this](bool on) { power(on); };
		openStream();
	}

	Output::~Output()
	{
		m_engine->stop();
		SDL_AudioStream *s = nullptr;
		{
			const std::lock_guard l(m_mutex);
			std::swap(s, m_stream);
		}
		if (s)
		{
			SDL_DestroyAudioStream(s); // no more calls to feed() after this
		}
		m_engine.reset();
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
	}

	bool Output::openStream()
	{
		const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, m_engine->rate()};
		SDL_AudioStream *s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, this);
		if (!s)
		{
			log::warn("audio", std::string("cannot open the sound card: ") + SDL_GetError());
			return false;
		}
		log::info("audio", std::string(SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?") + ", " + std::to_string(m_engine->rate()) + " Hz");
		const std::lock_guard l(m_mutex);
		m_stream = s;
		if (m_on)
		{
			SDL_ResumeAudioStreamDevice(s);
		}
		return true;
	}

	bool Output::retry()
	{
		return m_stream || openStream();
	}

	void Output::power(bool on)
	{
		const std::lock_guard l(m_mutex);
		m_on = on;
		if (m_stream)
		{
			on ? SDL_ResumeAudioStreamDevice(m_stream) : SDL_PauseAudioStreamDevice(m_stream);
		}
	}

	void SDLCALL Output::feed(void *self, SDL_AudioStream *stream, int needed, int)
	{
		Engine &engine = *static_cast<Output *>(self)->m_engine;
		float block[1024 * 2];
		while (needed > 0)
		{
			const int frames = std::min(1024, (needed + 7) / 8);
			engine.render(block, frames);
			SDL_PutAudioStreamData(stream, block, frames * 8);
			needed -= frames * 8;
		}
	}
}
