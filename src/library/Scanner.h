#pragma once

#include "db/Database.h"
#include "library/Model.h"
#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace mp
{
	struct ScanResult
	{
		enum class State
		{
			Done,
			Stopped,
			FolderMissing // unplugged disk: nothing in the library was touched
		};
		State state = State::Done;
		int files = 0, read = 0, added = 0, moved = 0, missing = 0, failed = 0;
	};

	struct ScanEvents
	{
		std::function<void(std::vector<Track>)> changed; // new or updated rows, already saved
		std::function<void(int done, int total)> progress; // total 0 while folders are still being listed
	};

	// one read-only pass over the music folder, readAll ignores what the database already knows
	ScanResult scanFolder(Database &db, const std::string &root, bool readAll, const ScanEvents &events, const std::atomic<bool> &stop);

	// runs scanFolder on its own thread and reports on the main thread
	class Scanner
	{
		public:
			explicit Scanner(Database &db): m_db(db) {}
			~Scanner() { stop(); }
			Scanner(const Scanner &) = delete;
			Scanner &operator=(const Scanner &) = delete;
			void start(const std::string &root, bool readAll);
			void stop();
			bool running() const { return m_running; }
			int done() const { return m_done; }
			int total() const { return m_total; }
			std::function<void(std::vector<Track>)> onChanged;
			std::function<void(const ScanResult &)> onFinished;

		private:
			Database &m_db;
			std::thread m_thread;
			std::atomic<bool> m_stop{false};
			bool m_running = false; // main thread only
			int m_done = 0, m_total = 0;
			uint64_t m_run = 0; // results of an older run are dropped
	};
}
