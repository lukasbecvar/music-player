#pragma once

#include "library/Model.h"
#include <map>
#include <mutex>
#include <string>
#include <vector>

struct sqlite3;

namespace mp
{
	// songs, playlists and the saved queue; every call locks, the scanner and the window share one connection
	class Database
	{
		public:
			Database() = default;
			~Database();
			Database(const Database &) = delete;
			Database &operator=(const Database &) = delete;
			[[nodiscard]] bool open(const std::string &path, std::string *error);

			std::vector<Track> tracks();
			void saveTracks(std::vector<Track> &batch); // in one transaction; new rows (id 0) get their id
			void setMissing(const std::vector<int64_t> &ids, bool missing);
			void setCovers(const std::vector<std::pair<int64_t, std::string>> &covers);

			std::vector<Playlist> playlists();
			int64_t createPlaylist(const std::string &name); // 0 on failure
			void renamePlaylist(int64_t id, const std::string &name);
			void deletePlaylist(int64_t id);
			bool setPlaylistTracks(int64_t id, const std::vector<int64_t> &tracks);

			std::string state(const std::string &key);
			void setState(const std::string &key, const std::string &value);

		private:
			bool exec(const char *sql, std::string *error = nullptr);
			[[nodiscard]] bool migrate(std::string *error);
			std::mutex m_mutex;
			sqlite3 *m_db = nullptr;
	};
}
