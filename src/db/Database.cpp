#include "db/Database.h"
#include "core/Log.h"
#include "core/Util.h"
#include "db/Stmt.h"

namespace mp
{
	namespace
	{
		constexpr int kSchema = 2;

		Stmt::Value gain(const std::optional<float> &g)
		{
			return g ? Stmt::Value(double(*g)) : Stmt::Value();
		}
	}

	Database::~Database()
	{
		if (m_db)
		{
			exec("PRAGMA optimize");
			sqlite3_close(m_db);
		}
	}

	bool Database::exec(const char *sql, std::string *error)
	{
		char *msg = nullptr;
		if (sqlite3_exec(m_db, sql, nullptr, nullptr, &msg) == SQLITE_OK)
		{
			return true;
		}
		const std::string text = msg ? msg : sqlite3_errmsg(m_db);
		sqlite3_free(msg);
		log::error("db", text);
		if (error)
		{
			*error = text;
		}
		return false;
	}

	bool Database::open(const std::string &path, std::string *error)
	{
		const std::lock_guard l(m_mutex);
		if (sqlite3_open(path.c_str(), &m_db) != SQLITE_OK)
		{
			*error = sqlite3_errmsg(m_db);
			sqlite3_close(m_db);
			m_db = nullptr;
			return false;
		}
		sqlite3_busy_timeout(m_db, 5000);
		exec("PRAGMA journal_mode = WAL");
		exec("PRAGMA synchronous = NORMAL");
		exec("PRAGMA foreign_keys = ON");
		return migrate(error);
	}

	bool Database::migrate(std::string *error)
	{
		int version = 0;
		{
			Stmt s(m_db, "PRAGMA user_version");
			if (s.step())
			{
				version = s.int32(0);
			}
		}
		if (version > kSchema)
		{
			*error = "the library was written by a newer version of Music Player";
			return false;
		}
		if (version == kSchema)
		{
			return true;
		}
		if (version == 1)
		{
			// had only the year; without its time every file looks changed and the next scan reads the whole date
			return exec(R"(
				BEGIN;
				ALTER TABLE tracks RENAME COLUMN year TO date;
				UPDATE tracks SET date = date * 10000, mtime = 0;
				PRAGMA user_version = 2;
				COMMIT;
			)", error);
		}
		return exec(R"(
			BEGIN;
			CREATE TABLE tracks (
				id INTEGER PRIMARY KEY,
				path TEXT NOT NULL UNIQUE,
				size INTEGER NOT NULL,
				mtime INTEGER NOT NULL,
				added INTEGER NOT NULL,
				missing INTEGER NOT NULL DEFAULT 0,
				title TEXT NOT NULL, artist TEXT NOT NULL, album TEXT NOT NULL, album_artist TEXT NOT NULL,
				track INTEGER NOT NULL, disc INTEGER NOT NULL, date INTEGER NOT NULL,
				duration_ms INTEGER NOT NULL,
				cover TEXT NOT NULL,
				track_gain REAL, album_gain REAL, track_peak REAL NOT NULL, album_peak REAL NOT NULL
			);
			CREATE TABLE playlists (
				id INTEGER PRIMARY KEY,
				name TEXT NOT NULL,
				created INTEGER NOT NULL
			);
			CREATE TABLE playlist_items (
				playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,
				position INTEGER NOT NULL,
				track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
				PRIMARY KEY (playlist_id, position)
			) WITHOUT ROWID;
			CREATE INDEX playlist_items_track ON playlist_items(track_id);
			CREATE TABLE state (key TEXT PRIMARY KEY, value TEXT NOT NULL) WITHOUT ROWID;
			PRAGMA user_version = 2;
			COMMIT;
		)", error);
	}

	std::vector<Track> Database::tracks()
	{
		const std::lock_guard l(m_mutex);
		std::vector<Track> out;
		Stmt s(m_db, "SELECT id, path, size, mtime, added, missing, title, artist, album, album_artist, track, disc, date, duration_ms, cover, "
			"track_gain, album_gain, track_peak, album_peak FROM tracks");
		while (s.step())
		{
			Track t;
			t.id = s.int64(0);
			t.path = s.text(1);
			t.size = s.int64(2);
			t.mtime = s.int64(3);
			t.added = s.int64(4);
			t.missing = s.int32(5) != 0;
			t.tags.title = s.text(6);
			t.tags.artist = s.text(7);
			t.tags.album = s.text(8);
			t.tags.albumArtist = s.text(9);
			t.tags.track = s.int32(10);
			t.tags.disc = s.int32(11);
			t.tags.date = s.int32(12);
			t.tags.durationMs = s.int64(13);
			t.cover = s.text(14);
			if (!s.isNull(15))
			{
				t.tags.trackGain = float(s.real(15));
			}
			if (!s.isNull(16))
			{
				t.tags.albumGain = float(s.real(16));
			}
			t.tags.trackPeak = float(s.real(17));
			t.tags.albumPeak = float(s.real(18));
			out.push_back(std::move(t));
		}
		return out;
	}

	void Database::saveTracks(std::vector<Track> &batch)
	{
		const std::lock_guard l(m_mutex);
		Transaction tx(m_db);
		Stmt insert(m_db, "INSERT INTO tracks (path, size, mtime, added, missing, title, artist, album, album_artist, track, disc, date, duration_ms, cover, "
			"track_gain, album_gain, track_peak, album_peak) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
		Stmt update(m_db, "UPDATE tracks SET path=?, size=?, mtime=?, added=?, missing=?, title=?, artist=?, album=?, album_artist=?, track=?, disc=?, date=?, "
			"duration_ms=?, cover=?, track_gain=?, album_gain=?, track_peak=?, album_peak=? WHERE id=?");
		std::vector<size_t> created;
		for (size_t i = 0; i < batch.size(); ++i)
		{
			Track &t = batch[i];
			Stmt &s = t.id ? update : insert;
			s.reset();
			s.bind(t.path, t.size, t.mtime, t.added, int(t.missing), t.tags.title, t.tags.artist, t.tags.album, t.tags.albumArtist, t.tags.track, t.tags.disc,
				t.tags.date, t.tags.durationMs, t.cover, gain(t.tags.trackGain), gain(t.tags.albumGain), double(t.tags.trackPeak), double(t.tags.albumPeak));
			if (t.id)
			{
				s.bindAt(19, t.id);
			}
			if (!s.run())
			{
				log::warn("db", "cannot save " + t.path + ": " + sqlite3_errmsg(m_db));
			}
			else if (!t.id)
			{
				t.id = sqlite3_last_insert_rowid(m_db);
				created.push_back(i);
			}
		}
		insert.reset();
		update.reset();
		if (!tx.commit())
		{
			for (const size_t i : created)
			{
				batch[i].id = 0;
			}
		}
	}

	void Database::setMissing(const std::vector<int64_t> &ids, bool missing)
	{
		const std::lock_guard l(m_mutex);
		Transaction tx(m_db);
		{
			Stmt s(m_db, "UPDATE tracks SET missing=? WHERE id=?");
			for (const int64_t id : ids)
			{
				s.reset();
				s.bind(int(missing), id).run();
			}
		}
		tx.commit();
	}

	void Database::setCovers(const std::vector<std::pair<int64_t, std::string>> &covers)
	{
		const std::lock_guard l(m_mutex);
		Transaction tx(m_db);
		{
			Stmt s(m_db, "UPDATE tracks SET cover=? WHERE id=?");
			for (const auto &[id, cover] : covers)
			{
				s.reset();
				s.bind(cover, id).run();
			}
		}
		tx.commit();
	}

	std::vector<Playlist> Database::playlists()
	{
		const std::lock_guard l(m_mutex);
		std::vector<Playlist> out;
		std::map<int64_t, size_t> index;
		Stmt s(m_db, "SELECT id, name FROM playlists ORDER BY created, id");
		while (s.step())
		{
			index[s.int64(0)] = out.size();
			out.push_back({s.int64(0), s.text(1), {}});
		}
		Stmt items(m_db, "SELECT playlist_id, track_id FROM playlist_items ORDER BY playlist_id, position");
		while (items.step())
		{
			out[index[items.int64(0)]].tracks.push_back(items.int64(1));
		}
		return out;
	}

	int64_t Database::createPlaylist(const std::string &name)
	{
		const std::lock_guard l(m_mutex);
		Stmt s(m_db, "INSERT INTO playlists (name, created) VALUES (?, ?)");
		return s.bind(name, nowMs()).run() ? sqlite3_last_insert_rowid(m_db) : 0;
	}

	void Database::renamePlaylist(int64_t id, const std::string &name)
	{
		const std::lock_guard l(m_mutex);
		Stmt(m_db, "UPDATE playlists SET name=? WHERE id=?").bind(name, id).run();
	}

	void Database::deletePlaylist(int64_t id)
	{
		const std::lock_guard l(m_mutex);
		Stmt(m_db, "DELETE FROM playlists WHERE id=?").bind(id).run();
	}

	bool Database::setPlaylistTracks(int64_t id, const std::vector<int64_t> &tracks)
	{
		const std::lock_guard l(m_mutex);
		Transaction tx(m_db);
		bool ok = Stmt(m_db, "DELETE FROM playlist_items WHERE playlist_id=?").bind(id).run();
		{
			Stmt s(m_db, "INSERT INTO playlist_items (playlist_id, position, track_id) VALUES (?,?,?)");
			for (size_t i = 0; i < tracks.size() && ok; ++i)
			{
				s.reset();
				ok = s.bind(id, int64_t(i), tracks[i]).run();
			}
		}
		return ok && tx.commit();
	}

	std::string Database::state(const std::string &key)
	{
		const std::lock_guard l(m_mutex);
		Stmt s(m_db, "SELECT value FROM state WHERE key=?");
		return s.bind(key).step() ? s.text(0) : std::string();
	}

	void Database::setState(const std::string &key, const std::string &value)
	{
		const std::lock_guard l(m_mutex);
		Stmt(m_db, "INSERT INTO state (key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value=excluded.value").bind(key, value).run();
	}
}
