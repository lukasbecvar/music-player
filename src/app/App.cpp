#include "app/App.h"
#include "app/Screens.h"
#include "core/Log.h"
#include "core/Tasks.h"
#include "core/Util.h"
#include "library/Playlists.h"
#ifdef __ANDROID__
#include "platform/Android.h"
#endif
#include <algorithm>
#include <cmath>

namespace mp
{
	std::string View::key() const
	{
		static const char *names[] = {"songs", "albums", "album", "artists", "artist", "playlist", "queue", "settings", "playlists"};
		std::string k = names[int(kind)];
		if (!id.empty())
		{
			k += ":" + id;
		}
		if (playlist)
		{
			k += ":" + std::to_string(playlist);
		}
		return k;
	}

	App::App(SDL_Window *w, SDL_Renderer *renderer, const std::string &data, const std::string &configDir, const std::string &cache): window(w), scanner(db), covers(renderer, joinPath(cache, "covers")), dataDir(data), cacheDir(joinPath(cache, "covers"))
	{
		settings.load(joinPath(configDir, "settings.json"));
	}

	App::~App()
	{
		m_alive.reset();
		scanner.stop();
		m_media.reset();
		player.reset();
	}

	bool App::init(std::string *error)
	{
		if (!db.open(joinPath(dataDir, "library.db"), error))
		{
			return false;
		}
		library.update(db.tracks());
		library.rebuild();
		m_playlists = db.playlists();
		covers.setRoot(settings.musicDir);

		player = std::make_unique<Player>(library, db);
		player->setRoot(settings.musicDir);
		setVolume(float(settings.volume) / 100);
		applyGain();
		player->restore();
		player->onMessage = [this](const std::string &m) { toast(m); };

		MediaControls::Actions a;
		a.play = [this] { player->play(); };
		a.pause = [this] { player->pause(); };
		a.toggle = [this] { player->toggle(); };
		a.next = [this] { player->next(); };
		a.previous = [this] { player->previous(); };
		a.stop = [this]
		{
			player->pause();
			player->seek(0);
		};
		a.raise = [this]
		{
			SDL_RestoreWindow(window);
			SDL_RaiseWindow(window);
		};
		a.quit = [this] { requestQuit(); };
		a.seekTo = [this](double s) { player->seek(s); };
		a.seekBy = [this](double s)
		{
			const double to = player->position() + s;
			player->duration() > 0 && to > player->duration() ? player->next() : player->seek(to);
		};
		a.volume = [this](double v) { setVolume(float(v)); };
		a.shuffle = [this](bool on) { player->setShuffle(on); };
		a.repeat = [this](int r) { player->setRepeat(Repeat(r)); };
		m_media = std::make_unique<MediaControls>(std::move(a));
		player->onChange = [this] { publish(); };
		player->onSeek = [this](double s) { m_media->seeked(s); };
		covers.onLoaded = [this] { publish(); };
		publish();

		scanner.onChanged = [this](std::vector<Track> tracks)
		{
			library.update(std::move(tracks));
			m_libraryDirty = true;
		};
		scanner.onFinished = [this](const ScanResult &r)
		{
			m_folderMissing = r.state == ScanResult::State::FolderMissing;
			m_libraryDirty = true;
			m_lastRebuild = 0;
			if (r.state == ScanResult::State::Done && (r.added || r.missing || r.moved))
			{
				std::vector<std::string> parts;
				if (r.added)
				{
					parts.push_back(formatCount(r.added, "song added", "songs added"));
				}
				if (r.moved)
				{
					parts.push_back(formatCount(r.moved, "moved", "moved"));
				}
				if (r.missing)
				{
					parts.push_back(formatCount(r.missing, "missing", "missing"));
				}
				toast(join(parts, ", "));
			}
			if (r.failed)
			{
				toast(formatCount(r.failed, "file", "files") + " could not be read, see the log");
			}
		};
		if (!settings.musicDir.empty())
		{
			scan();
		}

		const std::string &last = settings.lastView;
		if (last == "albums")
		{
			m_view.kind = View::Kind::Albums;
		}
		else if (last == "artists")
		{
			m_view.kind = View::Kind::Artists;
		}
		else if (last == "playlists" && touch)
		{
			m_view.kind = View::Kind::Playlists;
		}
		else if (last == "queue")
		{
			m_view.kind = View::Kind::Queue;
		}
		else if (startsWith(last, "playlist:"))
		{
			const int64_t id = std::atoll(last.c_str() + 9);
			if (playlist(id))
			{
				m_view = {View::Kind::Playlist, {}, id};
			}
		}
		return true;
	}

	void App::shutdown()
	{
		scanner.stop();
		saveState();
	}

	void App::background()
	{
		covers.setSuspended(true);
		saveState(); // the system may end the app without asking
	}

	void App::foreground()
	{
		covers.setSuspended(false);
		// music copied to the phone meanwhile
		if (!settings.musicDir.empty() && !m_folderMissing && !scanner.running() && nowMs() - m_lastScan > 60000)
		{
			scan();
		}
	}

	void App::tick()
	{
		const int64_t now = nowMs();
		if (player->playing() && now - m_lastSave > 15000)
		{
			player->save(); // a crash loses a few seconds at most
			m_lastSave = now;
		}
	}

	void App::saveState()
	{
		player->save();
		switch (m_view.kind)
		{
			case View::Kind::Albums:
			case View::Kind::Artists:
			case View::Kind::Playlists:
			case View::Kind::Queue:
			case View::Kind::Playlist: settings.lastView = m_view.key(); break;
			default: settings.lastView = "songs"; break;
		}
		settings.save();
	}

	void App::publish()
	{
		MediaState s;
		if (const Track *t = player->current())
		{
			s.song = player->queue().current()->uid;
			s.title = t->title;
			s.album = t->album;
			s.albumArtist = t->albumArtist;
			s.artists = t->artists;
			s.coverFile = covers.file(*t);
			if (s.coverFile.empty())
			{
				covers.prepare(*t);
			}
			s.trackNumber = t->tags.track;
			s.duration = player->duration();
			SDL_SetWindowTitle(window, (t->title + " · " + t->artist).c_str());
		}
		else
		{
			SDL_SetWindowTitle(window, kAppName);
		}
		s.position = player->position();
		s.volume = player->volume();
		s.playing = player->playing();
		s.shuffle = player->queue().shuffle();
		s.repeat = int(player->queue().repeat());
		s.canNext = player->queue().following(false).has_value();
		s.canPrevious = player->queue().current() != nullptr;
		if (m_media)
		{
			m_media->update(s);
		}
	}

	void App::go(const View &v)
	{
		m_nowPlaying = false;
		if (v == m_view)
		{
			return;
		}
		m_back.push_back(m_view);
		if (m_back.size() > 100)
		{
			m_back.erase(m_back.begin());
		}
		m_forward.clear();
		// a search belongs to the lists it filters, opening a result keeps it for the way back
		if (v.kind != View::Kind::Album && v.kind != View::Kind::Artist)
		{
			search.clear();
		}
		m_view = v;
		selected.clear();
		coverCacheBytes = -1;
	}

	void App::goTab(View::Kind kind)
	{
		go({kind});
		m_forward.clear();
		m_back.clear();
		if (kind != View::Kind::Songs)
		{
			m_back.push_back({});
		}
	}

	void App::openNowPlaying()
	{
		m_nowPlaying = touch && player->current();
	}

	bool App::backPressed(Ui &ui)
	{
		if (ui.menuOpen())
		{
			ui.closeMenu();
		}
		else if (dialog.kind != Dialog::Kind::None)
		{
			dialog = {};
			ui.blur();
		}
		else if (m_nowPlaying)
		{
			m_nowPlaying = false;
		}
		else if (ui.textInputActive() || !search.empty())
		{
			search.clear();
			ui.blur();
		}
		else if (canBack())
		{
			back();
		}
		else
		{
			return false;
		}
		return true;
	}

	void App::back()
	{
		if (!m_back.empty())
		{
			m_forward.push_back(m_view);
			m_view = m_back.back();
			m_back.pop_back();
			selected.clear();
		}
	}

	void App::forward()
	{
		if (!m_forward.empty())
		{
			m_back.push_back(m_view);
			m_view = m_forward.back();
			m_forward.pop_back();
			selected.clear();
		}
	}

	void App::setMusicDir(const std::string &dir)
	{
		std::string d = trim(dir);
		while (d.size() > 1 && (d.back() == '/' || d.back() == '\\'))
		{
			d.pop_back();
		}
		std::error_code ec;
		if (!std::filesystem::is_directory(u8path(d), ec))
		{
			toast("This folder does not exist");
			return;
		}
		player->pause();
		settings.musicDir = d;
		settings.save();
		m_folderMissing = false;
		player->setRoot(d);
		covers.setRoot(d);
		scan();
	}

	void App::withMusicAccess(std::function<void()> then)
	{
#ifdef __ANDROID__
		if (!android::musicAccess())
		{
			android::askMusicAccess([this, alive = std::weak_ptr<bool>(m_alive), then](bool granted)
			{
				if (!alive.lock())
				{
					return;
				}
				m_accessDenied = !granted;
				if (granted)
				{
					then();
				}
				else
				{
					m_folderMissing = true;
				}
			});
			return;
		}
		m_accessDenied = false;
#endif
		then();
	}

	void App::chooseMusicDir()
	{
#ifdef __ANDROID__
		withMusicAccess([this]
		{
			android::pick(android::Pick::Folder, {}, [this, alive = std::weak_ptr<bool>(m_alive)](const std::vector<std::string> &paths, bool failed)
			{
				if (!alive.lock())
				{
					return;
				}
				if (failed)
				{
					toast("Only folders of the phone or a memory card can be used");
				}
				else if (!paths.empty())
				{
					setMusicDir(paths[0]);
				}
			});
		});
#else
		struct Request
		{
			App *app;
			std::weak_ptr<bool> alive;
		};
		SDL_ShowOpenFolderDialog([](void *data, const char *const *files, int)
		{
			const std::unique_ptr<Request> r(static_cast<Request *>(data));
			const std::string path = files && files[0] ? files[0] : "", problem = files ? "" : SDL_GetError();
			MainQueue::post([app = r->app, alive = r->alive, path, problem]
			{
				if (!alive.lock())
				{
					return;
				}
				if (!problem.empty())
				{
					log::warn("app", "folder dialog: " + problem);
					app->toast("The folder dialog cannot be opened, type the path instead");
				}
				else if (!path.empty())
				{
					app->setMusicDir(path);
				}
			});
		}, std::make_unique<Request>(Request{this, m_alive}).release(), window, settings.musicDir.empty() ? nullptr : settings.musicDir.c_str(), false);
#endif
	}

	void App::scan(bool readAll)
	{
		if (settings.musicDir.empty())
		{
			return;
		}
		withMusicAccess([this, readAll]
		{
			m_folderMissing = false;
			m_lastScan = nowMs();
			covers.setRoot(settings.musicDir);
			scanner.start(settings.musicDir, readAll);
		});
	}

	const Playlist *App::playlist(int64_t id) const
	{
		const auto it = std::find_if(m_playlists.begin(), m_playlists.end(), [&](const Playlist &p) { return p.id == id; });
		return it == m_playlists.end() ? nullptr : &*it;
	}

	int64_t App::createPlaylist(const std::string &name, const std::vector<int64_t> &tracks)
	{
		const int64_t id = db.createPlaylist(name);
		if (!id)
		{
			toast("The playlist could not be created");
			return 0;
		}
		db.setPlaylistTracks(id, tracks);
		m_playlists.push_back({id, name, tracks});
		return id;
	}

	void App::setPlaylistTracks(int64_t id, std::vector<int64_t> tracks)
	{
		for (Playlist &p : m_playlists)
		{
			if (p.id == id)
			{
				if (db.setPlaylistTracks(id, tracks))
				{
					p.tracks = std::move(tracks);
				}
				else
				{
					toast("The playlist could not be saved");
				}
			}
		}
	}

	void App::addToPlaylist(int64_t id, const std::vector<int64_t> &tracks)
	{
		const Playlist *p = playlist(id);
		if (!p || tracks.empty())
		{
			return;
		}
		std::vector<int64_t> all = p->tracks;
		all.insert(all.end(), tracks.begin(), tracks.end());
		const std::string name = p->name;
		setPlaylistTracks(id, std::move(all));
		toast(formatCount(int64_t(tracks.size()), "song", "songs") + " added to " + name);
	}

	void App::renamePlaylist(int64_t id, const std::string &name)
	{
		for (Playlist &p : m_playlists)
		{
			if (p.id == id)
			{
				db.renamePlaylist(id, name);
				p.name = name;
			}
		}
	}

	void App::deletePlaylist(int64_t id)
	{
		db.deletePlaylist(id);
		std::erase_if(m_playlists, [&](const Playlist &p) { return p.id == id; });
		const auto gone = [&](const View &v)
		{
			return v.kind == View::Kind::Playlist && v.playlist == id;
		};
		std::erase_if(m_back, gone);
		std::erase_if(m_forward, gone);
		if (gone(m_view))
		{
			m_view = {};
		}
	}

	namespace
	{
		constexpr SDL_DialogFileFilter kM3u[] = {{"Playlists", "m3u8;m3u"}, {"All files", "*"}};
	}

	void App::importPlaylist()
	{
#ifdef __ANDROID__
		android::pick(android::Pick::OpenPlaylists, {}, [this, alive = std::weak_ptr<bool>(m_alive)](const std::vector<std::string> &files, bool)
		{
			for (const std::string &f : files)
			{
				if (alive.lock())
				{
					importPlaylistFile(f);
				}
			}
		});
#else
		struct Request
		{
			App *app;
			std::weak_ptr<bool> alive;
		};
		SDL_ShowOpenFileDialog([](void *data, const char *const *files, int)
		{
			const std::unique_ptr<Request> r(static_cast<Request *>(data));
			std::vector<std::string> paths;
			for (; files && *files; ++files)
			{
				paths.emplace_back(*files);
			}
			MainQueue::post([app = r->app, alive = r->alive, paths]
			{
				if (alive.lock())
				{
					for (const std::string &p : paths)
					{
						app->importPlaylistFile(p);
					}
				}
			});
		}, std::make_unique<Request>(Request{this, m_alive}).release(), window, kM3u, 2, nullptr, true);
#endif
	}

	void App::importPlaylistFile(const std::string &path)
	{
		const auto file = readFile(path);
		if (!file)
		{
			toast("The playlist file cannot be read");
			return;
		}
		std::string name = path;
#ifdef __ANDROID__
		// an address without a folder, relative entries count from the music folder
		name = joinPath(settings.musicDir, startsWith(path, "content:") ? android::displayName(path) : fileName(path));
#endif
		const M3uImport in = readM3u(library, std::string_view(reinterpret_cast<const char *>(file->data()), file->size()), settings.musicDir, name);
		if (in.tracks.empty())
		{
			toast("No song of this playlist is in the library");
			return;
		}
		if (const int64_t id = createPlaylist(fileBaseName(name), in.tracks))
		{
			go({View::Kind::Playlist, {}, id});
			toast(formatCount(int64_t(in.tracks.size()), "song", "songs") + " imported" + (in.notFound ? ", " + std::to_string(in.notFound) + " not found" : ""));
		}
	}

	void App::exportPlaylist(int64_t id)
	{
		const Playlist *p = playlist(id);
		if (!p)
		{
			return;
		}
		struct Request
		{
			App *app;
			std::weak_ptr<bool> alive;
			int64_t id;
		};
		std::string name = p->name;
		for (char &c : name)
		{
			if (std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos)
			{
				c = '_';
			}
		}
#ifdef __ANDROID__
		android::pick(android::Pick::SavePlaylist, name + ".m3u8", [this, id, alive = std::weak_ptr<bool>(m_alive)](const std::vector<std::string> &files, bool)
		{
			const Playlist *pl = alive.lock() && !files.empty() ? playlist(id) : nullptr;
			if (!pl)
			{
				return;
			}
			const std::string text = writeM3u(library, pl->tracks, settings.musicDir, joinPath(settings.musicDir, "list.m3u8"));
			toast(SDL_SaveFile(files[0].c_str(), text.data(), text.size()) ? "Saved as " + android::displayName(files[0]) : "The file could not be written");
		});
#else
		SDL_ShowSaveFileDialog([](void *data, const char *const *files, int)
		{
			const std::unique_ptr<Request> r(static_cast<Request *>(data));
			std::string path = files && files[0] ? files[0] : "";
			if (path.empty())
			{
				return;
			}
			MainQueue::post([app = r->app, alive = r->alive, path, list = r->id]() mutable
			{
				const Playlist *pl = alive.lock() ? app->playlist(list) : nullptr;
				if (!pl)
				{
					return;
				}
				if (fileSuffix(path) != "m3u8" && fileSuffix(path) != "m3u")
				{
					path += ".m3u8";
				}
				const std::string text = writeM3u(app->library, pl->tracks, app->settings.musicDir, path);
				app->toast(writeFileAtomic(path, text.data(), text.size()) ? "Saved as " + fileName(path) : "The file could not be written");
			});
		}, std::make_unique<Request>(Request{this, m_alive, id}).release(), window, kM3u, 2, (name + ".m3u8").c_str());
#endif
	}

	void App::playlistMenu(Ui &ui, int64_t id)
	{
		const Playlist *p = playlist(id);
		if (!p)
		{
			return;
		}
		const std::vector<int64_t> tracks = p->tracks;
		const std::string name = p->name;
		const bool any = !tracks.empty();
		std::vector<MenuItem> m;
		m.push_back({"Play", "play", [this, tracks] { playAll(tracks, false); }, any});
		m.push_back({"Play next", "play-next", [this, tracks] { player->playNext(tracks); }, any});
		m.push_back({"Add to queue", "queue", [this, tracks] { player->addToQueue(tracks); }, any});
		m.push_back(MenuItem::sep());
		m.push_back({"Rename…", "edit", [this, id, name] { openDialog(Dialog::Kind::RenamePlaylist, id, name); }});
		m.push_back({"Export as M3U8…", "download", [this, id] { exportPlaylist(id); }, any});
		m.push_back(MenuItem::sep());
		m.push_back({"Delete playlist", "trash", [this, id] { openDialog(Dialog::Kind::DeletePlaylist, id); }, true, false, true});
		ui.openMenu(ui.in.mx, ui.in.my, std::move(m));
	}

	const std::vector<Row> &App::songRows()
	{
		const Sorting s = settings.sorting("songs", {SortBy::Title, false});
		const std::string key = std::to_string(library.revision()) + "|" + Sorting::name(s.by) + (s.descending ? "-" : "+") + "|" + search;
		if (key != m_songRowsKey)
		{
			m_songRowsKey = key;
			std::vector<int64_t> ids = library.filter(library.songs(), search);
			library.sort(ids, s);
			m_songRows = screens::rowsOf(ids);
		}
		return m_songRows;
	}

	void App::play(const std::vector<Row> &rows, size_t index)
	{
		// missing songs stay in the list but not in the queue
		std::vector<int64_t> tracks;
		size_t start = 0;
		for (size_t i = 0; i < rows.size(); ++i)
		{
			const Track *t = library.track(rows[i].track);
			if (i == index)
			{
				if (!t || t->missing)
				{
					toast("This file is missing");
					return;
				}
				start = tracks.size();
			}
			if (t && !t->missing)
			{
				tracks.push_back(rows[i].track);
			}
		}
		player->playTracks(tracks, start);
	}

	void App::playAll(const std::vector<int64_t> &tracks, bool shuffled)
	{
		std::vector<int64_t> present;
		for (const int64_t id : tracks)
		{
			const Track *t = library.track(id);
			if (t && !t->missing)
			{
				present.push_back(id);
			}
		}
		if (present.empty())
		{
			toast("There is nothing to play");
			return;
		}
		if (shuffled)
		{
			player->setShuffle(true);
		}
		player->playTracks(present, shuffled || player->queue().shuffle() ? std::nullopt : std::optional<size_t>(0));
	}

	void App::addToPlaylistDialog(const std::vector<int64_t> &tracks)
	{
		if (!tracks.empty())
		{
			openDialog(m_playlists.empty() ? Dialog::Kind::NewPlaylist : Dialog::Kind::AddToPlaylist, 0, {}, tracks);
		}
	}

	void App::songMenu(Ui &ui, const std::vector<Row> &rows, const std::vector<size_t> &chosen, const View &where)
	{
		std::vector<int64_t> tracks, present;
		for (const size_t i : chosen)
		{
			const Track *t = library.track(rows[i].track);
			tracks.push_back(rows[i].track);
			if (t && !t->missing)
			{
				present.push_back(rows[i].track);
			}
		}
		const Track *one = library.track(rows[chosen[0]].track);
		if (!one)
		{
			return;
		}
		const bool any = !present.empty();
		std::vector<MenuItem> m;
		if (where.kind == View::Kind::Queue)
		{
			const uint64_t uid = rows[chosen[0]].key;
			m.push_back({"Play", "play", [this, uid] { player->playItem(uid); }, any});
		}
		else if (chosen.size() == 1)
		{
			m.push_back({"Play", "play", [this, rows, i = chosen[0]] { play(rows, i); }, any});
		}
		else
		{
			m.push_back({"Play selected", "play", [this, present] { playAll(present, false); }, any});
		}
		m.push_back({"Play next", "play-next", [this, present] { player->playNext(present); }, any});
		m.push_back({"Add to queue", "queue", [this, present] { player->addToQueue(present); }, any});
		m.push_back({"Add to playlist…", "plus", [this, tracks] { addToPlaylistDialog(tracks); }});
		if (chosen.size() == 1)
		{
			m.push_back(MenuItem::sep());
			if (where.kind != View::Kind::Album)
			{
				m.push_back({"Go to album", "albums", [this, id = one->albumId] { go({View::Kind::Album, id}); }, library.album(one->albumId) != nullptr});
			}
			for (const std::string &name : one->artists)
			{
				const View v{View::Kind::Artist, Library::artistId(name)};
				if (!(v == where))
				{
					m.push_back({"Go to " + name, "artists", [this, v] { go(v); }, library.artist(v.id) != nullptr});
				}
			}
#ifndef __ANDROID__
			m.push_back({"Show in folder", "folder", [path = parentDir(joinPath(settings.musicDir, one->path))]
			{
				SDL_OpenURL(("file://" + std::string(startsWith(path, "/") ? "" : "/") + percentEncode(path)).c_str());
			}, any});
#endif
		}
		if (where.kind == View::Kind::Playlist || where.kind == View::Kind::Queue)
		{
			std::vector<uint64_t> keys;
			for (const size_t i : chosen)
			{
				keys.push_back(rows[i].key);
			}
			m.push_back(MenuItem::sep());
			if (where.kind == View::Kind::Queue)
			{
				m.push_back({"Remove from queue", "close", [this, keys]
				{
					for (const uint64_t k : keys)
					{
						player->removeItem(k);
					}
				}});
			}
			else
			{
				m.push_back({"Remove from this playlist", "close", [this, keys, id = where.playlist]
				{
					if (const Playlist *p = playlist(id))
					{
						std::vector<int64_t> left;
						for (size_t i = 0; i < p->tracks.size(); ++i)
						{
							if (std::find(keys.begin(), keys.end(), uint64_t(i)) == keys.end())
							{
								left.push_back(p->tracks[i]);
							}
						}
						setPlaylistTracks(id, std::move(left));
						selected.clear();
					}
				}});
			}
		}
		ui.openMenu(ui.in.mx, ui.in.my, std::move(m));
	}

	void App::albumMenu(Ui &ui, const Album &a)
	{
		const std::vector<int64_t> tracks = a.tracks;
		std::vector<MenuItem> m;
		m.push_back({"Play", "play", [this, tracks] { playAll(tracks, false); }});
		m.push_back({"Shuffle", "shuffle", [this, tracks] { playAll(tracks, true); }});
		m.push_back({"Play next", "play-next", [this, tracks] { player->playNext(tracks); }});
		m.push_back({"Add to queue", "queue", [this, tracks] { player->addToQueue(tracks); }});
		m.push_back({"Add to playlist…", "plus", [this, tracks] { addToPlaylistDialog(tracks); }});
		const Artist *artist = library.artist(Library::artistId(a.artist));
		if (artist)
		{
			m.push_back(MenuItem::sep());
			m.push_back({"Go to " + artist->name, "artists", [this, id = artist->id] { go({View::Kind::Artist, id}); }});
		}
		ui.openMenu(ui.in.mx, ui.in.my, std::move(m));
	}

	void App::openDialog(Dialog::Kind kind, int64_t id, const std::string &text, std::vector<int64_t> tracks)
	{
		dialog = {kind, id, text, std::move(tracks), true};
	}

	void App::setVolume(float v)
	{
		settings.volume = int(std::lround(std::clamp(v, 0.f, 1.f) * 100));
		settings.muted = settings.muted && v <= 0;
		player->setVolume(touch ? 1.f : settings.muted ? 0.f : v); // phones have their own volume
	}

	void App::toggleMute()
	{
		settings.muted = !settings.muted;
		player->setVolume(settings.muted ? 0.f : float(settings.volume) / 100);
	}

	void App::applyGain() const
	{
		player->setGainMode(settings.replayGain == "off" ? GainMode::Off : settings.replayGain == "album" ? GainMode::Album : GainMode::Track);
	}

	void App::toast(const std::string &text)
	{
		log::info("app", text);
		std::erase_if(m_toasts, [&](const Toast &t) { return t.text == text; });
		if (m_toasts.size() >= 3)
		{
			m_toasts.erase(m_toasts.begin());
		}
		m_toasts.push_back({text, 0});
	}

	void App::keys(Ui &ui)
	{
		const Input &in = ui.in;
		if (ui.menuOpen() || dialog.kind != Dialog::Kind::None)
		{
			return;
		}
		if (in.ctrl() && in.key(SDLK_Q))
		{
			requestQuit();
		}
		if (in.key(SDLK_F5))
		{
			scan();
		}
		if ((in.mods & SDL_KMOD_ALT) != 0)
		{
			if (in.key(SDLK_LEFT))
			{
				back();
			}
			if (in.key(SDLK_RIGHT))
			{
				forward();
			}
			return;
		}
#ifndef __linux__
		// on Linux the desktop sends these through MPRIS
		if (in.key(SDLK_MEDIA_PLAY_PAUSE))
		{
			player->toggle();
		}
		if (in.key(SDLK_MEDIA_NEXT_TRACK))
		{
			player->next();
		}
		if (in.key(SDLK_MEDIA_PREVIOUS_TRACK))
		{
			player->previous();
		}
#endif
		if (ui.textInputActive())
		{
			return;
		}
		if (in.key(SDLK_SPACE))
		{
			player->toggle();
		}
		if (in.key(SDLK_LEFT))
		{
			in.ctrl() ? player->previous() : player->seek(player->position() - 5);
		}
		if (in.key(SDLK_RIGHT))
		{
			if (in.ctrl())
			{
				player->next();
			}
			else if (player->duration() <= 0 || player->position() + 5 < player->duration())
			{
				player->seek(player->position() + 5);
			}
			else
			{
				player->next();
			}
		}
		if (in.ctrl() && (in.key(SDLK_UP) || in.key(SDLK_DOWN)))
		{
			setVolume(float(settings.volume) / 100 + (in.key(SDLK_UP) ? 0.05f : -0.05f));
		}
		if (in.key(SDLK_M) && !in.ctrl())
		{
			toggleMute();
		}
		if (in.key(SDLK_ESCAPE) && !drag.active)
		{
			selected.clear();
			search.clear();
		}
	}

	void App::frame(Ui &ui)
	{
		const int64_t now = nowMs();
		if (m_libraryDirty)
		{
			// new songs appear during the first scan, but not with every single batch
			if (now - m_lastRebuild > 700)
			{
				library.rebuild();
				m_libraryDirty = false;
				m_lastRebuild = now;
				publish();
			}
			else
			{
				ui.redrawIn(0.3);
			}
		}
		tick();
		ui.g.setTextScale(float(settings.textScale) / 100);
		covers.frame();
		chrome.noDrag.clear();
		ui.setModalLayer(dialog.kind == Dialog::Kind::None ? 0 : 1);
		keys(ui);

		Gfx &g = ui.g;
		g.clear(ui.t.bg);
		chrome.top = chrome.bottom = ui.t.bg;
		const Rect all{0, 0, ui.width, ui.height};
		if (settings.musicDir.empty())
		{
			screens::firstRun(*this, ui, all);
			screens::windowButtons(*this, ui, {0, 0, ui.width, chrome.titleH});
			toasts(ui, ui.height);
			return;
		}
		if (ui.phone)
		{
			phoneFrame(ui);
			return;
		}
		m_nowPlaying = false;
		const float barH = 84, sideW = ui.width < 900 ? 200.f : 240.f;
		const Rect bar{0, ui.height - barH, ui.width, barH}, side{0, 0, sideW, ui.height - barH};
		const Rect top{sideW, 0, ui.width - sideW, chrome.titleH}, middle{sideW, chrome.titleH, ui.width - sideW, ui.height - barH - chrome.titleH};
		screens::topBar(*this, ui, top);
		content(ui, middle);
		screens::sidebar(*this, ui, side);
		screens::playerBar(*this, ui, bar);
		chrome.bottom = ui.t.sidebar;
		dragGhost(ui);
		toasts(ui, ui.height - barH);
		dialogs(ui);
	}

	void App::content(Ui &ui, const Rect &r)
	{
		switch (m_view.kind)
		{
			case View::Kind::Songs: screens::songs(*this, ui, r); break;
			case View::Kind::Albums: screens::albums(*this, ui, r); break;
			case View::Kind::Album: screens::album(*this, ui, r); break;
			case View::Kind::Artists: screens::artists(*this, ui, r); break;
			case View::Kind::Artist: screens::artist(*this, ui, r); break;
			case View::Kind::Playlist: screens::playlist(*this, ui, r); break;
			case View::Kind::Queue: screens::queue(*this, ui, r); break;
			case View::Kind::Settings: screens::settings(*this, ui, r); break;
			case View::Kind::Playlists: screens::playlists(*this, ui, r); break;
		}
	}

	void App::phoneFrame(Ui &ui)
	{
		if (m_nowPlaying)
		{
			screens::nowPlaying(*this, ui, {0, 0, ui.width, ui.height});
			toasts(ui, ui.height);
		}
		else
		{
			// a phone on its side is too low for two bars, they share one
			const bool low = ui.height < 480 && player->current();
			const float topH = 56, tabsH = low ? 62.f : 58.f, miniH = player->current() ? 62.f : 0.f, split = low ? std::floor(ui.width * 0.45f) : 0.f;
			const float bottom = ui.height - tabsH - (low ? 0.f : miniH);
			content(ui, {0, topH, ui.width, bottom - topH});
			screens::phoneTop(*this, ui, {0, 0, ui.width, topH});
			screens::miniPlayer(*this, ui, {0, bottom, low ? split : ui.width, miniH});
			screens::phoneTabs(*this, ui, {split, ui.height - tabsH, ui.width - split, tabsH});
			chrome.bottom = ui.t.sidebar;
			dragGhost(ui);
			toasts(ui, bottom);
		}
		if (dialog.kind != Dialog::Kind::None)
		{
			chrome.top = chrome.top.mix(Color::rgb(0x000000), float(ui.t.scrim.a) / 255);
			chrome.bottom = chrome.bottom.mix(Color::rgb(0x000000), float(ui.t.scrim.a) / 255);
		}
		dialogs(ui);
	}

	void App::dragGhost(Ui &ui)
	{
		if (!drag.active)
		{
			return;
		}
		if (!ui.in.down[0] || ui.in.key(SDLK_ESCAPE))
		{
			drag = {}; // whoever took the drop has done it by now
			return;
		}
		Gfx &g = ui.g;
		const Track *t = library.track(drag.tracks[0]);
		const std::string text = drag.tracks.size() == 1 && t ? t->title : formatCount(int64_t(drag.tracks.size()), "song", "songs");
		const float w = std::min(280.f, g.textWidth(FontWeight::SemiBold, 13, text) + 24);
		const Rect r{std::min(ui.in.mx + 14, ui.width - w - 4), std::min(ui.in.my + 10, ui.height - 36), w, 32};
		g.shadow(r, 6, 10, Color::rgb(0x000000, 0x70));
		g.fillRect(r, ui.t.accent, 6);
		g.textIn(FontWeight::SemiBold, 13, r.inset(12, 0), text, ui.t.onAccent);
	}

	void App::toasts(Ui &ui, float bottom)
	{
		Gfx &g = ui.g;
		float y = bottom - 16;
		std::erase_if(m_toasts, [&](const Toast &t) { return t.until > 0 && t.until < ui.time; });
		for (size_t i = m_toasts.size(); i-- > 0;)
		{
			Toast &t = m_toasts[i];
			if (t.until == 0)
			{
				t.until = ui.time + 4.5;
			}
			const float w = std::ceil(std::min(ui.width - 40, g.textWidth(FontWeight::Regular, 14, t.text) + 36)), h = 40;
			const Rect r{std::floor((ui.width - w) / 2), y - h, w, h};
			g.shadow(r, 8, 12, Color::rgb(0x000000, 0x70));
			g.fillRect(r, ui.t.surface2, 8);
			g.strokeRect(r, ui.t.border, 8);
			g.textIn(FontWeight::Regular, 14, r.inset(18, 0), t.text, ui.t.text, 1);
			y -= h + 8;
			ui.redrawIn(std::max(0.05, t.until - ui.time + 0.01));
		}
	}
}
