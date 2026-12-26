#include "app/Screens.h"
#include "core/Util.h"
#include <algorithm>

namespace mp::screens
{
	void windowButtons(App &app, Ui &ui, const Rect &r)
	{
		if (ui.touch)
		{
			return; // the system closes and hides apps
		}
		const bool maximized = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_MAXIMIZED) != 0;
		struct Button
		{
			const char *icon, *tip;
		};
		const Button buttons[] = {{"win-min", "Minimize"}, {maximized ? "win-restore" : "win-max", maximized ? "Restore" : "Maximize"}, {"close", "Close"}};
		float x = r.right() - 46 * 3;
		for (int i = 0; i < 3; ++i, x += 46)
		{
			const Rect b{x, r.y, 46, 40};
			app.chrome.noDrag.push_back(b);
			const Ui::Hit h = ui.interact(ui.id("window", uint64_t(i)), b);
			const bool red = i == 2 && h.hovered;
			if (h.hovered)
			{
				ui.g.fillRect(b, red ? Color::rgb(0xe5484d) : ui.t.hover);
				ui.tooltip(buttons[i].tip);
			}
			ui.g.icon(buttons[i].icon, {b.cx() - 8, b.cy() - 8, 16, 16}, red ? Color::rgb(0xffffff) : ui.t.textDim);
			if (h.clicked)
			{
				if (i == 0)
				{
					SDL_MinimizeWindow(app.window);
				}
				else if (i == 1)
				{
					maximized ? SDL_RestoreWindow(app.window) : SDL_MaximizeWindow(app.window);
				}
				else
				{
					app.requestQuit();
				}
			}
		}
	}

	void topBar(App &app, Ui &ui, const Rect &r)
	{
		const float x = r.x + 20;
		const Rect back{x, r.y + 8, 32, 32}, forward{x + 36, r.y + 8, 32, 32};
		app.chrome.noDrag.push_back(back);
		app.chrome.noDrag.push_back(forward);
		if (ui.iconButton(ui.id("back"), back, "chevron-left", "Back", ui.t.text.alpha(app.canBack() ? 1.f : 0.3f)))
		{
			app.back();
		}
		if (ui.iconButton(ui.id("forward"), forward, "chevron-right", "Forward", ui.t.text.alpha(app.canForward() ? 1.f : 0.3f)))
		{
			app.forward();
		}
		const Rect field{x + 80, r.y + 7, std::min(340.f, r.w - 80 - 20 - 46 * 3 - 30), 34};
		app.chrome.noDrag.push_back(field);
		searchField(app, ui, field);
		windowButtons(app, ui, r);
	}

	void searchField(App &app, Ui &ui, const Rect &field)
	{
		const Ui::Id id = ui.id("search");
		const std::string before = app.search;
		if (ui.inputOk() && ui.in.ctrl() && ui.in.key(SDLK_F))
		{
			ui.focus(id);
			ui.redraw();
		}
		const bool leave = ui.focused(id) && ui.in.key(SDLK_ESCAPE);
		const Rect clear{field.right() - field.h + 4, field.y + 4, field.h - 8, field.h - 8};
		bool cleared = false;
		if (!app.search.empty())
		{
			// before the field, it lies on top of it
			cleared = ui.interact(ui.id("clear-search"), clear).clicked;
		}
		if (ui.textField(id, field, app.search, "Search in library", "search"))
		{
			ui.blur();
		}
		if (!app.search.empty())
		{
			ui.g.fillRect(clear, ui.t.surface2);
			ui.g.icon("close", {clear.cx() - 7, clear.cy() - 7, 14, 14}, ui.t.textDim);
		}
		if (cleared || leave)
		{
			app.search.clear();
			ui.blur();
		}
		if (app.search != before)
		{
			const View::Kind k = app.view().kind;
			if (!app.search.empty() && k != View::Kind::Songs && k != View::Kind::Albums && k != View::Kind::Artists && k != View::Kind::Playlist && k != View::Kind::Playlists)
			{
				const std::string text = app.search;
				app.go({}); // these screens have nothing to filter
				app.search = text;
			}
			ui.scrollTo(ui.id("table:songs"), 0, false);
			ui.redraw();
		}
	}

	void sidebar(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		g.fillRect(r, t.sidebar);
		g.svg("app", {r.x + 18, r.y + 12, 26, 26});
		g.textIn(FontWeight::SemiBold, 15, {r.x + 54, r.y, r.w - 60, 50}, kAppName, t.text);

		const float rowH = 38;
		float y = r.y + 60;
		auto item = [&](Ui::Id id, const Rect &b, const char *icon, const std::string &label, bool active)
		{
			const Ui::Hit h = ui.interact(id, b, ui.touch);
			if (h.hovered)
			{
				ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
			}
			g.fillRect(b, active ? t.surface2 : t.hover.alpha(h.hovered ? 0.8f : 0.f), 6);
			if (active)
			{
				g.fillRect({b.x, b.y + 9, 3, b.h - 18}, t.accent, 1.5f);
			}
			g.icon(icon, {b.x + 13, b.cy() - 9, 18, 18}, active ? t.accent : t.textDim);
			g.textIn(FontWeight::SemiBold, 14, {b.x + 42, b.y, b.w - 50, b.h}, label, active || h.hovered ? t.text : t.textDim);
			return h;
		};
		struct Entry
		{
			const char *icon, *label;
			View::Kind kind, detail;
		};
		const Entry entries[] = {{"songs", "All songs", View::Kind::Songs, View::Kind::Songs}, {"albums", "Albums", View::Kind::Albums, View::Kind::Album},
			{"artists", "Artists", View::Kind::Artists, View::Kind::Artist}, {"queue", "Queue", View::Kind::Queue, View::Kind::Queue}};
		const View::Kind now = app.view().kind;
		for (const Entry &e : entries)
		{
			if (item(ui.id("nav", uint64_t(e.kind)), {r.x + 10, y, r.w - 20, rowH}, e.icon, e.label, now == e.kind || now == e.detail).clicked)
			{
				app.go({e.kind});
			}
			y += rowH + 2;
		}

		y += 14;
		g.textIn(FontWeight::SemiBold, 12, {r.x + 24, y, r.w - 100, 32}, "PLAYLISTS", t.textDim);
		if (ui.iconButton(ui.id("import"), {r.right() - 78, y, 32, 32}, "folder", "Import M3U8", t.textDim))
		{
			app.importPlaylist();
		}
		if (ui.iconButton(ui.id("new-playlist"), {r.right() - 44, y, 32, 32}, "plus", "New playlist", t.textDim))
		{
			app.openDialog(Dialog::Kind::NewPlaylist);
		}
		y += 36;

		// scan progress and settings at the bottom
		float bottom = r.bottom() - 50;
		if (item(ui.id("nav-settings"), {r.x + 10, bottom, r.w - 20, rowH}, "settings", "Settings", now == View::Kind::Settings).clicked)
		{
			app.go({View::Kind::Settings});
		}
		if (app.scanner.running())
		{
			bottom -= 46;
			const int total = app.scanner.total(), done = app.scanner.done();
			g.textIn(FontWeight::Regular, 12, {r.x + 24, bottom, r.w - 48, 22}, total ? "Reading songs, " + std::to_string(done) + " of " + std::to_string(total) : "Looking for music…", t.textDim);
			ui.progressBar({r.x + 24, bottom + 26, r.w - 48, 4}, total ? float(done) / float(total) : 0.f, t.accent);
			ui.redrawIn(0.2);
		}

		const Rect list{r.x, y, r.w, std::max(0.f, bottom - 8 - y)};
		const std::vector<Playlist> &playlists = app.playlists();
		const float off = ui.beginScroll(ui.id("playlists"), list, float(playlists.size()) * (rowH + 2));
		if (playlists.empty())
		{
			g.textBlock(FontWeight::Regular, 13, {r.x + 24, y + 4, r.w - 48, 60}, "Create one with + or drag songs here.", t.textDim.alpha(0.8f));
		}
		int64_t dropOn = 0;
		for (size_t i = 0; i < playlists.size(); ++i)
		{
			const Playlist &p = playlists[i];
			const Rect b{r.x + 10, y + float(i) * (rowH + 2) - off, r.w - 20, rowH};
			if (b.bottom() < list.y || b.y > list.bottom())
			{
				continue;
			}
			const Ui::Hit h = item(ui.id("playlist", uint64_t(p.id)), b, "playlist", p.name, now == View::Kind::Playlist && app.view().playlist == p.id);
			if (app.drag.active && b.contains(ui.in.mx, ui.in.my) && list.contains(ui.in.mx, ui.in.my))
			{
				g.strokeRect(b, t.accent, 6, 1.5f);
				dropOn = ui.in.released[0] ? p.id : 0;
			}
			if (h.clicked)
			{
				app.go({View::Kind::Playlist, {}, p.id});
			}
			if (h.rightClicked)
			{
				app.playlistMenu(ui, p.id);
			}
		}
		ui.endScroll();
		if (app.drag.active && ui.in.released[0] && list.contains(ui.in.mx, ui.in.my))
		{
			const std::vector<int64_t> tracks = app.drag.tracks;
			app.drag = {};
			dropOn ? app.addToPlaylist(dropOn, tracks) : app.openDialog(Dialog::Kind::NewPlaylist, 0, {}, tracks);
		}
	}
}
