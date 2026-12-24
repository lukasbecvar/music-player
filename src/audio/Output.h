#pragma once

#include "audio/Engine.h"
#include <SDL3/SDL_audio.h>
#include <functional>
#include <memory>
#include <mutex>

namespace mp
{
	// engine on the default sound card, SDL moves the stream when the default device changes
	class Output
	{
		public:
			explicit Output(Engine::Handler handler);
			~Output();
			Output(const Output &) = delete;
			Output &operator=(const Output &) = delete;
			Engine &engine() { return *m_engine; }
			bool available() const { return m_stream != nullptr; }
			bool retry(); // after a device was plugged in

		private:
			static void SDLCALL feed(void *self, SDL_AudioStream *stream, int needed, int total);
			bool openStream();
			void power(bool on);
			std::mutex m_mutex;
			SDL_AudioStream *m_stream = nullptr;
			bool m_on = false;
			std::unique_ptr<Engine> m_engine;
	};
}
