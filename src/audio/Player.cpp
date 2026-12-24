#include "audio/Player.h"
#include "core/Log.h"
#include "core/Tasks.h"
#include "core/Util.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>

namespace mp
{
	namespace
	{
		constexpr int kMaxFailures = 5;
	}

	float gainFactor(const Track &t, GainMode mode)
	{
		if (mode == GainMode::Off)
		{
			return 1.f;
		}
		const bool album = mode == GainMode::Album ? t.tags.albumGain.has_value() : !t.tags.trackGain.has_value();
		const std::optional<float> db = album ? t.tags.albumGain : t.tags.trackGain;
		if (!db)
		{
			return 1.f;
		}
		const float peak = album ? t.tags.albumPeak : t.tags.trackPeak;
		const float factor = std::pow(10.f, std::clamp(*db, -30.f, 15.f) / 20.f);
		return std::min(factor, peak > 0 ? 1.f / peak : 1.f); // louder only when the peak is known to fit
	}

	Player::Player(const Library &library, Database &db): m_library(library), m_db(db), m_output([this, alive = std::weak_ptr<bool>(m_alive)](EngineEvent e)
	{
		MainQueue::post([this, alive, e]
		{
			if (alive.lock())
			{
				handle(e);
			}
		});
	})
	{
		setVolume(m_volume);
	}

	Player::~Player()
	{
		if (const uint64_t n = m_output.engine().underruns())
		{
			log::warn("audio", "the sound ran dry " + std::to_string(n) + "×");
		}
		m_alive.reset();
	}

	const Track *Player::current() const
	{
		const PlayQueue::Item *i = m_queue.current();
		return i ? m_library.track(i->track) : nullptr;
	}

	double Player::position() const
	{
		if (!m_loaded)
		{
			return m_resumeAt;
		}
		const double d = duration(), p = const_cast<Output &>(m_output).engine().position();
		return d > 0 ? std::min(p, d) : p;
	}

	double Player::duration() const
	{
		const Track *t = current();
		return t ? double(t->tags.durationMs) / 1000 : 0;
	}

	void Player::changed() const
	{
		if (onChange)
		{
			onChange();
		}
	}

	Source Player::source(uint64_t uid)
	{
		Source s;
		s.token = ++m_lastToken;
		const PlayQueue::Item *i = m_queue.item(uid);
		if (const Track *t = i ? m_library.track(i->track) : nullptr)
		{
			s.path = joinPath(m_root, t->path);
			s.gain = gainFactor(*t, m_gain);
		}
		return s;
	}

	void Player::start(uint64_t uid, double from, bool paused)
	{
		m_queue.select(uid);
		Source s = source(uid);
		m_currentToken = s.token;
		m_loaded = true;
		m_playing = !paused;
		m_output.engine().play(std::move(s), from, paused);
		prepareNext();
		changed();
	}

	void Player::prepareNext(std::optional<uint64_t> skipBehind)
	{
		if (!m_loaded)
		{
			return;
		}
		const std::optional<uint64_t> uid = skipBehind ? m_queue.after(*skipBehind) : m_queue.following(true);
		if (!uid || (skipBehind && *uid == *skipBehind))
		{
			m_nextUid = m_nextToken = 0;
			m_output.engine().setNext(std::nullopt);
			return;
		}
		Source s = source(*uid);
		m_nextUid = *uid;
		m_nextToken = s.token;
		m_output.engine().setNext(std::move(s));
	}

	void Player::handle(const EngineEvent &e)
	{
		switch (e.kind)
		{
			case EngineEvent::Kind::Started:
				if (e.token != m_nextToken || !m_queue.item(m_nextUid))
				{
					return; // replaced in the meantime
				}
				m_failures = 0;
				m_currentToken = m_nextToken;
				m_queue.select(m_nextUid);
				prepareNext();
				changed();
				break;
			case EngineEvent::Kind::Finished:
				if (e.token != m_currentToken)
				{
					return;
				}
				// the end of the queue: stay on the last song, ready to start it again
				m_failures = 0;
				m_playing = false;
				m_loaded = false;
				m_resumeAt = 0;
				m_output.engine().stop();
				changed();
				break;
			case EngineEvent::Kind::Failed:
				if (e.token == m_currentToken)
				{
					const PlayQueue::Item *i = m_queue.current();
					const bool wasPlaying = m_playing;
					failed(i ? i->uid : 0, e.message);
					const auto nextUid = m_queue.following(false);
					if (m_failures >= kMaxFailures || !nextUid || !wasPlaying)
					{
						if (m_failures >= kMaxFailures && onMessage)
						{
							onMessage("Playback stopped after 5 songs that could not be played");
						}
						m_failures = 0;
						m_playing = m_loaded = false;
						m_resumeAt = 0;
						m_output.engine().stop();
						changed();
						return;
					}
					start(*nextUid, 0, false);
				}
				else if (e.token == m_nextToken)
				{
					const uint64_t bad = m_nextUid;
					failed(bad, e.message);
					if (m_failures >= kMaxFailures)
					{
						m_nextUid = m_nextToken = 0; // plays to the end of this song and stops
						return;
					}
					prepareNext(bad);
				}
				break;
		}
	}

	void Player::failed(uint64_t uid, const std::string &why)
	{
		++m_failures;
		const PlayQueue::Item *i = m_queue.item(uid);
		const Track *t = i ? m_library.track(i->track) : nullptr;
		log::warn("player", "skipped " + (t ? t->path : std::string("?")) + ": " + why);
		if (onMessage && t)
		{
			onMessage("Skipped \"" + t->title + "\": " + why);
		}
	}

	void Player::playTracks(const std::vector<int64_t> &tracks, std::optional<size_t> index)
	{
		if (tracks.empty())
		{
			return;
		}
		m_failures = 0;
		m_queue.set(tracks, index);
		start(m_queue.current()->uid, 0, false);
	}

	void Player::playItem(uint64_t uid)
	{
		if (m_queue.item(uid))
		{
			m_failures = 0;
			start(uid, 0, false);
		}
	}

	void Player::play()
	{
		const PlayQueue::Item *i = m_queue.current();
		if (!i || m_playing)
		{
			return;
		}
		m_failures = 0;
		if (!m_loaded)
		{
			start(i->uid, m_resumeAt, false);
			return;
		}
		m_playing = true;
		m_output.engine().setPaused(false);
		changed();
	}

	void Player::pause()
	{
		if (m_playing)
		{
			m_playing = false;
			m_output.engine().setPaused(true);
			changed();
			save();
		}
	}

	void Player::toggle()
	{
		m_playing ? pause() : play();
	}

	void Player::next()
	{
		if (const auto uid = m_queue.following(false))
		{
			m_failures = 0;
			start(*uid, 0, !m_playing);
		}
		else if (m_queue.current())
		{
			m_playing = m_loaded = false;
			m_resumeAt = 0;
			m_output.engine().stop();
			changed();
		}
	}

	void Player::previous()
	{
		if (position() > 3)
		{
			seek(0);
			return;
		}
		if (const auto uid = m_queue.previous())
		{
			m_failures = 0;
			start(*uid, 0, !m_playing);
		}
	}

	void Player::seek(double sec)
	{
		if (!m_queue.current())
		{
			return;
		}
		const double d = duration();
		sec = std::max(0.0, d > 0 ? std::min(sec, d) : sec);
		if (m_loaded)
		{
			m_output.engine().seek(sec);
		}
		else
		{
			m_resumeAt = sec;
		}
		if (onSeek)
		{
			onSeek(sec);
		}
		changed();
	}

	void Player::stop()
	{
		m_queue.clear();
		m_playing = m_loaded = false;
		m_resumeAt = 0;
		m_output.engine().stop();
		changed();
	}

	void Player::playNext(const std::vector<int64_t> &tracks)
	{
		const bool idle = !m_queue.current();
		m_queue.playNext(tracks);
		if (!idle)
		{
			prepareNext();
		}
		changed();
	}

	void Player::addToQueue(const std::vector<int64_t> &tracks)
	{
		m_queue.append(tracks);
		prepareNext();
		changed();
	}

	void Player::removeItem(uint64_t uid)
	{
		const PlayQueue::Item *cur = m_queue.current();
		const bool playingIt = cur && cur->uid == uid;
		const bool last = playingIt && m_queue.index() + 1 >= m_queue.items().size();
		m_queue.remove(uid);
		if (!playingIt)
		{
			prepareNext();
			changed();
		}
		else if (m_queue.current() && !last)
		{
			start(m_queue.current()->uid, 0, !m_playing);
		}
		else
		{
			m_playing = m_loaded = false;
			m_resumeAt = 0;
			m_output.engine().stop();
			changed();
		}
	}

	void Player::moveItem(uint64_t uid, size_t to)
	{
		m_queue.move(uid, to);
		prepareNext();
		changed();
	}

	void Player::clearUpcoming()
	{
		m_queue.clearUpcoming();
		prepareNext();
		changed();
	}

	void Player::setShuffle(bool on)
	{
		m_queue.setShuffle(on);
		prepareNext();
		changed();
	}

	void Player::setRepeat(Repeat r)
	{
		m_queue.setRepeat(r);
		prepareNext();
		changed();
	}

	void Player::setVolume(float v)
	{
		m_volume = std::clamp(v, 0.f, 1.f);
		m_output.engine().setVolume(m_volume * m_volume); // closer to how loudness is heard than a straight line
		changed();
	}

	void Player::setGainMode(GainMode m)
	{
		if (m == m_gain)
		{
			return;
		}
		m_gain = m;
		if (m_loaded && m_queue.current())
		{
			start(m_queue.current()->uid, position(), !m_playing); // the buffered sound has the old gain
		}
	}

	void Player::save()
	{
		const nlohmann::json j = {{"queue", m_queue.save()}, {"position", position()}};
		m_db.setState("player", j.dump());
	}

	void Player::restore()
	{
		const auto j = nlohmann::json::parse(m_db.state("player"), nullptr, false);
		if (!j.is_object() || !j.contains("queue") || !j["queue"].is_string() || !m_queue.load(j["queue"].get<std::string>()))
		{
			return;
		}
		if (j.contains("position") && j["position"].is_number() && m_queue.current())
		{
			m_resumeAt = std::max(0.0, j["position"].get<double>());
		}
		changed();
	}
}
