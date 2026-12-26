#include "app/Screens.h"
#include "core/Util.h"
#ifdef __ANDROID__
#include "platform/Android.h"
#endif
#include <algorithm>
#include <cmath>

namespace mp::screens
{
	std::string placeName(const App &app)
	{
		const std::string &dir = app.settings.musicDir;
#ifdef __ANDROID__
		static const std::string root = android::storage();
		if (dir == root)
		{
			return "Whole phone";
		}
		if (startsWith(dir, root + "/"))
		{
			return "Phone: " + dir.substr(root.size() + 1);
		}
		if (startsWith(dir, "/storage/"))
		{
			const size_t slash = dir.find('/', 9);
			return "Memory card" + (slash == std::string::npos ? "" : ": " + dir.substr(slash + 1));
		}
#endif
		return dir;
	}

	void phoneTop(App &app, Ui &ui, const Rect &r)
	{
		const View::Kind k = app.view().kind;
		const bool tab = k == View::Kind::Songs || k == View::Kind::Albums || k == View::Kind::Artists || k == View::Kind::Playlists;
		float x = r.x + ui.pad();
		if (!tab)
		{
			if (ui.iconButton(ui.id("back"), {r.x + 4, r.y + 4, 48, 48}, "chevron-left"))
			{
				app.back();
			}
			x = r.x + 56;
		}
		// the other screens have nothing to search in
		if (tab || k == View::Kind::Playlist)
		{
			const float right = r.right() - (tab ? 56.f : ui.pad());
			searchField(app, ui, {x, r.y + 7, right - x, 42});
		}
		if (tab && ui.iconButton(ui.id("settings"), {r.right() - 52, r.y + 4, 48, 48}, "settings", {}, ui.t.textDim))
		{
			app.go({View::Kind::Settings});
		}
		if (app.scanner.running())
		{
			const int total = app.scanner.total(), done = app.scanner.done();
			ui.progressBar({r.x, r.bottom() - 3, r.w, 3}, total ? float(done) / float(total) : 0.f, ui.t.accent);
			ui.redrawIn(0.2);
		}
	}

	void phoneTabs(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		g.fillRect(r, t.sidebar);
		struct Tab
		{
			const char *icon, *label;
			View::Kind kind, detail;
		};
		const Tab tabs[] = {{"songs", "Songs", View::Kind::Songs, View::Kind::Songs}, {"albums", "Albums", View::Kind::Albums, View::Kind::Album},
			{"artists", "Artists", View::Kind::Artists, View::Kind::Artist}, {"playlist", "Playlists", View::Kind::Playlists, View::Kind::Playlist}};
		const View::Kind now = app.view().kind;
		const float w = r.w / 4;
		for (int i = 0; i < 4; ++i)
		{
			const Tab &tab = tabs[i];
			const Rect b{r.x + float(i) * w, r.y, w, r.h};
			const Ui::Hit h = ui.interact(ui.id("tab", uint64_t(i)), b);
			const bool on = now == tab.kind || now == tab.detail;
			const Color c = on ? t.accent : t.textDim;
			if (h.held)
			{
				g.fillRect(b.inset(6, 4), t.hover, 10);
			}
			g.icon(tab.icon, {b.cx() - 11, b.y + 8, 22, 22}, c);
			g.textIn(FontWeight::SemiBold, 11, {b.x, b.y + 33, b.w, 18}, tab.label, c, 1);
			if (h.clicked)
			{
				app.goTab(tab.kind);
			}
		}
	}

	void miniPlayer(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		Player &p = *app.player;
		const Track *track = p.current();
		if (!track)
		{
			return;
		}
		ui.pushId("mini");
		g.fillRect(r, t.surface);
		const double duration = p.duration();
		g.fillRect({r.x, r.y, r.w, 2}, t.surface2);
		g.fillRect({r.x, r.y, r.w * float(duration > 0 ? std::clamp(p.position() / duration, 0.0, 1.0) : 0.0), 2}, t.accent);
		if (ui.iconButton(ui.id("next"), {r.right() - 56, r.cy() - 24, 48, 48}, "next"))
		{
			p.next();
		}
		if (ui.iconButton(ui.id("play"), {r.right() - 104, r.cy() - 24, 48, 48}, p.playing() ? "pause" : "play"))
		{
			p.toggle();
		}
		const Ui::Hit h = ui.interact(ui.id("open"), {r.x, r.y, r.w - 108, r.h});
		const Rect art{r.x + 10, r.cy() - 22, 44, 44};
		cover(app, ui, art, track, t.surface, 6);
		const float x = art.right() + 12, w = r.right() - 110 - x, a = g.lineHeight(14), b = g.lineHeight(13);
		const float y = r.cy() - (a + b) / 2;
		g.textIn(FontWeight::SemiBold, 14, {x, y, w, a}, track->title, t.text);
		g.textIn(FontWeight::Regular, 13, {x, y + a, w, b}, track->artist, t.textDim);
		if (p.playing())
		{
			ui.redrawIn(0.5);
		}
		if (h.clicked)
		{
			app.openNowPlaying();
		}
		ui.popId();
	}

	void nowPlaying(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		Player &p = *app.player;
		const PlayQueue &q = p.queue();
		const Track *track = p.current();
		if (!track)
		{
			app.closeNowPlaying();
			return;
		}
		ui.pushId("now-playing");
		if (ui.iconButton(ui.id("close"), {r.x + 4, r.y + 4, 48, 48}, "chevron-down"))
		{
			app.closeNowPlaying();
		}
		if (ui.iconButton(ui.id("more"), {r.right() - 52, r.y + 4, 48, 48}, "more"))
		{
			app.songMenu(ui, rowsOf({track->id}), {0}, {View::Kind::Songs});
		}
		if (ui.iconButton(ui.id("queue"), {r.right() - 104, r.y + 4, 48, 48}, "queue"))
		{
			app.closeNowPlaying();
			app.go({View::Kind::Queue});
		}

		// cover above the controls, beside them when the phone lies on its side
		const bool wide = r.w > r.h;
		const float controlsH = 270;
		const float side = wide ? std::min(r.h - 72, r.w * 0.42f) : std::min(r.w - 48, r.h - 60 - controlsH - 24);
		const Rect art = wide ? Rect{r.x + 32, r.y + 56 + (r.h - 72 - side) / 2, side, side} : Rect{r.cx() - side / 2, r.y + 60 + std::max(0.f, (r.h - 60 - controlsH - side) / 2), side, side};
		if (side > 40)
		{
			cover(app, ui, art, track, t.bg, 14);
		}
		const float x = wide ? art.right() + 32 : r.x + 24, w = r.right() - 24 - x;
		float y = wide ? r.y + 60 + std::max(0.f, (r.h - 60 - 236) / 2) : r.bottom() - controlsH;

		g.textIn(FontWeight::SemiBold, 21, {x, y, w, 30}, track->title, t.text);
		y += 32;
		const Rect who{x, y, std::min(w, g.textWidth(FontWeight::Regular, 15, track->artist) + 8), 28};
		const Ui::Hit artist = ui.interact(ui.id("artist"), who.inset(0, -4));
		g.textIn(FontWeight::Regular, 15, {x, y, w, 28}, track->artist, artist.held ? t.text : t.textDim);
		y += 40;

		const double duration = p.duration();
		const Slide seek = slide(ui, ui.id("seek"), {x, y, w, 36}, duration > 0 ? float(p.position() / duration) : 0.f, duration > 0);
		if (seek.released)
		{
			p.seek(double(seek.value) * duration);
		}
		y += 34;
		g.textIn(FontWeight::Regular, 12, {x, y, 80, 20}, formatTime(int64_t((seek.held ? double(seek.value) * duration : p.position()) * 1000)), t.textDim);
		g.textIn(FontWeight::Regular, 12, {x + w - 80, y, 80, 20}, formatTime(int64_t(duration * 1000)), t.textDim, 2);
		y += 60;

		const float cx = x + w / 2, step = std::min(76.f, (w - 48) / 4);
		auto small = [&](const char *id, float at, const char *icon, bool dim, bool on)
		{
			const Ui::Hit h = ui.interact(ui.id(id), {at - 26, y - 26, 52, 52});
			if (h.held)
			{
				g.fillRect({at - 26, y - 26, 52, 52}, t.hover, 26);
			}
			const float s = dim ? 21.f : 27.f;
			g.icon(icon, {at - s / 2, y - s / 2, s, s}, on ? t.accent : dim ? t.textDim : t.text);
			return h.clicked;
		};
		if (small("shuffle", cx - 2 * step, "shuffle", true, q.shuffle()))
		{
			p.setShuffle(!q.shuffle());
			app.toast(q.shuffle() ? "Shuffle is on" : "Shuffle is off");
		}
		if (small("previous", cx - step, "previous", false, false))
		{
			p.previous();
		}
		if (small("next", cx + step, "next", false, false))
		{
			p.next();
		}
		if (small("repeat", cx + 2 * step, q.repeat() == Repeat::One ? "repeat-one" : "repeat", true, q.repeat() != Repeat::Off))
		{
			p.setRepeat(Repeat((int(q.repeat()) + 1) % 3));
			static const char *names[] = {"Repeat is off", "Repeating the queue", "Repeating this song"};
			app.toast(names[int(q.repeat())]);
		}
		if (roundButton(ui, ui.id("play"), cx, y, 34, p.playing() ? "pause" : "play", ""))
		{
			p.toggle();
		}
		if (p.playing())
		{
			ui.redrawIn(0.25);
		}

		// opening another screen last, the song may change with it
		const std::string id = Library::artistId(track->artists.empty() ? track->artist : track->artists[0]);
		if (artist.clicked && app.library.artist(id))
		{
			app.closeNowPlaying();
			app.go({View::Kind::Artist, id});
		}
		// pulling the empty part or the cover down closes the screen like the arrow does
		const Ui::Hit pull = ui.interact(ui.id("pull"), r);
		if (pull.held && pull.dy > 110 && pull.dy > std::abs(pull.dx) * 1.5f)
		{
			app.closeNowPlaying();
		}
		ui.popId();
	}

	void playlists(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		const float headerH = 92, rowH = 64, pad = ui.pad();
		std::vector<const Playlist *> list;
		for (const Playlist &p : app.playlists())
		{
			if (app.search.empty() || toLower(p.name).find(toLower(app.search)) != std::string::npos)
			{
				list.push_back(&p);
			}
		}
		ui.pushId("playlists");
		const float off = ui.beginScroll(ui.id("list"), r, headerH + float(list.size()) * rowH + 24);
		const Rect in{r.x + pad, r.y - off, r.w - 2 * pad, headerH};
		listHeader(app, ui, in, "Playlists", formatCount(int64_t(list.size()), "playlist", "playlists"), {});
		if (ui.iconButton(ui.id("new"), {in.right() - 44, in.y + 12, 48, 48}, "plus", "New playlist"))
		{
			app.openDialog(Dialog::Kind::NewPlaylist);
		}
		if (ui.iconButton(ui.id("import"), {in.right() - 92, in.y + 12, 48, 48}, "folder", "Import M3U8", t.textDim))
		{
			app.importPlaylist();
		}
		if (list.empty())
		{
			g.textBlock(FontWeight::Regular, 14, {in.x, in.bottom() + 10, in.w, 60}, app.search.empty() ? "Create one with + or import an M3U8 file." : "Nothing found for \"" + app.search + "\"", t.textDim);
		}
		for (size_t i = 0; i < list.size(); ++i)
		{
			const Playlist &p = *list[i];
			const Rect b{r.x + pad - 8, r.y - off + headerH + float(i) * rowH, r.w - 2 * pad + 16, rowH};
			if (b.bottom() < r.y || b.y > r.bottom())
			{
				continue;
			}
			const Rect more{b.right() - 48, b.y, 48, b.h};
			const bool moreHit = ui.interact(ui.id("more", uint64_t(p.id)), more).clicked;
			const Ui::Hit h = ui.interact(ui.id("playlist", uint64_t(p.id)), b, true);
			if (h.held)
			{
				g.fillRect(b, t.hover, 8);
			}
			const Rect art{b.x + 8, b.cy() - 24, 48, 48};
			cover(app, ui, art, p.tracks.empty() ? nullptr : app.library.track(p.tracks[0]), t.bg, 6, "playlist");
			const float x = art.right() + 14, w = more.x - x, la = g.lineHeight(15), lb = g.lineHeight(13), y = b.cy() - (la + lb) / 2;
			g.textIn(FontWeight::SemiBold, 15, {x, y, w, la}, p.name, t.text);
			g.textIn(FontWeight::Regular, 13, {x, y + la, w, lb}, formatCount(int64_t(p.tracks.size()), "song", "songs"), t.textDim);
			g.icon("more", {more.cx() - 10, more.cy() - 10, 20, 20}, t.textDim);
			if (moreHit || h.rightClicked)
			{
				app.playlistMenu(ui, p.id);
			}
			else if (h.clicked)
			{
				app.go({View::Kind::Playlist, {}, p.id});
			}
		}
		ui.endScroll();
		ui.popId();
	}
}
