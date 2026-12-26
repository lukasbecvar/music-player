#include "app/Screens.h"
#include "core/Util.h"

namespace mp::screens
{
	void songs(App &app, Ui &ui, const Rect &r)
	{
		if (app.library.empty())
		{
			if (app.folderMissing())
			{
				emptyState(ui, r, "alert", app.accessDenied() ? "The permission to read music is missing" : "The music folder is not available", app.accessDenied() ? "Allow \"Music and audio\" in the settings of the app." : placeName(app));
			}
			else if (app.scanner.running())
			{
				emptyState(ui, r, "refresh", "Looking for music…", "Songs appear here as they are found.");
			}
			else
			{
				emptyState(ui, r, "songs", "No music found", "There are no songs in " + placeName(app));
			}
			const float y = r.y + std::max(90.f, r.h * 0.4f) + 84;
			if (!app.scanner.running())
			{
				if (ui.button(ui.id("again"), {r.cx() - 170, y, 150, 40}, "Try again", "refresh", ButtonStyle::Primary))
				{
					app.scan();
				}
				if (ui.button(ui.id("other"), {r.cx() - 10, y, 180, 40}, "Choose folder…", "folder", ButtonStyle::Outline))
				{
					app.chooseMusicDir();
				}
			}
			return;
		}
		const std::vector<Row> &rows = app.songRows();
		int64_t length = 0;
		std::vector<int64_t> ids;
		ids.reserve(rows.size());
		for (const Row &row : rows)
		{
			length += app.library.track(row.track)->tags.durationMs;
			ids.push_back(row.track);
		}
		const float pad = ui.pad();
		SongTable t;
		t.key = "songs";
		t.rows = &rows;
		t.sorting = "songs";
		const float banner = app.folderMissing() ? 64 : 0;
		t.headerH = 152 + banner;
		t.header = [&](const Rect &h)
		{
			if (banner > 0)
			{
				const Rect b{h.x + pad, h.y + 8, h.w - 2 * pad, 48};
				ui.g.fillRect(b, ui.t.surface, 8);
				ui.g.icon("alert", {b.x + 14, b.cy() - 9, 18, 18}, ui.t.warning);
				ui.g.textIn(FontWeight::Regular, 14, {b.x + 44, b.y, b.w - 180, b.h}, ui.touch ? "The music folder is not available" : "The music folder is not available. Is the disk connected?", ui.t.text);
				if (ui.button(ui.id("retry"), {b.right() - 120, b.y + 7, 110, 34}, "Try again", {}, ButtonStyle::Primary))
				{
					app.scan();
				}
			}
			const Rect in{h.x + pad, h.y + banner, h.w - 2 * pad, h.h - banner};
			listHeader(app, ui, in, app.search.empty() ? "All songs" : "Songs", formatCount(int64_t(rows.size()), "song", "songs") + (rows.empty() ? "" : " · " + formatLength(length)), ids);
			sortButton(app, ui, {in.x, in.y + 94, in.w, 36}, "songs", {}, {{SortBy::Title, "Title"}, {SortBy::Artist, "Artist"}, {SortBy::Album, "Album"},
				{SortBy::Released, "Release date"}, {SortBy::Added, "Date added"}, {SortBy::Length, "Length"}, {SortBy::FileName, "File name"}});
		};
		t.empty = "Nothing found for \"" + app.search + "\"";
		songTable(app, ui, r, t);
	}
}
