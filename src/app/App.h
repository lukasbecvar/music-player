#pragma once

#include "app/Settings.h"
#include "audio/Player.h"
#include "covers/Covers.h"
#include "db/Database.h"
#include "library/Library.h"
#include "library/Scanner.h"
#include "platform/MediaControls.h"
#include "ui/Ui.h"
#include <SDL3/SDL.h>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace mp
{
	inline constexpr const char *kAppName = "Music Player";

	struct View
	{
		enum class Kind
		{
			Songs,
			Albums,
			Album,
			Artists,
			Artist,
			Playlist,
			Queue,
			Settings,
			Playlists // phones, elsewhere they are in the sidebar
		};
		Kind kind = Kind::Songs;
		std::string id; // album or artist
		int64_t playlist = 0;
		bool operator==(const View &) const = default;
		std::string key() const; // names its scroll position, selection and sorting
	};

	// what the window frame needs to know (hit test in main.cpp)
	struct Chrome
	{
		float titleH = 48;
		std::vector<Rect> noDrag, scrollbars;
		Color top{}, bottom{}; // behind the system bars of a phone
	};

	struct Row
	{
		int64_t track = 0;
		uint64_t key = 0; // identifies the row in selections: song id, place in the playlist or in the queue
	};

	// songs being dragged with the mouse
	struct Drag
	{
		bool active = false;
		std::vector<int64_t> tracks;
		std::vector<uint64_t> keys;
		std::string from; // key of the list
	};

	struct Dialog
	{
		enum class Kind
		{
			None,
			NewPlaylist,
			RenamePlaylist,
			DeletePlaylist,
			AddToPlaylist
		};
		Kind kind = Kind::None;
		int64_t playlist = 0;
		std::string text;
		std::vector<int64_t> tracks;
		bool fresh = false; // opened this frame
	};

	class App
	{
		public:
			App(SDL_Window *window, SDL_Renderer *renderer, const std::string &dataDir, const std::string &configDir, const std::string &cacheDir);
			~App();
			App(const App &) = delete;
			App &operator=(const App &) = delete;
			[[nodiscard]] bool init(std::string *error);
			void frame(Ui &ui);
			void shutdown(); // saves the state
			void background(); // the window is gone for now, the music goes on
			void foreground();
			void tick(); // once in a while when nothing is drawn

			// navigation
			const View &view() const { return m_view; }
			void go(const View &v);
			void back();
			void forward();
			void goTab(View::Kind kind); // main screen of a phone, starts a new way back
			bool backPressed(Ui &ui); // back button or gesture, false when there is nothing left to close
			void openNowPlaying();
			void closeNowPlaying() { m_nowPlaying = false; }
			bool canBack() const { return !m_back.empty(); }
			bool canForward() const { return !m_forward.empty(); }

			// music folder
			void setMusicDir(const std::string &dir);
			void chooseMusicDir();
			void scan(bool readAll = false);
			void withMusicAccess(std::function<void()> then); // Android asks the user first
			bool accessDenied() const { return m_accessDenied; }
			bool folderMissing() const { return m_folderMissing; }

			// playlists
			const std::vector<Playlist> &playlists() const { return m_playlists; }
			const Playlist *playlist(int64_t id) const;
			int64_t createPlaylist(const std::string &name, const std::vector<int64_t> &tracks = {});
			void addToPlaylist(int64_t id, const std::vector<int64_t> &tracks);
			void setPlaylistTracks(int64_t id, std::vector<int64_t> tracks);
			void renamePlaylist(int64_t id, const std::string &name);
			void deletePlaylist(int64_t id);
			void importPlaylist(); // asks for a file
			void importPlaylistFile(const std::string &path);
			void exportPlaylist(int64_t id);
			void playlistMenu(Ui &ui, int64_t id);

			// lists
			const std::vector<Row> &songRows(); // "All songs" as sorted and filtered now
			void play(const std::vector<Row> &rows, size_t index); // the whole list becomes the queue
			void playAll(const std::vector<int64_t> &tracks, bool shuffled);
			void songMenu(Ui &ui, const std::vector<Row> &rows, const std::vector<size_t> &selected, const View &where);
			void albumMenu(Ui &ui, const Album &a);
			void addToPlaylistDialog(const std::vector<int64_t> &tracks);
			void openDialog(Dialog::Kind kind, int64_t playlist = 0, const std::string &text = {}, std::vector<int64_t> tracks = {});

			void toggleMute();
			void setVolume(float v);
			void applyGain() const;
			void toast(const std::string &text);
			void requestQuit() { m_quit = true; }
			bool quitting() const { return m_quit; }

			SDL_Window *window;
			bool touch = false; // set before init()
			Settings settings;
			Database db;
			Library library;
			Scanner scanner;
			std::unique_ptr<Player> player;
			Covers covers;
			Chrome chrome;
			std::string search, dataDir, cacheDir;
			std::map<std::string, std::set<uint64_t>> selected; // per list
			std::map<std::string, size_t> anchor; // where a Shift selection starts, keyboard position
			struct Followed
			{
				uint64_t uid = 0; // queue item the list has already scrolled to
				size_t row = 0;
			};
			std::map<std::string, Followed> followed;
			Drag drag;
			Dialog dialog;
			std::string typedDir; // text field of the first run
			int64_t coverCacheBytes = -1;

		private:
			void saveState();
			void phoneFrame(Ui &ui);
			void content(Ui &ui, const Rect &r);
			void keys(Ui &ui);
			void publish(); // state for the desktop's media controls
			void toasts(Ui &ui, float bottom);
			void dialogs(Ui &ui);
			void dragGhost(Ui &ui);
			View m_view;
			std::vector<View> m_back, m_forward;
			std::vector<Playlist> m_playlists;
			std::vector<Row> m_songRows;
			std::string m_songRowsKey;
			bool m_folderMissing = false, m_libraryDirty = false, m_quit = false, m_nowPlaying = false, m_accessDenied = false;
			int64_t m_lastRebuild = 0, m_lastSave = 0, m_lastScan = 0;
			std::unique_ptr<MediaControls> m_media;
			struct Toast
			{
				std::string text;
				double until = 0;
			};
			std::vector<Toast> m_toasts;
			std::shared_ptr<bool> m_alive = std::make_shared<bool>(true); // file dialogs answer late
	};
}
