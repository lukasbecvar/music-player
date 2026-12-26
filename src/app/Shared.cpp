#include "app/Screens.h"
#include "core/Util.h"
#include <algorithm>
#include <cmath>

namespace mp::screens
{
	std::vector<Row> rowsOf(const std::vector<int64_t> &tracks)
	{
		std::vector<Row> rows;
		rows.reserve(tracks.size());
		for (const int64_t id : tracks)
		{
			rows.push_back({id, uint64_t(id)});
		}
		return rows;
	}

	void cover(App &app, Ui &ui, const Rect &r, const Track *t, Color behind, float radius, const char *icon)
	{
		Gfx &g = ui.g;
		SDL_Texture *tex = app.covers.get(t, int(std::ceil(r.w * g.scale())));
		if (tex)
		{
			g.image(tex, r, true, radius, behind);
			return;
		}
		g.fillRect(r, ui.t.surface2, radius);
		const float s = r.w * 0.42f;
		g.icon(icon, {r.cx() - s / 2, r.cy() - s / 2, s, s}, ui.t.textDim.alpha(0.55f));
	}

	bool roundButton(Ui &ui, Ui::Id id, float cx, float cy, float radius, const char *icon, const char *tip, bool filled)
	{
		const Rect r{cx - radius, cy - radius, radius * 2, radius * 2};
		const Ui::Hit h = ui.interact(id, r);
		if (h.hovered)
		{
			ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
			ui.tooltip(tip);
		}
		const float hv = ui.anim(id, h.hovered ? 1.f : 0.f, 20.f);
		if (filled)
		{
			ui.g.fillRect(r, ui.t.accent.mix(ui.t.accentHover, hv), radius);
		}
		else
		{
			ui.g.fillRect(r, ui.t.hover.alpha(hv), radius);
		}
		const float s = std::round(radius * 0.9f);
		ui.g.icon(icon, {cx - s / 2, cy - s / 2, s, s}, filled ? ui.t.onAccent : ui.t.text);
		return h.clicked;
	}

	void listHeader(App &app, Ui &ui, const Rect &r, const std::string &title, const std::string &info, const std::vector<int64_t> &tracks)
	{
		Gfx &g = ui.g;
		g.textIn(FontWeight::SemiBold, 28, {r.x, r.y + 14, r.w, 40}, title, ui.t.text);
		g.textIn(FontWeight::Regular, 14, {r.x, r.y + 54, r.w, 22}, info, ui.t.textDim);
		if (!tracks.empty())
		{
			if (roundButton(ui, ui.id("play-all"), r.x + 24, r.y + 112, 24, "play", "Play all"))
			{
				app.playAll(tracks, false);
			}
			if (roundButton(ui, ui.id("shuffle-all"), r.x + 78, r.y + 112, 20, "shuffle", "Shuffle all", false))
			{
				app.playAll(tracks, true);
			}
		}
	}

	void sortButton(App &app, Ui &ui, const Rect &area, const std::string &view, Sorting fallback, const std::vector<std::pair<SortBy, const char *>> &choices)
	{
		Gfx &g = ui.g;
		const Sorting s = app.settings.sorting(view, fallback);
		std::string label = choices[0].second;
		for (const auto &[by, name] : choices)
		{
			label = by == s.by ? name : label;
		}
		const float w = g.textWidth(FontWeight::Regular, 14, label) + 50;
		const Rect r{area.right() - w, area.y, w, area.h};
		const Ui::Id id = ui.id("sort:" + view);
		const Ui::Hit h = ui.interact(id, r);
		if (h.hovered)
		{
			ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
			ui.tooltip("Sort order");
		}
		g.fillRect(r, ui.t.hover.alpha(ui.anim(id, h.hovered ? 1.f : 0.f, 20.f)), 6);
		g.textIn(FontWeight::Regular, 14, {r.x + 14, r.y, w - 44, r.h}, label, ui.t.textDim);
		g.icon(s.descending ? "arrow-down" : "arrow-up", {r.right() - 30, r.cy() - 8, 16, 16}, ui.t.textDim);
		if (h.clicked)
		{
			std::vector<MenuItem> m;
			for (const auto &[by, name] : choices)
			{
				MenuItem i;
				i.label = name;
				i.checked = by == s.by;
				i.action = [&app, view, by, s]
				{
					// dates are mostly wanted from the top
					const bool down = by == s.by ? s.descending : by == SortBy::Added || by == SortBy::Released;
					app.settings.setSorting(view, {by, down});
				};
				m.push_back(std::move(i));
			}
			m.push_back(MenuItem::sep());
			for (const bool down : {false, true})
			{
				MenuItem i;
				i.label = down ? "Descending" : "Ascending";
				i.checked = down == s.descending;
				i.action = [&app, view, s, down] { app.settings.setSorting(view, {s.by, down}); };
				m.push_back(std::move(i));
			}
			ui.openMenu(r.right() - 220, r.bottom() + 4, std::move(m), 220);
		}
	}

	void emptyState(Ui &ui, const Rect &r, const char *icon, const std::string &title, const std::string &text)
	{
		Gfx &g = ui.g;
		const float cy = r.y + std::max(90.f, r.h * 0.4f);
		g.icon(icon, {r.cx() - 28, cy - 80, 56, 56}, ui.t.textDim.alpha(0.5f));
		g.textIn(FontWeight::SemiBold, 18, {r.x + 20, cy - 8, r.w - 40, 28}, title, ui.t.text, 1);
		const float w = std::min(460.f, r.w - 40);
		g.textBlock(FontWeight::Regular, 14, {r.cx() - w / 2, cy + 26, w, 80}, text, ui.t.textDim, 1);
	}

	namespace
	{
		float gap(const Ui &ui)
		{
			return ui.phone ? 14.f : 20.f;
		}
		int columns(const Ui &ui, float width)
		{
			const float card = ui.phone ? 140.f : 168.f;
			return std::max(2, int((width - 2 * ui.pad() + gap(ui)) / (card + gap(ui))));
		}
		float cardWidth(const Ui &ui, float width)
		{
			const int n = columns(ui, width);
			return std::floor((width - 2 * ui.pad() - gap(ui) * float(n - 1)) / float(n));
		}
		float cardHeight(const Ui &ui, float width)
		{
			return cardWidth(ui, width) + 14 + ui.g.lineHeight(14) + ui.g.lineHeight(13) + 22;
		}
	}

	float albumGridHeight(const Ui &ui, float width, size_t count)
	{
		const int n = columns(ui, width);
		return float((int(count) + n - 1) / n) * cardHeight(ui, width);
	}

	void albumGrid(App &app, Ui &ui, const Rect &r, float top, const std::vector<const Album *> &albums)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		const int n = columns(ui, r.w);
		const float kPad = ui.pad(), kGap = gap(ui), w = cardWidth(ui, r.w), h = cardHeight(ui, r.w);
		const Rect clip = g.clip();
		const int first = std::max(0, int((clip.y - top) / h)), last = int((clip.bottom() - top) / h) + 1;
		const Track *playing = app.player->current();
		for (int i = first * n; i < std::min(int(albums.size()), last * n); ++i)
		{
			const Album &a = *albums[size_t(i)];
			const Rect card{r.x + kPad + float(i % n) * (w + kGap), top + float(i / n) * h, w, h - 12};
			const Rect hot = card.inset(-8, -8);
			const Ui::Id id = ui.id(a.id);
			const Rect play{card.right() - 52, card.y + w - 52, 44, 44};
			const bool overPlay = !ui.touch && ui.hovering(play);
			const bool over = ui.hovering(hot);
			const float hv = ui.anim(id, over ? 1.f : 0.f, 18.f);
			const Color back = t.bg.mix(t.surface, hv);
			g.fillRect(hot, back, 10);
			// decoding covers for cards that fly by would only slow the scrolling down, Covers drops those itself
			cover(app, ui, {card.x, card.y, w, w}, app.library.track(a.coverTrack), back, 8, "albums");
			const bool current = playing && playing->albumId == a.id;
			float y = card.y + w + 10;
			g.textIn(FontWeight::SemiBold, 14, {card.x, y, w, g.lineHeight(14)}, a.title, current ? t.accent : t.text);
			y += g.lineHeight(14) + 2;
			g.textIn(FontWeight::Regular, 13, {card.x, y, w, g.lineHeight(13)}, (a.date ? std::to_string(a.date / 10000) + " · " : "") + a.artist, t.textDim);
			bool clickedPlay = false;
			if (hv > 0.05f && !ui.touch)
			{
				g.shadow(play, 22, 8, Color::rgb(0x000000, uint8_t(0x80 * hv)));
				const bool pause = current && app.player->playing();
				if (roundButton(ui, ui.id(a.id, 1), play.cx(), play.cy(), 22, pause ? "pause" : "play", pause ? "Pause" : "Play"))
				{
					clickedPlay = true;
					current ? app.player->toggle() : app.playAll(a.tracks, false);
				}
			}
			if (clickedPlay || overPlay)
			{
				continue;
			}
			const Ui::Hit hit = ui.interact(id, hot, ui.touch);
			if (hit.hovered)
			{
				ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
			}
			if (hit.dragStarted && !ui.touch)
			{
				app.drag = {true, a.tracks, {}, "album"};
			}
			if (hit.clicked)
			{
				app.go({View::Kind::Album, a.id});
			}
			if (hit.rightClicked)
			{
				app.albumMenu(ui, a);
			}
		}
	}
}
