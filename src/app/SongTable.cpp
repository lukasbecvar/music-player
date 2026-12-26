#include "app/Screens.h"
#include "core/Util.h"
#include "library/Text.h"
#include <algorithm>
#include <cmath>

namespace mp::screens
{
	namespace
	{
		constexpr float kSectionH = 44;
	}

	void songTable(App &app, Ui &ui, const Rect &r, const SongTable &spec)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		const std::vector<Row> &rows = *spec.rows;
		const float kPad = ui.pad(), kColumnsH = ui.phone ? 0.f : 34.f; // a phone has no columns to name
		const float rowH = std::round(std::max(ui.touch ? 62.f : 52.f, g.lineHeight(14) + g.lineHeight(13) + 12));
		const Ui::Id scroll = ui.id("table:" + spec.key);
		std::set<uint64_t> &selected = app.selected[spec.key];
		ui.pushId(spec.key);

		// rows and section titles from top to bottom
		const float titles = rows.empty() ? 0 : kColumnsH, start = spec.headerH + titles;
		auto sectionsAbove = [&](size_t row) // titles before this row, its own included
		{
			return float(std::count_if(spec.sections.begin(), spec.sections.end(), [&](const auto &s) { return s.first <= row; }));
		};
		auto rowTop = [&](size_t i)
		{
			return start + float(i) * rowH + sectionsAbove(i) * kSectionH;
		};
		const float total = start + float(rows.size()) * rowH + float(spec.sections.size()) * kSectionH + 24;

		const bool dragHere = app.drag.active && app.drag.from == spec.key && spec.reorder;
		const bool active = ui.inputOk() && !ui.textInputActive();
		// keyboard: a moving mark with Up and Down
		if (active && !rows.empty())
		{
			size_t &at = app.anchor[spec.key];
			auto select = [&](size_t i)
			{
				at = i;
				selected = {rows[i].key};
				ui.scrollIntoView(scroll, rowTop(i) - kSectionH, rowTop(i) + rowH + 8);
			};
			if (ui.in.key(SDLK_DOWN) && !ui.in.ctrl())
			{
				select(selected.empty() ? 0 : std::min(at + 1, rows.size() - 1));
			}
			else if (ui.in.key(SDLK_UP) && !ui.in.ctrl())
			{
				select(at > 0 && at < rows.size() ? at - 1 : 0);
			}
			else if (ui.in.key(SDLK_A) && ui.in.ctrl())
			{
				for (const Row &row : rows)
				{
					selected.insert(row.key);
				}
			}
		}

		// the list follows the music from song to song; shuffled it would only jump around
		const PlayQueue::Item *item = app.player->queue().current();
		if (item && !rows.empty() && !app.drag.active)
		{
			const auto [it, opened] = app.followed.try_emplace(spec.key, App::Followed{item->uid, 0});
			App::Followed &f = it->second;
			if (!opened && f.uid != item->uid)
			{
				f.uid = item->uid;
				// a playlist can hold a song twice, the one after the last is meant
				for (size_t k = 1; k <= rows.size() && !app.player->queue().shuffle(); ++k)
				{
					const size_t i = (f.row + k) % rows.size();
					if (rows[i].track != item->track)
					{
						continue;
					}
					f.row = i;
					const float y = rowTop(i), at = ui.scrollOffset(scroll);
					if (y < at + kColumnsH || y + rowH > at + r.h)
					{
						ui.scrollTo(scroll, std::clamp(y - (r.h - rowH) / 2, 0.f, std::max(0.f, total - r.h)));
					}
					break;
				}
			}
		}

		const float off = ui.beginScroll(scroll, r, total);
		const float top = r.y - off;
		if (spec.header)
		{
			spec.header({r.x, top, r.w, spec.headerH});
		}
		if (rows.empty())
		{
			if (!spec.empty.empty())
			{
				g.textIn(FontWeight::Regular, 14, {r.x + kPad, top + spec.headerH + 20, r.w - 2 * kPad, 24}, spec.empty, t.textDim);
			}
			ui.endScroll();
			ui.popId();
			return;
		}

		// columns
		const float x = r.x + kPad, right = r.right() - kPad;
		const float buttonsW = ui.touch ? spec.reorder ? 84.f : 40.f : 0.f; // menu, handle for moving
		const float timeW = ui.phone ? 0.f : 64.f, timeX = right - buttonsW - timeW, dateW = r.w > 720 ? std::ceil(g.textWidth(FontWeight::Regular, 13, "30 Nov 2020")) + 32 : 0.f;
		const float albumW = spec.album && r.w > 560 ? std::floor((right - x) * 0.3f) : 0.f;
		const float leadW = !ui.phone ? 44.f : spec.number ? 34.f : 0.f, coverSide = ui.touch ? 46.f : 40.f, coverW = spec.cover ? coverSide + 14 : 0.f;
		const float titleX = x + leadW + coverW, titleW = timeX - dateW - albumW - titleX - (ui.phone ? 6.f : 16.f);
		const float albumX = titleX + titleW + 16, dateX = albumX + albumW;
		auto numberW = [&](float w)
		{
			return w - 16;
		};

		const Track *current = app.player->current();
		const uint64_t currentUid = app.player->queue().current() ? app.player->queue().current()->uid : 0;
		const bool isQueue = app.view().kind == View::Kind::Queue;
		size_t first = 0, last = rows.size();
		// binary search would also do, but the position is linear except for a few section titles
		first = size_t(std::clamp((off - start - float(spec.sections.size()) * kSectionH) / rowH, 0.f, float(rows.size())));
		auto indexAt = [&](float y) // row boundary nearest to a pointer position, for drops
		{
			size_t i = 0;
			while (i < rows.size() && top + rowTop(i) + rowH / 2 < y)
			{
				++i;
			}
			return i;
		};

		std::optional<size_t> menuFor;
		for (const auto &[row, name] : spec.sections)
		{
			const float y = top + rowTop(row) - kSectionH;
			if (y < r.bottom() && y + kSectionH > r.y)
			{
				g.textIn(FontWeight::SemiBold, 14, {x + 8, y + 10, right - x, kSectionH - 12}, name, t.textDim);
			}
		}
		for (size_t i = first; i < last; ++i)
		{
			const Rect rr{r.x + kPad - 8, top + rowTop(i), r.w - 2 * kPad + 16, rowH};
			if (rr.bottom() < r.y)
			{
				continue;
			}
			if (rr.y > r.bottom())
			{
				break;
			}
			const Row &row = rows[i];
			const Track *track = app.library.track(row.track);
			if (!track)
			{
				continue;
			}
			const Ui::Id id = ui.id("row", row.key);
			const bool sel = selected.count(row.key) != 0;
			const bool playing = isQueue ? row.key == currentUid : current && current->id == row.track;
			const Rect lead{rr.x, rr.y, leadW + 4, rr.h};
			const bool overLead = !ui.touch && ui.hovering(lead) && !app.drag.active;
			// before the row, they lie on top of it
			const Rect more{timeX + timeW, rr.y, 40, rr.h}, grip{more.right() + 4, rr.y, 40, rr.h};
			const bool moreHit = ui.touch && ui.interact(ui.id("more", row.key), more).clicked;
			const bool gripHit = ui.touch && spec.reorder && ui.interact(ui.id("grip", row.key), grip).held && ui.in.pressed[0];
			const Ui::Hit hit = ui.interact(id, rr, ui.touch);
			const bool lifted = app.drag.active && dragHere && app.drag.keys.front() == row.key;
			if (sel)
			{
				g.fillRect(rr, t.accentSoft, 6);
			}
			if ((hit.hovered && !app.drag.active) || (ui.touch && lifted))
			{
				g.fillRect(rr, t.hover, 6);
			}
			const Color behind = sel ? t.bg.mix(Color::rgb(0x3ddc97), 0.15f) : t.bg;
			const float dim = track->missing ? 0.45f : 1.f;
			const Color main = (playing ? t.accent : t.text).alpha(dim), second = t.textDim.alpha(dim);

			// number, what is playing, or a play button under the pointer
			const Rect leadIcon{lead.x + 14, rr.cy() - 9, 18, 18};
			if (ui.touch && !spec.number && leadW == 0)
			{
				// the cover shows what is playing
			}
			else if (hit.hovered && !ui.touch && !app.drag.active && !track->missing)
			{
				g.icon(playing && app.player->playing() ? "pause" : "play", leadIcon, overLead ? t.accent : t.text);
			}
			else if (playing)
			{
				g.icon(app.player->playing() ? "volume" : "pause", leadIcon, t.accent);
			}
			else
			{
				const std::string n = track->missing ? "!" : spec.number ? (track->tags.track ? std::to_string(track->tags.track) : "–") : std::to_string(i + 1);
				g.textIn(FontWeight::Regular, 13, {lead.x + 2, rr.y, leadW - 4, rr.h}, n, second, 1);
			}
			if (spec.cover)
			{
				const Rect art{x + leadW, rr.cy() - coverSide / 2, coverSide, coverSide};
				cover(app, ui, art, track, behind, 4);
				if (playing && leadW == 0)
				{
					g.fillRect(art, Color::rgb(0x000000, 0x90), 4);
					g.icon(app.player->playing() ? "volume" : "pause", {art.cx() - 10, art.cy() - 10, 20, 20}, t.accent);
				}
			}
			const float lineA = g.lineHeight(14), lineB = g.lineHeight(13), textY = rr.cy() - (lineA + lineB + 1) / 2;
			g.textIn(FontWeight::Regular, 14, {titleX, textY, titleW, lineA}, track->title, main);
			g.textIn(FontWeight::Regular, 13, {titleX, textY + lineA + 1, titleW, lineB}, track->missing ? track->artist + " · file missing" : ui.phone ? formatTime(track->tags.durationMs) + " · " + track->artist : track->artist, second);
			if (albumW > 0)
			{
				g.textIn(FontWeight::Regular, 13, {albumX, rr.y, albumW - 16, rr.h}, track->album, second);
			}
			if (dateW > 0 && track->tags.date)
			{
				g.textIn(FontWeight::Regular, 13, {dateX, rr.y, numberW(dateW), rr.h}, formatDate(track->tags.date), second, 2);
			}
			if (timeW > 0)
			{
				g.textIn(FontWeight::Regular, 13, {timeX, rr.y, timeW - 8, rr.h}, formatTime(track->tags.durationMs), second, 2);
			}
			if (ui.touch)
			{
				g.icon("more", {more.cx() - 10, more.cy() - 10, 20, 20}, t.textDim);
				if (spec.reorder)
				{
					g.icon("grip", {grip.cx() - 10, grip.cy() - 10, 20, 20}, lifted ? t.accent : t.textDim);
				}
			}

			// mouse
			const auto activate = [&]
			{
				if (playing)
				{
					app.player->toggle();
				}
				else if (isQueue)
				{
					app.player->playItem(row.key);
				}
				else
				{
					app.play(rows, i);
				}
			};
			if (ui.touch)
			{
				// a tap plays, holding opens the menu, holding and moving gives the row a new place
				if (hit.clicked)
				{
					playing ? app.openNowPlaying() : activate();
				}
				if (moreHit || hit.rightClicked)
				{
					menuFor = i;
				}
				if (spec.reorder && (gripHit || (hit.dragStarted && ui.in.down[0])))
				{
					app.drag = {true, {row.track}, {row.key}, spec.key};
					ui.holdScroll();
				}
				continue;
			}
			if (hit.clicked && overLead)
			{
				activate();
			}
			else if (hit.doubleClicked && !overLead && !ui.in.ctrl() && !ui.in.shift())
			{
				playing && app.player->playing() ? app.player->seek(0) : activate();
			}
			else if (hit.clicked)
			{
				size_t &anchor = app.anchor[spec.key];
				if (ui.in.shift() && anchor < rows.size())
				{
					if (!ui.in.ctrl())
					{
						selected.clear();
					}
					for (size_t k = std::min(anchor, i); k <= std::max(anchor, i); ++k)
					{
						selected.insert(rows[k].key);
					}
				}
				else if (ui.in.ctrl())
				{
					if (!selected.erase(row.key))
					{
						selected.insert(row.key);
					}
					anchor = i;
				}
				else
				{
					selected = {row.key};
					anchor = i;
				}
				ui.redraw();
			}
			if (hit.rightClicked)
			{
				if (!sel)
				{
					selected = {row.key};
					app.anchor[spec.key] = i;
				}
				menuFor = i;
			}
			if (hit.dragStarted && ui.in.down[0])
			{
				if (!sel)
				{
					selected = {row.key};
					app.anchor[spec.key] = i;
				}
				Drag d;
				d.active = true;
				d.from = spec.key;
				for (const Row &s : rows)
				{
					if (selected.count(s.key))
					{
						d.tracks.push_back(s.track);
						d.keys.push_back(s.key);
					}
				}
				app.drag = std::move(d);
			}
		}

		// a new place for dragged rows
		if (dragHere && r.contains(ui.in.mx, ui.in.my))
		{
			const size_t to = indexAt(ui.in.my);
			const float y = top + (to < rows.size() ? rowTop(to) : rowTop(rows.size() - 1) + rowH);
			g.fillRect({r.x + kPad - 8, y - 1, r.w - 2 * kPad + 16, 2}, t.accent, 1);
			const float edge = 50, near = ui.in.my < r.y + edge ? ui.in.my - r.y - edge : ui.in.my > r.bottom() - edge ? ui.in.my - r.bottom() + edge : 0;
			if (near != 0)
			{
				ui.scrollTo(scroll, std::clamp(off + near * ui.dt * 14, 0.f, std::max(0.f, total - r.h)), false);
			}
			if (ui.in.released[0])
			{
				spec.reorder(app.drag.keys, to);
				app.drag = {};
			}
		}

		// column titles stay at the top once the header has scrolled away
		const float ty = std::max(r.y, top + spec.headerH);
		if (kColumnsH > 0)
		{
			g.fillRect({r.x, ty, r.w - 12, kColumnsH}, t.bg);
			g.fillRect({r.x + kPad - 8, ty + kColumnsH - 1, r.w - 2 * kPad + 16, 1}, t.border);
			const Sorting sorting = spec.sorting.empty() ? Sorting{} : app.settings.sorting(spec.sorting, {});
			auto column = [&](const char *name, SortBy by, const Rect &c, int align)
			{
				const bool sortable = !spec.sorting.empty(), used = sortable && sorting.by == by;
				Color color = used ? t.text : t.textDim;
				if (sortable)
				{
					const Ui::Hit h = ui.interact(ui.id("column", uint64_t(by)), c);
					if (h.hovered)
					{
						ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
						color = t.text;
					}
					if (h.clicked)
					{
						app.settings.setSorting(spec.sorting, {by, used ? !sorting.descending : by == SortBy::Released});
					}
				}
				const float w = g.textWidth(FontWeight::SemiBold, 12, name);
				g.textIn(FontWeight::SemiBold, 12, c, name, color, align);
				if (used)
				{
					const float ax = align == 2 ? c.right() - w - 16 : c.x + w + 4;
					g.icon(sorting.descending ? "arrow-down" : "arrow-up", {ax, c.cy() - 6, 12, 12}, t.accent);
				}
			};
			g.textIn(FontWeight::SemiBold, 12, {r.x + kPad - 6, ty, leadW - 4, kColumnsH}, "#", t.textDim, 1);
			column("Title", SortBy::Title, {titleX, ty, titleW, kColumnsH}, 0);
			if (albumW > 0)
			{
				column("Album", SortBy::Album, {albumX, ty, albumW - 16, kColumnsH}, 0);
			}
			if (dateW > 0)
			{
				column("Released", SortBy::Released, {dateX, ty, numberW(dateW), kColumnsH}, 2);
			}
			column("Time", SortBy::Length, {timeX, ty, timeW - 8, kColumnsH}, 2);
		}
		ui.endScroll();

		std::vector<size_t> chosen;
		if (menuFor && ui.touch)
		{
			chosen = {*menuFor};
		}
		else if (menuFor || (active && (ui.in.key(SDLK_RETURN) || ui.in.key(SDLK_DELETE))))
		{
			for (size_t i = 0; i < rows.size(); ++i)
			{
				if (selected.count(rows[i].key))
				{
					chosen.push_back(i);
				}
			}
		}
		if (menuFor && !chosen.empty())
		{
			app.songMenu(ui, rows, chosen, app.view());
		}
		else if (!chosen.empty() && ui.in.key(SDLK_RETURN))
		{
			isQueue ? app.player->playItem(rows[chosen[0]].key) : app.play(rows, chosen[0]);
		}
		else if (!chosen.empty() && ui.in.key(SDLK_DELETE))
		{
			if (isQueue)
			{
				for (const size_t i : chosen)
				{
					app.player->removeItem(rows[i].key);
				}
				selected.clear();
			}
			else if (const Playlist *p = app.view().kind == View::Kind::Playlist ? app.playlist(app.view().playlist) : nullptr)
			{
				std::vector<int64_t> left;
				for (size_t i = 0; i < p->tracks.size(); ++i)
				{
					if (!selected.count(uint64_t(i)))
					{
						left.push_back(p->tracks[i]);
					}
				}
				app.setPlaylistTracks(p->id, std::move(left));
				selected.clear();
			}
		}
		ui.popId();
	}
}
