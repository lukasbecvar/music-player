#include "library/Library.h"
#include "core/Util.h"
#include "library/Text.h"
#include <algorithm>
#include <map>
#include <set>
#include <tuple>

namespace mp
{
	namespace
	{
		constexpr const char *kUnknownArtist = "Unknown artist";
		constexpr const char *kUnknownAlbum = "Unknown album";
		constexpr const char *kVarious = "Various artists";

		std::vector<std::string> words(const std::string &query)
		{
			return split(foldText(query), ' ');
		}

		bool matches(const std::string &text, const std::vector<std::string> &query)
		{
			return std::all_of(query.begin(), query.end(), [&](const std::string &w) { return text.find(w) != std::string::npos; });
		}

		template <typename T> int compare(const T &a, const T &b)
		{
			return a < b ? -1 : b < a ? 1 : 0;
		}

		// position inside an album
		int compareOrder(const Track &a, const Track &b)
		{
			// a missing disc number means disc 1; songs without a number go last, by file name
			const auto key = [](const Track &t)
			{
				return std::tuple(std::max(1, t.tags.disc), t.tags.track > 0 ? t.tags.track : 1 << 20);
			};
			if (const int c = compare(key(a), key(b)))
			{
				return c;
			}
			return compare(a.fileKey, b.fileKey);
		}
	}

	const char *Sorting::name(SortBy by)
	{
		static const char *names[] = {"title", "artist", "album", "year", "added", "length", "file"};
		return names[int(by)];
	}

	SortBy Sorting::parse(const std::string &n, SortBy fallback)
	{
		for (int i = 0; i <= int(SortBy::FileName); ++i)
		{
			if (n == name(SortBy(i)))
			{
				return SortBy(i);
			}
		}
		return fallback;
	}

	std::string Library::artistId(const std::string &name)
	{
		return foldText(name);
	}

	void Library::describe(Track &t) const
	{
		t.title = t.tags.title.empty() ? titleFromFileName(t.path) : t.tags.title;
		t.artists = splitArtists(t.tags.artist);
		if (t.artists.empty())
		{
			t.artists = {kUnknownArtist};
		}
		t.artist = join(t.artists, ", ");
		t.album = t.tags.album.empty() ? kUnknownAlbum : t.tags.album;
		t.titleKey = sortKey(t.title);
		t.artistKey = sortKey(t.artist);
		t.albumKey = sortKey(t.album);
		t.fileKey = sortKey(fileName(t.path));
		// the separator keeps a word from matching across two fields
		t.search = foldText(t.title) + '\n' + foldText(t.artist) + '\n' + foldText(t.album);
	}

	void Library::update(std::vector<Track> tracks)
	{
		for (Track &t : tracks)
		{
			describe(t);
			if (const auto old = m_tracks.find(t.id); old != m_tracks.end())
			{
				const auto p = m_paths.find(old->second.path);
				if (p != m_paths.end() && p->second == t.id)
				{
					m_paths.erase(p);
				}
			}
			m_paths[t.path] = t.id;
			m_tracks[t.id] = std::move(t);
		}
	}

	void Library::rebuild()
	{
		m_songs.clear();
		for (auto &[id, t] : m_tracks)
		{
			if (!t.missing)
			{
				m_songs.push_back(id);
			}
		}
		sort(m_songs, {SortBy::Title, false});
		groupAlbums();
		groupArtists();
		++m_revision;
	}

	void Library::groupAlbums()
	{
		// no album artist: decided per folder, one tagged neighbour names them all, different artists make a compilation
		struct Folder
		{
			std::set<std::string> tagged, artists;
			std::string taggedName;
		};
		std::map<std::pair<std::string, std::string>, Folder> folders;
		for (const int64_t id : m_songs)
		{
			const Track &t = m_tracks[id];
			if (t.tags.album.empty())
			{
				continue;
			}
			Folder &f = folders[{parentDir(t.path), foldText(t.album)}];
			if (t.tags.albumArtist.empty())
			{
				f.artists.insert(foldText(t.artists[0]));
			}
			else
			{
				f.tagged.insert(foldText(displayArtists(t.tags.albumArtist)));
				f.taggedName = displayArtists(t.tags.albumArtist);
			}
		}

		std::map<std::string, Album> albums;
		for (const int64_t id : m_songs)
		{
			Track &t = m_tracks[id];
			if (!t.tags.albumArtist.empty())
			{
				t.albumArtist = displayArtists(t.tags.albumArtist);
			}
			else
			{
				t.albumArtist = t.artists[0];
				if (!t.tags.album.empty())
				{
					const Folder &f = folders[{parentDir(t.path), foldText(t.album)}];
					if (f.tagged.size() == 1)
					{
						t.albumArtist = f.taggedName;
					}
					else if (f.artists.size() > 1)
					{
						t.albumArtist = kVarious;
					}
				}
			}
			t.albumId = foldText(t.albumArtist) + "\x1f" + foldText(t.album);
			Album &a = albums[t.albumId];
			if (a.tracks.empty())
			{
				a.id = t.albumId;
				a.title = t.album;
				a.artist = t.albumArtist;
			}
			a.tracks.push_back(id);
			a.durationMs += t.tags.durationMs;
			a.added = std::max(a.added, t.added);
			a.date = std::max(a.date, t.tags.date);
			a.discs = std::max(a.discs, t.tags.disc);
		}

		m_albums.clear();
		m_albumIndex.clear();
		for (auto &[id, a] : albums)
		{
			std::sort(a.tracks.begin(), a.tracks.end(), [&](int64_t x, int64_t y) { return compareOrder(m_tracks[x], m_tracks[y]) < 0; });
			for (const int64_t track : a.tracks)
			{
				if (!m_tracks[track].cover.empty())
				{
					a.coverTrack = track;
					break;
				}
			}
			a.titleKey = sortKey(a.title);
			a.artistKey = sortKey(a.artist);
			a.search = foldText(a.title) + '\n' + foldText(a.artist);
			m_albums.push_back(std::move(a));
		}
		std::sort(m_albums.begin(), m_albums.end(), [](const Album &a, const Album &b) { return std::tie(a.titleKey, a.id) < std::tie(b.titleKey, b.id); });
		for (size_t i = 0; i < m_albums.size(); ++i)
		{
			m_albumIndex[m_albums[i].id] = i;
		}
	}

	void Library::groupArtists()
	{
		std::map<std::string, Artist> artists;
		auto get = [&](const std::string &name) -> Artist &
		{
			Artist &a = artists[artistId(name)];
			if (a.id.empty())
			{
				a.id = artistId(name);
				a.name = name;
			}
			return a;
		};
		for (const int64_t id : m_songs)
		{
			for (const std::string &name : m_tracks[id].artists)
			{
				Artist &a = get(name);
				if (a.tracks.empty() || a.tracks.back() != id)
				{
					a.tracks.push_back(id);
				}
			}
		}
		for (const Album &album : m_albums)
		{
			if (artistId(album.artist) == artistId(kVarious))
			{
				continue;
			}
			// an album credited to several artists belongs to each of them
			for (const std::string &name : splitArtists(m_tracks[album.tracks[0]].tags.albumArtist.empty() ? album.artist : m_tracks[album.tracks[0]].tags.albumArtist))
			{
				Artist &a = get(name);
				if (a.albums.empty() || a.albums.back() != album.id)
				{
					a.albums.push_back(album.id);
				}
			}
		}
		m_artists.clear();
		m_artistIndex.clear();
		for (auto &[id, a] : artists)
		{
			std::sort(a.albums.begin(), a.albums.end(), [&](const std::string &x, const std::string &y)
			{
				const Album &ax = m_albums[m_albumIndex[x]], &ay = m_albums[m_albumIndex[y]];
				return ax.date != ay.date ? ax.date > ay.date : ax.titleKey < ay.titleKey;
			});
			for (const std::string &album : a.albums)
			{
				if (const int64_t cover = m_albums[m_albumIndex[album]].coverTrack)
				{
					a.coverTrack = cover;
					break;
				}
			}
			for (size_t i = 0; i < a.tracks.size() && !a.coverTrack; ++i)
			{
				a.coverTrack = m_tracks[a.tracks[i]].cover.empty() ? 0 : a.tracks[i];
			}
			a.key = sortKey(a.name);
			a.search = foldText(a.name);
			m_artists.push_back(std::move(a));
		}
		std::sort(m_artists.begin(), m_artists.end(), [](const Artist &a, const Artist &b) { return std::tie(a.key, a.id) < std::tie(b.key, b.id); });
		for (size_t i = 0; i < m_artists.size(); ++i)
		{
			m_artistIndex[m_artists[i].id] = i;
		}
	}

	const Track *Library::track(int64_t id) const
	{
		const auto it = m_tracks.find(id);
		return it == m_tracks.end() ? nullptr : &it->second;
	}

	const Track *Library::trackByPath(const std::string &path) const
	{
		const auto it = m_paths.find(path);
		return it == m_paths.end() ? nullptr : track(it->second);
	}

	const Album *Library::album(const std::string &id) const
	{
		const auto it = m_albumIndex.find(id);
		return it == m_albumIndex.end() ? nullptr : &m_albums[it->second];
	}

	const Artist *Library::artist(const std::string &id) const
	{
		const auto it = m_artistIndex.find(id);
		return it == m_artistIndex.end() ? nullptr : &m_artists[it->second];
	}

	void Library::sort(std::vector<int64_t> &ids, Sorting s) const
	{
		std::vector<const Track *> list;
		list.reserve(ids.size());
		for (const int64_t id : ids)
		{
			if (const Track *t = track(id))
			{
				list.push_back(t);
			}
		}
		auto primary = [&](const Track &a, const Track &b) -> int
		{
			switch (s.by)
			{
				case SortBy::Title: return compare(a.titleKey, b.titleKey);
				case SortBy::Artist: return compare(a.artistKey, b.artistKey);
				case SortBy::Album: return compare(a.albumKey, b.albumKey);
				case SortBy::Released: return compare(a.tags.date, b.tags.date);
				case SortBy::Added: return compare(a.added, b.added);
				case SortBy::Length: return compare(a.tags.durationMs, b.tags.durationMs);
				case SortBy::FileName: return compare(a.fileKey, b.fileKey);
			}
			return 0;
		};
		// ties read naturally in both directions: albums of one artist together, songs in album order
		auto rest = [&](const Track &a, const Track &b) -> int
		{
			if (s.by == SortBy::Artist || s.by == SortBy::Released || s.by == SortBy::Album)
			{
				if (const int c = compare(a.albumKey, b.albumKey))
				{
					return c;
				}
				if (const int c = compare(a.albumId, b.albumId))
				{
					return c;
				}
				if (const int c = compareOrder(a, b))
				{
					return c;
				}
			}
			if (const int c = compare(a.titleKey, b.titleKey))
			{
				return c;
			}
			if (const int c = compare(a.artistKey, b.artistKey))
			{
				return c;
			}
			return compare(a.id, b.id);
		};
		std::sort(list.begin(), list.end(), [&](const Track *a, const Track *b)
		{
			const int c = primary(*a, *b);
			return c ? (s.descending ? c > 0 : c < 0) : rest(*a, *b) < 0;
		});
		ids.clear();
		for (const Track *t : list)
		{
			ids.push_back(t->id);
		}
	}

	std::vector<int64_t> Library::filter(const std::vector<int64_t> &ids, const std::string &query) const
	{
		const auto w = words(query);
		if (w.empty())
		{
			return ids;
		}
		std::vector<int64_t> out;
		for (const int64_t id : ids)
		{
			const Track *t = track(id);
			if (t && matches(t->search, w))
			{
				out.push_back(id);
			}
		}
		return out;
	}

	std::vector<const Album *> Library::findAlbums(const std::string &query, Sorting s) const
	{
		const auto w = words(query);
		std::vector<const Album *> out;
		for (const Album &a : m_albums)
		{
			if (matches(a.search, w))
			{
				out.push_back(&a);
			}
		}
		std::stable_sort(out.begin(), out.end(), [&](const Album *a, const Album *b)
		{
			int c = 0;
			switch (s.by)
			{
				case SortBy::Artist: c = compare(a->artistKey, b->artistKey); break;
				case SortBy::Released: c = compare(a->date, b->date); break;
				case SortBy::Added: c = compare(a->added, b->added); break;
				case SortBy::Length: c = compare(a->durationMs, b->durationMs); break;
				default: c = compare(a->titleKey, b->titleKey); break;
			}
			return s.descending ? c > 0 : c < 0;
		});
		return out;
	}

	std::vector<const Artist *> Library::findArtists(const std::string &query) const
	{
		const auto w = words(query);
		std::vector<const Artist *> out;
		for (const Artist &a : m_artists)
		{
			if (matches(a.search, w))
			{
				out.push_back(&a);
			}
		}
		return out;
	}
}
