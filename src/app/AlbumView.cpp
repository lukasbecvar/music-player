#include "app/Screens.h"
#include "core/Util.h"
#include "library/Text.h"
#include <algorithm>

namespace mp::screens
{
	void album(App &app, Ui &ui, const Rect &r)
	{
		const Album *a = app.library.album(app.view().id);
		if (!a)
		{
			emptyState(ui, r, "albums", "This album is gone", "Its files were moved, removed or tagged differently.");
			return;
		}
		const std::vector<Row> rows = rowsOf(a->tracks);
		SongTable t;
		t.key = app.view().key();
		t.rows = &rows;
		t.cover = t.album = false;
		t.number = true;
		if (a->discs > 1)
		{
			int disc = 0;
			for (size_t i = 0; i < rows.size(); ++i)
			{
				const int d = std::max(1, app.library.track(rows[i].track)->tags.disc);
				if (d != disc)
				{
					disc = d;
					t.sections.emplace_back(i, "Disc " + std::to_string(d));
				}
			}
		}
		const float art = r.w > 700 ? 220.f : ui.phone ? std::min(220.f, r.w - 120) : 160.f;
		t.headerH = art + (ui.phone ? 176 : 40);
		t.header = [&](const Rect &h)
		{
			Gfx &g = ui.g;
			const Rect c{ui.phone ? h.cx() - art / 2 : h.x + 24, h.y + (ui.phone ? 6 : 16), art, art};
			cover(app, ui, c, app.library.track(a->coverTrack), ui.t.bg, 10, "albums");
			// beside the cover, on a phone below it
			const float x = ui.phone ? h.x + ui.pad() : c.right() + 28, w = h.right() - ui.pad() - x;
			float y = ui.phone ? c.bottom() + 12 : c.y + 10;
			if (!ui.phone)
			{
				g.textIn(FontWeight::SemiBold, 12, {x, y, w, 20}, "ALBUM", ui.t.textDim);
				y += 24;
			}
			const float size = ui.phone ? 22.f : 28.f;
			// long names take two lines
			std::vector<std::string> lines = g.wrap(FontWeight::SemiBold, size, a->title, w);
			if (lines.size() > 2 || (lines.size() == 2 && (art < 200 || ui.phone)))
			{
				lines = {a->title};
			}
			for (const std::string &l : lines)
			{
				g.textIn(FontWeight::SemiBold, size, {x, y, w, 38}, l, ui.t.text);
				y += 38;
			}
			const Artist *artist = app.library.artist(Library::artistId(a->artist));
			const float nameW = std::min(w, g.textWidth(FontWeight::SemiBold, 14, a->artist));
			const Rect link{x, y + 4, nameW, 24};
			const Ui::Hit hit = ui.interact(ui.id("album-artist"), link);
			g.textIn(FontWeight::SemiBold, 14, link, a->artist, artist && hit.hovered ? ui.t.accent : ui.t.text);
			const std::string info = (a->date ? " · " + formatDate(a->date) : "") + " · " + formatCount(int64_t(a->tracks.size()), "song", "songs") + " · " + formatLength(a->durationMs);
			g.textIn(FontWeight::Regular, 14, {x + nameW, y + 4, std::max(0.f, w - nameW), 24}, info, ui.t.textDim);
			if (artist && hit.hovered)
			{
				ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
			}
			const float by = ui.phone ? h.bottom() - 40 : c.bottom() - 26;
			const Track *now = app.player->current();
			const bool playing = now && now->albumId == a->id && app.player->playing();
			if (roundButton(ui, ui.id("play-album"), x + 24, by, 24, playing ? "pause" : "play", playing ? "Pause" : "Play"))
			{
				now && now->albumId == a->id ? app.player->toggle() : app.playAll(a->tracks, false);
			}
			if (roundButton(ui, ui.id("shuffle-album"), x + 78, by, 20, "shuffle", "Shuffle", false))
			{
				app.playAll(a->tracks, true);
			}
			if (roundButton(ui, ui.id("more-album"), x + 126, by, 20, "more", "More", false))
			{
				app.albumMenu(ui, *a);
			}
			if (artist && hit.clicked)
			{
				app.go({View::Kind::Artist, artist->id});
			}
		};
		songTable(app, ui, r, t);
	}
}
