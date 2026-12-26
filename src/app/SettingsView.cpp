#include "app/Screens.h"
#include "core/Util.h"
#ifdef __ANDROID__
#include "platform/Android.h"
#endif
#include <algorithm>
#include <cmath>

namespace mp::screens
{
	void firstRun(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const float w = std::min(520.f, r.w - 40), x = r.cx() - w / 2;
		float y = std::max(ui.phone ? 24.f : 70.f, r.h / 2 - 230);
		g.svg("app", {r.cx() - 44, y, 88, 88});
		y += 108;
		g.textIn(FontWeight::SemiBold, 28, {x, y, w, 40}, ui.phone ? "Music Player" : "Welcome to Music Player", ui.t.text, 1);
		y += 50;
		y += g.textBlock(FontWeight::Regular, 15, {x, y, w, 60}, "Choose the folder with your music. Everything inside is read, nothing is ever changed.", ui.t.textDim, 1);
		y += 26;
#ifdef __ANDROID__
		if (app.accessDenied())
		{
			y += g.textBlock(FontWeight::Regular, 14, {x, y, w, 60}, "Music Player needs the permission \"Music and audio\" to read your songs.", ui.t.warning, 1) + 16;
			if (ui.button(ui.id("permission"), {r.cx() - 130, y, 260, 50}, "Open app settings", "settings", ButtonStyle::Outline))
			{
				android::openSettings();
			}
			y += 66;
		}
		const std::string storage = android::storage();
		const auto use = [&](const std::string &dir)
		{
			app.withMusicAccess([&app, dir] { app.setMusicDir(dir); });
		};
		if (ui.button(ui.id("music"), {r.cx() - 130, y, 260, 50}, "Use the Music folder", "songs", ButtonStyle::Primary))
		{
			use(joinPath(storage, "Music"));
		}
		if (ui.button(ui.id("other"), {r.cx() - 130, y + 62, 260, 50}, "Choose another folder", "folder", ButtonStyle::Outline))
		{
			app.chooseMusicDir();
		}
		if (ui.button(ui.id("whole"), {r.cx() - 130, y + 124, 260, 50}, "Search the whole phone", "search", ButtonStyle::Outline))
		{
			use(storage);
		}
		return;
#endif
		if (ui.button(ui.id("choose"), {r.cx() - 120, y, 240, 46}, "Choose music folder", "folder", ButtonStyle::Primary))
		{
			app.chooseMusicDir();
		}
		y += 74;
		g.textIn(FontWeight::Regular, 13, {x, y, w, 20}, "or type its path", ui.t.textDim, 1);
		y += 28;
		const bool enter = ui.textField(ui.id("path"), {x, y, w - 90, 40}, app.typedDir, "/home/me/Music");
		if ((ui.button(ui.id("open"), {x + w - 80, y, 80, 40}, "Open", {}, ButtonStyle::Outline) || enter) && !trim(app.typedDir).empty())
		{
			app.setMusicDir(app.typedDir);
			ui.blur();
		}
	}

	void settings(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		Settings &s = app.settings;
		ui.pushId("settings");
		static float height = 900; // measured while drawing, right from the second frame on
		const float off = ui.beginScroll(ui.id("page"), r, height);
		const float x = r.x + ui.pad(), w = std::min(760.f, r.w - 2 * ui.pad());
		const bool narrow = ui.phone && r.w < 560; // controls go below their texts
		float y = r.y - off;
		g.textIn(FontWeight::SemiBold, 28, {x, y + 14, w, 40}, "Settings", t.text);
		y += 72;

		auto card = [&](float h)
		{
			const Rect c{x, y, w, h};
			g.fillRect(c, t.sidebar, 10);
			y += h + 14;
			return c.inset(ui.phone ? 16.f : 20.f, 16);
		};
		auto heading = [&](const Rect &c, const std::string &title, const std::string &text, float room)
		{
			room = narrow ? 0 : room;
			g.textIn(FontWeight::SemiBold, 15, {c.x, c.y, c.w - room, 24}, title, t.text);
			g.textIn(FontWeight::Regular, 13, {c.x, c.y + 26, c.w - room, 22}, text, t.textDim);
		};

		{
			const Rect c = card(narrow ? 226 : 128);
			heading(c, "Music folder", app.folderMissing() && narrow ? "Not available: " + placeName(app) : placeName(app), 150);
			if (ui.button(ui.id("change"), narrow ? Rect{c.x, c.y + 62, c.w, 40} : Rect{c.right() - 130, c.y + 4, 130, 38}, "Change…", "folder", ButtonStyle::Outline))
			{
				app.chooseMusicDir();
			}
			const bool busy = app.scanner.running();
			const float by = c.bottom() - 36;
			if (ui.button(ui.id("scan"), narrow ? Rect{c.x, by - 46, c.w, 40} : Rect{c.x, by, 190, 36}, busy ? "Reading…" : "Look for changes", "refresh", ButtonStyle::Outline) && !busy)
			{
				app.scan();
			}
			if (ui.button(ui.id("scan-all"), narrow ? Rect{c.x, by, c.w, 40} : Rect{c.x + 202, by, 190, 36}, "Read all tags again", {}, ButtonStyle::Ghost) && !busy)
			{
				app.scan(true);
			}
			if (app.folderMissing() && !narrow)
			{
				g.textIn(FontWeight::Regular, 13, {c.x + 404, by, c.w - 404, 36}, "Folder not available", t.warning);
			}
		}
		{
			const Rect c = card(narrow ? 136 : 80);
			heading(c, "Volume by ReplayGain", narrow ? "Evens out songs that carry this tag" : "Evens out loud and quiet songs that carry this tag", 270);
			const std::pair<const char *, const char *> modes[] = {{"off", "Off"}, {"track", "Song"}, {"album", "Album"}};
			float bx = narrow ? c.x + 3 : c.right() - 3 * 84;
			const Rect frame{bx - 3, narrow ? c.bottom() - 42 : c.y + 3, 3 * 84 + 6, 42};
			g.fillRect(frame, t.surface2, 8);
			for (const auto &[value, name] : modes)
			{
				const Rect b{bx, frame.y + 3, 84, 36};
				const Ui::Hit h = ui.interact(ui.id(value), b);
				const bool on = s.replayGain == value;
				g.fillRect(b, on ? t.accent : t.hover.alpha(h.hovered ? 1.f : 0.f), 6);
				g.textIn(FontWeight::SemiBold, 13, b, name, on ? t.onAccent : t.textDim, 1);
				if (h.hovered)
				{
					ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
				}
				if (h.clicked && !on)
				{
					s.replayGain = value;
					s.save();
					app.applyGain();
				}
				bx += 84;
			}
		}
		{
			const Rect c = card(narrow ? 130 : 80);
			heading(c, "Text size", std::to_string(s.textScale) + " %", 270);
			const float v = float(s.textScale);
			static float pending = 0; // applied on release, the text must not move under the pointer
			const Rect line = narrow ? Rect{c.x, c.bottom() - 40, c.w, 40} : Rect{c.right() - 252, c.y + 4, 252, 40};
			float shown = pending > 0 ? pending : v;
			if (ui.slider(ui.id("text"), line, shown, 80, 140, 5))
			{
				pending = shown;
			}
			if (pending > 0 && !ui.in.down[0])
			{
				s.textScale = int(std::lround(pending));
				s.save();
				pending = 0;
				ui.redraw();
			}
		}
		{
			if (app.coverCacheBytes < 0)
			{
				app.coverCacheBytes = Covers::cacheBytes(app.cacheDir);
			}
			const Rect c = card(80);
			heading(c, "Cover cache", formatSize(app.coverCacheBytes) + (narrow ? " of pictures" : " of scaled down pictures"), 150);
			if (ui.button(ui.id("clear-covers"), {c.right() - 110, c.y + 4, 110, 38}, "Clear", {}, ButtonStyle::Outline))
			{
				app.covers.clearCache();
				app.coverCacheBytes = -1;
			}
		}
		if (!ui.touch)
		{
			const std::vector<std::pair<std::string, std::string>> keys = {{"Space", "Play or pause"}, {"← →", "Jump 5 seconds"}, {"Ctrl + ← →", "Previous, next song"}, {"Ctrl + ↑ ↓", "Volume"},
				{"M", "Mute"}, {"Ctrl + F", "Search"}, {"↑ ↓  Enter", "Choose and play a song"}, {"Delete", "Remove from playlist or queue"}, {"Alt + ←", "Back"}, {"F5", "Look for changes"}};
			const float line = std::round(g.lineHeight(13)) + 6;
			const Rect c = card(66 + line * float((keys.size() + 1) / 2));
			g.textIn(FontWeight::SemiBold, 15, {c.x, c.y, c.w, 24}, "Keys", t.text);
			for (size_t i = 0; i < keys.size(); ++i)
			{
				const float kx = c.x + float(i % 2) * c.w / 2, ky = c.y + 34 + float(i / 2) * line;
				g.textIn(FontWeight::SemiBold, 13, {kx, ky, 110, line}, keys[i].first, t.text);
				g.textIn(FontWeight::Regular, 13, {kx + 114, ky, c.w / 2 - 120, line}, keys[i].second, t.textDim);
			}
		}
		{
			const Rect c = card(80);
			heading(c, std::string(kAppName) + " " + MP_VERSION, ui.touch ? "Works offline, music files are never changed" : "Library and log: " + app.dataDir, 0);
		}
		if (!app.player->soundAvailable())
		{
			g.textIn(FontWeight::Regular, 14, {x, y, w, 24}, ui.touch ? "The sound output could not be opened." : "No sound card could be opened.", t.warning);
			y += 30;
		}
		height = y + off - r.y + 10;
		ui.endScroll();
		ui.popId();
	}
}
