#include "app/Screens.h"
#include "core/Util.h"
#include <algorithm>
#include <cmath>

namespace mp::screens
{
	namespace
	{
		std::string counts(const Artist &a)
		{
			return (a.albums.empty() ? "" : formatCount(int64_t(a.albums.size()), "album", "albums") + " · ") + formatCount(int64_t(a.tracks.size()), "song", "songs");
		}
	}

	void artists(App &app, Ui &ui, const Rect &r)
	{
		if (app.library.empty())
		{
			songs(app, ui, r);
			return;
		}
		static std::vector<const Artist *> list;
		static std::string built;
		const std::string key = std::to_string(app.library.revision()) + "|" + app.search;
		if (key != built)
		{
			built = key;
			list = app.library.findArtists(app.search);
		}
		Gfx &g = ui.g;
		const float headerH = 92, rowH = 68, pad = ui.pad();
		const int n = std::max(1, int((r.w - 2 * pad) / 280));
		const float w = std::floor((r.w - 2 * pad) / float(n));
		ui.pushId("artists");
		const float off = ui.beginScroll(ui.id("list"), r, headerH + float((int(list.size()) + n - 1) / n) * rowH + 24);
		listHeader(app, ui, {r.x + pad, r.y - off, r.w - 2 * pad, headerH}, "Artists", formatCount(int64_t(list.size()), "artist", "artists"), {});
		const float top = r.y - off + headerH + 4;
		if (list.empty())
		{
			g.textIn(FontWeight::Regular, 14, {r.x + pad, top + 10, r.w - 2 * pad, 24}, "Nothing found for \"" + app.search + "\"", ui.t.textDim);
		}
		const int first = std::max(0, int((r.y - top) / rowH)) * n, last = (int((r.bottom() - top) / rowH) + 1) * n;
		for (int i = first; i < std::min(int(list.size()), last); ++i)
		{
			const Artist &a = *list[size_t(i)];
			const Rect b{r.x + pad + float(i % n) * w, top + float(i / n) * rowH, w - 8, rowH - 6};
			const Ui::Hit h = ui.interact(ui.id(a.id), b, ui.touch);
			const Color back = h.hovered ? ui.t.surface : ui.t.bg;
			g.fillRect(b, back, 8);
			cover(app, ui, {b.x + 8, b.cy() - 24, 48, 48}, app.library.track(a.coverTrack), back, 24, "artists");
			const float ty = b.cy() - (g.lineHeight(14) + g.lineHeight(13)) / 2;
			g.textIn(FontWeight::SemiBold, 14, {b.x + 70, ty, b.w - 80, g.lineHeight(14)}, a.name, ui.t.text);
			g.textIn(FontWeight::Regular, 13, {b.x + 70, ty + g.lineHeight(14), b.w - 80, g.lineHeight(13)}, counts(a), ui.t.textDim);
			if (h.hovered)
			{
				ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
			}
			if (h.clicked)
			{
				app.go({View::Kind::Artist, a.id});
			}
			if (h.rightClicked)
			{
				const std::vector<int64_t> tracks = a.tracks;
				ui.openMenu(ui.in.mx, ui.in.my, {{"Play", "play", [&app, tracks] { app.playAll(tracks, false); }}, {"Shuffle", "shuffle", [&app, tracks] { app.playAll(tracks, true); }},
					{"Add to queue", "queue", [&app, tracks] { app.player->addToQueue(tracks); }}, {"Add to playlist…", "plus", [&app, tracks] { app.addToPlaylistDialog(tracks); }}});
			}
		}
		ui.endScroll();
		ui.popId();
	}

	void artist(App &app, Ui &ui, const Rect &r)
	{
		const Artist *a = app.library.artist(app.view().id);
		if (!a)
		{
			emptyState(ui, r, "artists", "This artist is gone", "The files were moved, removed or tagged differently.");
			return;
		}
		std::vector<const Album *> own;
		for (const std::string &id : a->albums)
		{
			own.push_back(app.library.album(id));
		}
		const float pad = ui.pad();
		const Sorting fallback{SortBy::Released, true};
		std::vector<int64_t> ids = a->tracks;
		app.library.sort(ids, app.settings.sorting("artist", fallback));
		const std::vector<Row> rows = rowsOf(ids);
		SongTable t;
		t.key = app.view().key();
		t.rows = &rows;
		const float grid = own.empty() ? 0 : albumGridHeight(ui, r.w, own.size()) + 48;
		t.headerH = 152 + grid + 52;
		t.header = [&](const Rect &h)
		{
			listHeader(app, ui, {h.x + pad, h.y, h.w - 2 * pad, 152}, a->name, counts(*a), ids);
			if (!own.empty())
			{
				ui.g.textIn(FontWeight::SemiBold, 18, {h.x + pad, h.y + 152, h.w - 2 * pad, 30}, "Albums", ui.t.text);
				albumGrid(app, ui, h, h.y + 152 + 44, own);
			}
			const float y = h.y + 152 + grid;
			ui.g.textIn(FontWeight::SemiBold, 18, {h.x + pad, y + 8, h.w - 2 * pad, 30}, "Songs", ui.t.text);
			sortButton(app, ui, {h.x + pad, y + 6, h.w - 2 * pad, 34}, "artist", fallback, {{SortBy::Title, "Title"}, {SortBy::Album, "Album"}, {SortBy::Released, "Release date"},
				{SortBy::Added, "Date added"}, {SortBy::Length, "Length"}});
		};
		songTable(app, ui, r, t);
	}
}
