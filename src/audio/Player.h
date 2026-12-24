#pragma once

#include "audio/Output.h"
#include "audio/PlayQueue.h"
#include "db/Database.h"
#include "library/Library.h"
#include <functional>
#include <map>
#include <string>

namespace mp
{
	enum class GainMode
	{
		Off,
		Track,
		Album
	};

	float gainFactor(const Track &t, GainMode mode); // never pushes the peak over full scale

	// ties the queue to the engine, main thread only
	class Player
	{
		public:
			Player(const Library &library, Database &db);
			~Player();
			Player(const Player &) = delete;
			Player &operator=(const Player &) = delete;
			void setRoot(const std::string &root) { m_root = root; }

			void playTracks(const std::vector<int64_t> &tracks, std::optional<size_t> index);
			void playItem(uint64_t uid);
			void toggle();
			void play();
			void pause();
			void next();
			void previous();
			void seek(double sec);
			void stop();

			void playNext(const std::vector<int64_t> &tracks);
			void addToQueue(const std::vector<int64_t> &tracks);
			void removeItem(uint64_t uid);
			void moveItem(uint64_t uid, size_t to);
			void clearUpcoming();
			void setShuffle(bool on);
			void setRepeat(Repeat r);
			void setVolume(float v); // 0 … 1 as on the slider
			void setGainMode(GainMode m);

			const PlayQueue &queue() const { return m_queue; }
			const Track *current() const; // null when nothing is loaded
			bool playing() const { return m_playing; }
			double position() const;
			double duration() const;
			float volume() const { return m_volume; }
			bool soundAvailable() const { return m_output.available(); }
			void deviceAdded() { m_output.retry(); }

			void restore(); // queue, song and position of the last run, paused
			void save();

			std::function<void()> onChange; // song, state, queue or modes
			std::function<void(double)> onSeek;
			std::function<void(const std::string &)> onMessage;

		private:
			void handle(const EngineEvent &e);
			void start(uint64_t uid, double from, bool paused);
			void prepareNext(std::optional<uint64_t> skipBehind = std::nullopt);
			Source source(uint64_t uid);
			void failed(uint64_t uid, const std::string &why);
			void changed() const;

			const Library &m_library;
			Database &m_db;
			std::string m_root;
			PlayQueue m_queue;
			GainMode m_gain = GainMode::Track;
			float m_volume = 0.8f;
			bool m_playing = false;
			bool m_loaded = false; // the engine holds the current song
			double m_resumeAt = 0; // position while nothing is loaded
			int m_failures = 0; // in a row
			uint64_t m_lastToken = 0, m_currentToken = 0, m_nextToken = 0;
			uint64_t m_nextUid = 0;
			std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
			Output m_output;
	};
}
