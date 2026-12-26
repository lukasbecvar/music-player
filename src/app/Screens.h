#pragma once

#include "app/App.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

// one source file per screen
namespace mp::screens
{
	void firstRun(App &app, Ui &ui, const Rect &r);
	void songs(App &app, Ui &ui, const Rect &r);
	void albums(App &app, Ui &ui, const Rect &r);
	void album(App &app, Ui &ui, const Rect &r);
	void artists(App &app, Ui &ui, const Rect &r);
	void artist(App &app, Ui &ui, const Rect &r);
	void playlist(App &app, Ui &ui, const Rect &r);
	void queue(App &app, Ui &ui, const Rect &r);
	void settings(App &app, Ui &ui, const Rect &r);

	void sidebar(App &app, Ui &ui, const Rect &r);
	void topBar(App &app, Ui &ui, const Rect &r);
	void searchField(App &app, Ui &ui, const Rect &field);
	void windowButtons(App &app, Ui &ui, const Rect &r); // r: the title strip they stand at the end of
	void playerBar(App &app, Ui &ui, const Rect &r);

	// phones (Phone.cpp)
	void phoneTop(App &app, Ui &ui, const Rect &r);
	void phoneTabs(App &app, Ui &ui, const Rect &r);
	void miniPlayer(App &app, Ui &ui, const Rect &r);
	void nowPlaying(App &app, Ui &ui, const Rect &r);
	void playlists(App &app, Ui &ui, const Rect &r);
	std::string placeName(const App &app); // the music folder in words

	// shared pieces
	// slim line with a handle, for time and volume; value follows the pointer while held and once more on release
	struct Slide
	{
		bool held = false, released = false;
		float value = 0;
	};
	Slide slide(Ui &ui, Ui::Id id, const Rect &r, float value, bool enabled);
	struct SongTable
	{
		std::string key; // scroll position and selection
		const std::vector<Row> *rows = nullptr;
		bool cover = true, album = true, number = false;
		std::string sorting; // name of the view whose sorting the column titles change, empty = fixed order
		std::vector<std::pair<size_t, std::string>> sections; // titles above rows
		float headerH = 0;
		std::function<void(const Rect &)> header; // scrolls with the songs
		std::function<void(const std::vector<uint64_t> &keys, size_t to)> reorder; // set when rows can be dragged to a new place
		std::string empty;
	};
	void songTable(App &app, Ui &ui, const Rect &r, const SongTable &t);
	void cover(App &app, Ui &ui, const Rect &r, const Track *t, Color behind, float radius = 6, const char *icon = "songs");
	bool roundButton(Ui &ui, Ui::Id id, float cx, float cy, float radius, const char *icon, const char *tip, bool filled = true);
	void listHeader(App &app, Ui &ui, const Rect &r, const std::string &title, const std::string &info, const std::vector<int64_t> &tracks); // big title, play and shuffle
	void sortButton(App &app, Ui &ui, const Rect &area, const std::string &view, Sorting fallback, const std::vector<std::pair<SortBy, const char *>> &choices);
	void albumGrid(App &app, Ui &ui, const Rect &r, float top, const std::vector<const Album *> &albums); // draws the visible cards
	float albumGridHeight(const Ui &ui, float width, size_t count);
	void emptyState(Ui &ui, const Rect &r, const char *icon, const std::string &title, const std::string &text);
	std::vector<Row> rowsOf(const std::vector<int64_t> &tracks);
}
