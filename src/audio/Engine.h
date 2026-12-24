#pragma once

#include "audio/Decoder.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace mp
{
	// one song to play, the token tells songs apart in events
	struct Source
	{
		uint64_t token = 0;
		std::string path;
		float gain = 1.f; // ReplayGain factor
	};

	struct EngineEvent
	{
		enum class Kind
		{
			Started, // the prepared next song became audible
			Finished, // the last song ended and nothing followed
			Failed // the song cannot be played
		};
		Kind kind;
		uint64_t token;
		std::string message;
	};

	/**
	  playback engine
	   decoder thread: fills a ring buffer
	   render(): hands samples to the sound card, never waits, reads files or allocates
	 */
	class Engine
	{
		public:
			using Handler = std::function<void(EngineEvent)>; // called on the decoder thread
			Engine(int rate, Handler handler);
			~Engine();
			Engine(const Engine &) = delete;
			Engine &operator=(const Engine &) = delete;

			void play(Source s, double fromSec = 0, bool paused = false);
			void setNext(std::optional<Source> s); // opened ahead, follows without a gap
			void seek(double sec);
			void setPaused(bool paused);
			void stop();
			void setVolume(float v) { m_volume = v; } // linear factor

			double position() const; // seconds in the audible song
			uint64_t underruns() const { return m_underruns; } // times the ring ran dry while playing
			int rate() const { return m_rate; }

			// sound card side: interleaved stereo
			void render(float *out, int frames);
			std::function<void(bool on)> onDevice; // starts and stops the sound card, decoder thread; set before play()

		private:
			struct Marker
			{
				uint64_t frame = 0; // first ring frame of the song
				Source source;
				double startSec = 0; // position in the song at that frame
			};
			void run();
			void open(const Source &s, double fromSec);
			void applyNext(std::optional<Source> wanted);
			bool decodeSome(); // false when there is nothing more to do now
			void push();
			void clearScratch();
			void dropBuffered(bool fade);
			void announce();
			uint64_t buffered() const { return m_written.load(std::memory_order_relaxed) - m_read.load(std::memory_order_acquire); }

			const int m_rate;
			Handler m_handler;

			// ring: the decoder moves m_written, render() moves m_read
			std::vector<float> m_ring;
			std::atomic<uint64_t> m_written{0}, m_read{0};
			std::mutex m_renderMutex; // held by render() and, for microseconds, when a seek empties the ring
			std::atomic<bool> m_paused{true}, m_draining{true};
			std::atomic<float> m_volume{1.f};
			std::atomic<uint64_t> m_underruns{0};
			std::atomic<bool> m_silent{true}; // faded out, the card may stop
			float m_level = 0; // render() only: current gain, moves in small steps

			// requests from the main thread
			mutable std::mutex m_mutex;
			std::condition_variable m_wake;
			struct Requests
			{
				std::optional<Source> play;
				double from = 0;
				bool stop = false;
				std::optional<double> seek;
				bool nextChanged = false;
				std::optional<Source> next;
				bool any = false;
			} m_requests;
			bool m_quit = false;
			std::deque<Marker> m_markers; // front = audible song; also under m_mutex

			// decoder thread
			std::unique_ptr<Decoder> m_decoder, m_nextDecoder;
			std::optional<Source> m_source, m_next; // being decoded, prepared
			Resampler m_resampler;
			std::vector<float> m_scratch; // converted samples on their way to the ring
			size_t m_scratchPos = 0; // frames of it already there
			int m_fadeIn = 0; // frames left of the ramp after a jump
			bool m_finishedSent = true, m_deviceOn = false;
			std::thread m_thread; // last member: starts when everything above exists
	};
}
