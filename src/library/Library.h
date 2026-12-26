#pragma once

#include "library/Model.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace mp
{
	enum class SortBy
	{
		Title,
		Artist,
		Album,
		Released,
		Added,
		Length,
		FileName
	};

	struct Sorting
	{
		SortBy by = SortBy::Title;
		bool descending = false;
		bool operator==(const Sorting &) const = default;
		static const char *name(SortBy by);
		static SortBy parse(const std::string &name, SortBy fallback);
	};

	// all songs in memory grouped into albums and artists, main thread only
	class Library
	{
		public:
			void update(std::vector<Track> tracks); // adds or replaces, call rebuild() afterwards
			void rebuild();
			uint64_t revision() const { return m_revision; } // grows with every rebuild

			const Track *track(int64_t id) const; // also missing ones
			const Track *trackByPath(const std::string &path) const;
			const Album *album(const std::string &id) const;
			const Artist *artist(const std::string &id) const;
			const std::vector<int64_t> &songs() const { return m_songs; } // present songs, by title
			const std::vector<Album> &albums() const { return m_albums; } // by title
			const std::vector<Artist> &artists() const { return m_artists; } // by name
			bool empty() const { return m_songs.empty(); }
			static std::string artistId(const std::string &name);

			void sort(std::vector<int64_t> &ids, Sorting s) const;
			std::vector<int64_t> filter(const std::vector<int64_t> &ids, const std::string &query) const; // every word in title, artist or album
			std::vector<const Album *> findAlbums(const std::string &query, Sorting s) const;
			std::vector<const Artist *> findArtists(const std::string &query) const;

		private:
			void describe(Track &t) const;
			void groupAlbums();
			void groupArtists();
			std::unordered_map<int64_t, Track> m_tracks;
			std::unordered_map<std::string, int64_t> m_paths;
			std::vector<int64_t> m_songs;
			std::vector<Album> m_albums;
			std::vector<Artist> m_artists;
			std::unordered_map<std::string, size_t> m_albumIndex, m_artistIndex;
			uint64_t m_revision = 0;
	};
}
