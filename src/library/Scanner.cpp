#include "library/Scanner.h"
#include "core/Log.h"
#include "core/Tasks.h"
#include "core/Util.h"
#include "library/TagReader.h"
#include "library/Text.h"
#include <SDL3/SDL_thread.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace mp
{
	namespace
	{
		struct Found
		{
			std::string path; // relative
			int64_t size = 0, mtime = 0;
		};

		struct Listing
		{
			std::vector<Found> files;
			std::map<std::string, std::string> pictures; // folder -> its cover picture
			bool complete = true; // false when a folder could not be read
		};

		std::string slashed(const fs::path &p)
		{
			const std::u8string s = p.generic_u8string();
			return std::string(reinterpret_cast<const char *>(s.data()), s.size());
		}

		int64_t mtimeMs(const fs::directory_entry &e, std::error_code &ec)
		{
			const auto t = e.last_write_time(ec);
			if (ec)
			{
				return 0;
			}
			using namespace std::chrono;
			return duration_cast<milliseconds>(file_clock::to_sys(t).time_since_epoch()).count();
		}

		// lower is better, -1 for pictures that are not covers
		int coverRank(const std::string &name)
		{
			const std::string base = toLower(fileBaseName(name)), ext = fileSuffix(name);
			if (ext != "jpg" && ext != "jpeg" && ext != "png")
			{
				return -1;
			}
			static const std::vector<std::string> names = {"cover", "folder", "front"};
			const auto it = std::find(names.begin(), names.end(), base);
			return it == names.end() ? -1 : int(it - names.begin());
		}

		void list(const fs::path &dir, const std::string &rel, Listing &out, std::set<fs::path> &visited, const std::atomic<bool> &stop)
		{
			std::error_code ec;
			fs::directory_iterator it(dir, ec);
			if (ec)
			{
				log::warn("scan", "cannot read folder " + rel + ": " + ec.message());
				out.complete = false;
				return;
			}
			int bestRank = -1;
			for (const fs::directory_iterator end; it != end && !stop; it.increment(ec))
			{
				if (ec)
				{
					out.complete = false;
					return;
				}
				const fs::directory_entry &e = *it;
				const std::string name = slashed(e.path().filename());
				if (name.empty() || name[0] == '.')
				{
					continue;
				}
#ifdef __ANDROID__
				// the whole phone was chosen: sounds of the system and of other apps are no music
				static const std::set<std::string> kNoMusic = {"Android", "Alarms", "Notifications", "Ringtones", "Recordings", "DCIM"};
				if (rel.empty() && kNoMusic.count(name) && fs::is_directory(dir / "Android", ec))
				{
					continue;
				}
#endif
				const std::string path = rel.empty() ? name : rel + "/" + name;
				std::error_code fileEc;
				if (e.is_directory(fileEc))
				{
					// a link back to a parent folder must not run forever
					const fs::path real = fs::canonical(e.path(), fileEc);
					if (!fileEc && visited.insert(real).second)
					{
						list(e.path(), path, out, visited, stop);
					}
				}
				else if (isAudioFile(name))
				{
					Found f;
					f.path = path;
					f.size = int64_t(e.file_size(fileEc));
					if (!fileEc)
					{
						f.mtime = mtimeMs(e, fileEc);
					}
					if (fileEc)
					{
						log::warn("scan", "cannot read " + path + ": " + fileEc.message());
						out.complete = false;
						continue;
					}
					out.files.push_back(std::move(f));
				}
				else if (const int rank = coverRank(name); rank >= 0 && (bestRank < 0 || rank < bestRank))
				{
					bestRank = rank;
					out.pictures[rel] = path;
				}
			}
			if (ec)
			{
				out.complete = false;
			}
		}

		// what stays the same when a file moves
		std::string identity(int64_t size, const Tags &t)
		{
			return std::to_string(size) + "|" + std::to_string(t.durationMs) + "|" + t.title + "|" + t.artist + "|" + t.album;
		}
	}

	ScanResult scanFolder(Database &db, const std::string &root, bool readAll, const ScanEvents &events, const std::atomic<bool> &stop)
	{
		ScanResult result;
		std::error_code ec;
		const fs::path rootPath = u8path(root);
		if (root.empty() || !fs::is_directory(rootPath, ec))
		{
			result.state = ScanResult::State::FolderMissing;
			return result;
		}
		Listing listing;
		std::set<fs::path> visited{fs::canonical(rootPath, ec)};
		list(rootPath, "", listing, visited, stop);
		if (stop)
		{
			result.state = ScanResult::State::Stopped;
			return result;
		}
		std::sort(listing.files.begin(), listing.files.end(), [](const Found &a, const Found &b) { return a.path < b.path; });
		result.files = int(listing.files.size());

		const std::vector<Track> known = db.tracks();
		const bool hadMusic = std::any_of(known.begin(), known.end(), [](const Track &t) { return !t.missing; });
		if (listing.files.empty() && hadMusic)
		{
			// an empty mount point looks like a folder, the disk behind it is gone
			result.state = ScanResult::State::FolderMissing;
			return result;
		}

		std::unordered_map<std::string, const Track *> byPath;
		for (const Track &t : known)
		{
			byPath[t.path] = &t;
		}
		std::unordered_set<int64_t> present;
		std::vector<const Found *> toRead;
		std::vector<Track> changed;
		auto folderCover = [&](const std::string &path) -> std::string
		{
			const auto it = listing.pictures.find(parentDir(path));
			return it == listing.pictures.end() ? std::string() : "f:" + it->second;
		};
		for (const Found &f : listing.files)
		{
			const auto it = byPath.find(f.path);
			if (it == byPath.end())
			{
				toRead.push_back(&f);
				continue;
			}
			const Track &t = *it->second;
			present.insert(t.id);
			if (readAll || t.size != f.size || t.mtime != f.mtime)
			{
				toRead.push_back(&f);
				continue;
			}
			const std::string cover = startsWith(t.cover, "e:") ? t.cover : folderCover(f.path);
			if (t.missing || cover != t.cover)
			{
				Track copy = t;
				copy.missing = false;
				copy.cover = cover;
				changed.push_back(std::move(copy));
			}
		}
		auto flush = [&]
		{
			if (!changed.empty())
			{
				db.saveTracks(changed);
				if (events.changed)
				{
					events.changed(std::move(changed));
				}
				changed.clear();
			}
		};
		flush();

		// songs that are gone from their old place, a new file with the same content takes over their row
		std::unordered_multimap<std::string, const Track *> gone;
		for (const Track &t : known)
		{
			if (!present.count(t.id))
			{
				gone.emplace(identity(t.size, t.tags), &t);
			}
		}

		const int64_t now = nowMs();
		const bool firstImport = known.empty();
		int64_t lastFlush = now;
		const int total = int(toRead.size());
		for (int i = 0; i < total && !stop; ++i)
		{
			if (events.progress)
			{
				events.progress(i, total);
			}
			const Found &f = *toRead[size_t(i)];
			std::optional<Tags> tags = readTags(joinPath(root, f.path));
			++result.read;
			const auto old = byPath.find(f.path);
			if (!tags)
			{
				++result.failed;
				log::warn("scan", "no readable audio in " + f.path);
				if (old != byPath.end() && !old->second->missing)
				{
					// damaged since the last time: hide it like a missing file, the size makes the next scan look again
					Track copy = *old->second;
					copy.missing = true;
					copy.size = -1;
					changed.push_back(std::move(copy));
				}
				continue;
			}
			Track t;
			if (old != byPath.end())
			{
				t.id = old->second->id;
				t.added = old->second->added;
			}
			else if (const auto moved = gone.find(identity(f.size, *tags)); moved != gone.end())
			{
				t.id = moved->second->id;
				t.added = moved->second->added;
				present.insert(t.id);
				gone.erase(moved);
				++result.moved;
			}
			else
			{
				// the first import would give every song the same date, the file time keeps their order
				t.added = firstImport ? std::min(now, f.mtime) : now;
				++result.added;
			}
			t.path = f.path;
			t.size = f.size;
			t.mtime = f.mtime;
			t.cover = tags->coverHash.empty() ? folderCover(f.path) : "e:" + tags->coverHash;
			t.tags = std::move(*tags);
			changed.push_back(std::move(t));
			if (changed.size() >= 100 || nowMs() - lastFlush > 400)
			{
				flush();
				lastFlush = nowMs();
			}
		}
		flush();
		if (stop)
		{
			result.state = ScanResult::State::Stopped;
			return result;
		}
		if (listing.complete)
		{
			std::vector<int64_t> ids;
			for (const Track &t : known)
			{
				if (!t.missing && !present.count(t.id))
				{
					ids.push_back(t.id);
					Track copy = t;
					copy.missing = true;
					changed.push_back(std::move(copy));
				}
			}
			result.missing = int(ids.size());
			if (!ids.empty())
			{
				db.setMissing(ids, true);
				if (events.changed)
				{
					events.changed(std::move(changed));
				}
			}
		}
		if (events.progress)
		{
			events.progress(total, total);
		}
		return result;
	}

	void Scanner::start(const std::string &root, bool readAll)
	{
		stop();
		m_stop = false;
		m_running = true;
		m_done = m_total = 0;
		const uint64_t run = ++m_run;
		m_thread = std::thread([this, root, readAll, run]
		{
			lowerThreadPriority();
			const int64_t started = nowMs();
			int64_t lastProgress = 0;
			ScanEvents events;
			events.changed = [this, run](std::vector<Track> tracks)
			{
				MainQueue::post([this, run, tracks = std::move(tracks)]() mutable
				{
					if (run == m_run && onChanged)
					{
						onChanged(std::move(tracks));
					}
				});
			};
			events.progress = [this, run, &lastProgress](int done, int total)
			{
				const int64_t now = nowMs();
				if (now - lastProgress < 100 && done != total)
				{
					return;
				}
				lastProgress = now;
				MainQueue::post([this, run, done, total]
				{
					if (run == m_run)
					{
						m_done = done;
						m_total = total;
					}
				});
			};
			const ScanResult r = scanFolder(m_db, root, readAll, events, m_stop);
			log::info("scan", std::to_string(r.files) + " files, " + std::to_string(r.read) + " read, " + std::to_string(r.added) + " added, " + std::to_string(r.moved)
				+ " moved, " + std::to_string(r.missing) + " missing, " + std::to_string(r.failed) + " unreadable in " + std::to_string(nowMs() - started) + " ms"
				+ (r.state == ScanResult::State::FolderMissing ? " (folder not available)" : ""));
			MainQueue::post([this, run, r]
			{
				if (run == m_run)
				{
					m_running = false;
					if (onFinished)
					{
						onFinished(r);
					}
				}
			});
		});
	}

	void Scanner::stop()
	{
		m_stop = true;
		if (m_thread.joinable())
		{
			m_thread.join();
		}
		++m_run;
		m_running = false;
	}
}
