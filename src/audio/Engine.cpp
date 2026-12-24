#include "audio/Engine.h"
#include "core/Log.h"
#include <SDL3/SDL_thread.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace mp
{
	namespace
	{
		constexpr uint64_t kRing = 1u << 18; // frames, 5.4 s at 48 kHz
		constexpr uint64_t kLow = kRing / 2; // refill below this
		constexpr double kRampSec = 0.012; // pause, volume and jumps glide this long instead of clicking
	}

	Engine::Engine(int rate, Handler handler): m_rate(rate), m_handler(std::move(handler)), m_ring(size_t(kRing) * 2), m_resampler(rate)
	{
		m_thread = std::thread([this] { run(); });
	}

	Engine::~Engine()
	{
		{
			const std::lock_guard l(m_mutex);
			m_quit = true;
		}
		m_wake.notify_all();
		m_thread.join();
	}

	void Engine::play(Source s, double fromSec, bool paused)
	{
		{
			const std::lock_guard l(m_mutex);
			m_requests = {};
			m_requests.any = true;
			m_requests.play = std::move(s);
			m_requests.from = fromSec;
			m_paused = paused;
		}
		m_wake.notify_all();
	}

	void Engine::setNext(std::optional<Source> s)
	{
		{
			const std::lock_guard l(m_mutex);
			m_requests.any = m_requests.nextChanged = true;
			m_requests.next = std::move(s);
		}
		m_wake.notify_all();
	}

	void Engine::seek(double sec)
	{
		{
			const std::lock_guard l(m_mutex);
			m_requests.any = true;
			if (m_requests.play)
			{
				m_requests.from = sec;
			}
			else
			{
				m_requests.seek = sec;
			}
		}
		m_wake.notify_all();
	}

	void Engine::setPaused(bool paused)
	{
		{
			const std::lock_guard l(m_mutex);
			m_paused = paused;
			m_requests.any = true;
		}
		m_wake.notify_all();
	}

	void Engine::stop()
	{
		{
			const std::lock_guard l(m_mutex);
			m_requests = {};
			m_requests.any = m_requests.stop = true;
			m_paused = true;
		}
		m_wake.notify_all();
	}

	double Engine::position() const
	{
		const std::lock_guard l(m_mutex);
		if (m_requests.play)
		{
			return m_requests.from;
		}
		if (m_requests.seek)
		{
			return *m_requests.seek;
		}
		const uint64_t at = m_read;
		const Marker *best = nullptr;
		for (const Marker &m : m_markers)
		{
			if (!best || m.frame <= at)
			{
				best = &m;
			}
		}
		return best ? best->startSec + (at > best->frame ? double(at - best->frame) / m_rate : 0) : 0;
	}

	void Engine::render(float *out, int frames)
	{
		const std::lock_guard l(m_renderMutex);
		const bool paused = m_paused.load(std::memory_order_relaxed);
		const float target = paused ? 0.f : m_volume.load(std::memory_order_relaxed);
		const float step = float(1.0 / (kRampSec * m_rate));
		const uint64_t read = m_read.load(std::memory_order_relaxed);
		const uint64_t available = m_written.load(std::memory_order_acquire) - read;
		int i = 0;
		if (!(paused && m_level == 0.f))
		{
			const int n = int(std::min<uint64_t>(available, uint64_t(frames)));
			for (; i < n; ++i)
			{
				if (m_level != target)
				{
					m_level = m_level < target ? std::min(target, m_level + step) : std::max(target, m_level - step);
					if (paused && m_level == 0.f)
					{
						break; // faded out, the rest waits for the next start
					}
				}
				const float *s = &m_ring[size_t((read + uint64_t(i)) & (kRing - 1)) * 2];
				out[i * 2] = s[0] * m_level;
				out[i * 2 + 1] = s[1] * m_level;
			}
			if (i == n && n < frames)
			{
				if (paused)
				{
					m_level = 0;
				}
				else if (!m_draining.load(std::memory_order_relaxed))
				{
					m_underruns.fetch_add(1, std::memory_order_relaxed);
				}
			}
		}
		m_read.store(read + uint64_t(i), std::memory_order_release);
		std::memset(out + i * 2, 0, size_t(frames - i) * 2 * sizeof(float));
		m_silent.store(paused && m_level == 0.f, std::memory_order_relaxed);
	}

	void Engine::dropBuffered(bool fade)
	{
		const std::lock_guard l(m_renderMutex);
		const uint64_t read = m_read, have = m_written - read;
		const uint64_t keep = fade ? std::min<uint64_t>(have, uint64_t(kRampSec * m_rate)) : 0;
		for (uint64_t i = 0; i < keep; ++i)
		{
			float *s = &m_ring[size_t((read + i) & (kRing - 1)) * 2];
			const float k = 1.f - float(i + 1) / float(keep);
			s[0] *= k;
			s[1] *= k;
		}
		m_written = read + keep;
	}

	void Engine::open(const Source &s, double fromSec)
	{
		dropBuffered(!m_paused);
		m_resampler.reset();
		clearScratch();
		m_source.reset();
		m_draining = true;
		m_finishedSent = true;
		{
			const std::lock_guard l(m_mutex);
			m_markers.clear();
			m_markers.push_back({m_written, s, fromSec});
		}
		auto decoder = std::make_unique<Decoder>();
		std::string error;
		if (!decoder->open(s.path, &error))
		{
			m_decoder.reset();
			m_handler({EngineEvent::Kind::Failed, s.token, error});
			return;
		}
		if (fromSec > 0 && !decoder->seek(fromSec))
		{
			// not seekable: from the start
			if (!decoder->open(s.path, &error))
			{
				m_decoder.reset();
				m_handler({EngineEvent::Kind::Failed, s.token, error});
				return;
			}
			const std::lock_guard l(m_mutex);
			m_markers.back().startSec = 0;
		}
		m_fadeIn = fromSec > 0 ? int(kRampSec * m_rate) : 0;
		m_decoder = std::move(decoder);
		m_source = s;
		m_finishedSent = false;
	}

	void Engine::push()
	{
		const uint64_t written = m_written.load(std::memory_order_relaxed);
		const uint64_t frames = std::min<uint64_t>(m_scratch.size() / 2 - m_scratchPos, kRing - buffered());
		const float *samples = m_scratch.data() + m_scratchPos * 2;
		const float gain = m_source ? m_source->gain : 1.f;
		for (uint64_t i = 0; i < frames; ++i)
		{
			float k = gain;
			if (m_fadeIn > 0)
			{
				k *= 1.f - float(m_fadeIn) / float(kRampSec * m_rate);
				--m_fadeIn;
			}
			float *d = &m_ring[size_t((written + i) & (kRing - 1)) * 2];
			d[0] = samples[i * 2] * k;
			d[1] = samples[i * 2 + 1] * k;
		}
		m_scratchPos += size_t(frames);
		if (m_scratchPos * 2 >= m_scratch.size())
		{
			clearScratch();
		}
		m_written.store(written + frames, std::memory_order_release);
	}

	void Engine::clearScratch()
	{
		m_scratch.clear();
		m_scratchPos = 0;
	}

	bool Engine::decodeSome()
	{
		if (!m_scratch.empty())
		{
			push(); // rest of a frame longer than the free part of the ring
			return true;
		}
		if (!m_decoder)
		{
			return false;
		}
		if (const AVFrame *f = m_decoder->read())
		{
			m_resampler.convert(f, m_scratch);
			push();
			m_draining = false;
			return true;
		}
		if (m_decoder->failed())
		{
			const Source bad = *m_source;
			m_decoder.reset();
			m_source.reset();
			m_draining = true;
			m_finishedSent = true;
			{
				const std::lock_guard l(m_mutex);
				if (m_markers.size() > 1)
				{
					// it was only the prepared next song, the current one plays on
					m_markers.pop_back();
					m_source = m_markers.back().source;
					m_finishedSent = false;
				}
			}
			m_handler({EngineEvent::Kind::Failed, bad.token, "no audio could be decoded"});
			return false;
		}
		if (m_nextDecoder)
		{
			// straight into the next song, the resampler keeps running so the samples join up
			m_decoder = std::move(m_nextDecoder);
			m_source = std::move(m_next);
			m_next.reset();
			const std::lock_guard l(m_mutex);
			m_markers.push_back({m_written, *m_source, 0});
			return true;
		}
		m_resampler.finish(m_scratch);
		push();
		m_decoder.reset();
		m_draining = true;
		return false;
	}

	void Engine::announce()
	{
		const uint64_t at = m_read.load(std::memory_order_acquire);
		for (;;)
		{
			uint64_t token = 0;
			{
				const std::lock_guard l(m_mutex);
				if (m_markers.size() < 2 || m_markers[1].frame > at)
				{
					break;
				}
				m_markers.pop_front();
				token = m_markers.front().source.token;
			}
			m_handler({EngineEvent::Kind::Started, token, {}});
		}
		if (!m_decoder && !m_finishedSent && buffered() == 0)
		{
			m_finishedSent = true;
			const uint64_t token = m_source ? m_source->token : 0;
			m_handler({EngineEvent::Kind::Finished, token, {}});
		}
	}

	void Engine::applyNext(std::optional<Source> wanted)
	{
		std::optional<Marker> queued; // a next song that is already in the ring but not audible yet
		{
			const std::lock_guard l(m_mutex);
			if (m_markers.size() > 1)
			{
				queued = m_markers[1];
			}
		}
		if (queued)
		{
			if (wanted && wanted->token == queued->source.token)
			{
				return;
			}
			bool cut = false;
			{
				const std::lock_guard l(m_renderMutex);
				if (m_read < queued->frame)
				{
					m_written = queued->frame;
					cut = true;
				}
			}
			if (cut)
			{
				const std::lock_guard l(m_mutex);
				m_markers.resize(1);
				m_source = m_markers[0].source;
				m_decoder.reset();
				m_resampler.reset();
				clearScratch();
				m_draining = true;
			}
		}
		if (wanted && m_next && wanted->token == m_next->token)
		{
			return;
		}
		m_next.reset();
		m_nextDecoder.reset();
		if (!wanted || !m_source)
		{
			return;
		}
		auto decoder = std::make_unique<Decoder>();
		std::string error;
		if (!decoder->open(wanted->path, &error))
		{
			m_handler({EngineEvent::Kind::Failed, wanted->token, error});
			return;
		}
		m_next = std::move(wanted);
		m_nextDecoder = std::move(decoder);
		if (!m_decoder && !m_finishedSent)
		{
			// the current song is decoded to its end already, continue behind it
			m_decoder = std::move(m_nextDecoder);
			m_source = std::move(m_next);
			m_next.reset();
			const std::lock_guard l(m_mutex);
			m_markers.push_back({m_written, *m_source, 0});
		}
	}

	void Engine::run()
	{
		SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
		bool filling = true;
		int fadeChecks = 0;
		for (;;)
		{
			std::optional<Source> play, wanted;
			std::optional<double> seek;
			double from = 0;
			bool stop = false, next = false;
			{
				std::unique_lock l(m_mutex);
				if (!m_requests.any && !m_quit && !filling)
				{
					// sleep until something happens: a refill, the start of the next song or a request
					const uint64_t have = buffered(), at = m_read;
					double sec = 3600;
					if (!m_paused)
					{
						sec = m_decoder ? double(have > kLow ? have - kLow : 0) / m_rate : have || !m_finishedSent ? double(have) / m_rate : 3600;
						if (m_markers.size() > 1)
						{
							sec = std::min(sec, double(m_markers[1].frame > at ? m_markers[1].frame - at : 0) / m_rate);
						}
						sec = std::max(sec, 0.01);
					}
					else if (m_deviceOn)
					{
						sec = 0.05; // waiting for the fade-out
					}
					const auto awake = [this]
					{
						return m_requests.any || m_quit;
					};
#ifdef __SANITIZE_THREAD__
					// older thread sanitizers do not know the call behind wait_for() and report races that are not there
					m_wake.wait_until(l, std::chrono::system_clock::now() + std::chrono::microseconds(int64_t(sec * 1e6)), awake);
#else
					m_wake.wait_for(l, std::chrono::duration<double>(sec), awake);
#endif
				}
				if (m_quit)
				{
					break;
				}
				if (m_markers.size() > 1 && m_markers[1].frame <= m_read)
				{
					// the next song is audible already, requests must see it as the current one
					l.unlock();
					announce();
					continue;
				}
				play = std::move(m_requests.play);
				m_requests.play.reset();
				from = m_requests.from;
				seek = m_requests.seek;
				m_requests.seek.reset();
				stop = m_requests.stop;
				m_requests.stop = false;
				// taken together with the rest: a later play() may already have put its own next song here
				next = m_requests.nextChanged;
				m_requests.nextChanged = false;
				wanted = std::move(m_requests.next);
				m_requests.next.reset();
				m_requests.any = false;
				if (play)
				{
					// position() must not see the old song between here and open()
					m_markers.clear();
					m_markers.push_back({m_written, *play, from});
				}
				else if (seek && !m_markers.empty())
				{
					m_markers.front().startSec = *seek;
					m_markers.front().frame = m_written;
				}
			}
			if (stop)
			{
				dropBuffered(true);
				m_decoder.reset();
				m_nextDecoder.reset();
				m_source.reset();
				m_next.reset();
				clearScratch();
				m_finishedSent = m_draining = true;
				const std::lock_guard l(m_mutex);
				m_markers.clear();
			}
			if (play)
			{
				m_next.reset();
				m_nextDecoder.reset();
				open(*play, from);
				filling = true;
			}
			else if (seek)
			{
				std::optional<Source> audible, ahead;
				{
					const std::lock_guard l(m_mutex);
					if (!m_markers.empty())
					{
						audible = m_markers.front().source;
					}
					if (m_markers.size() > 1)
					{
						ahead = m_markers[1].source; // decoded too early, comes again after the jump
					}
				}
				if (audible)
				{
					if (!ahead)
					{
						ahead = m_next;
					}
					m_next.reset();
					m_nextDecoder.reset();
					open(*audible, *seek);
					if (ahead && !next)
					{
						wanted = std::move(ahead);
						next = true;
					}
					filling = true;
				}
			}
			if (next)
			{
				applyNext(std::move(wanted));
				filling = true;
			}
			if (!m_paused && !m_deviceOn && m_source)
			{
				m_deviceOn = true;
				m_silent = false;
				if (onDevice)
				{
					onDevice(true);
				}
			}
			else if (m_deviceOn && m_paused && (m_silent || !m_source || ++fadeChecks > 10))
			{
				fadeChecks = 0;
				m_deviceOn = false;
				if (onDevice)
				{
					onDevice(false);
				}
			}

			announce();
			filling = filling || buffered() < kLow;
			// refill in small steps so that requests are answered quickly
			for (int i = 0; i < 16 && filling; ++i)
			{
				filling = buffered() < kRing - kRing / 8 && decodeSome();
			}
		}
		if (m_deviceOn && onDevice)
		{
			onDevice(false);
		}
	}
}
