#include "app/Screens.h"
#include "core/Util.h"
#include <algorithm>
#include <cmath>

namespace mp::screens
{
	Slide slide(Ui &ui, Ui::Id id, const Rect &r, float value, bool enabled)
	{
		Slide s;
		const Ui::Hit h = enabled ? ui.interact(id, r.inset(ui.touch ? -10.f : 0.f, 0)) : Ui::Hit{};
		const float at = std::clamp((ui.in.mx - r.x) / r.w, 0.f, 1.f);
		s.held = h.held && ui.in.down[0];
		s.released = ui.activeId() == id && ui.in.released[0];
		s.value = s.held || s.released ? at : value;
		if (h.hovered)
		{
			ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
		}
		const bool hot = h.hovered || s.held;
		const Rect line{r.x, r.cy() - 2, r.w, 4};
		ui.g.fillRect(line, ui.t.surface2, 2);
		ui.g.fillRect({line.x, line.y, line.w * std::clamp(s.value, 0.f, 1.f), line.h}, enabled ? hot ? ui.t.accent : ui.t.text.alpha(0.85f) : ui.t.surface2, 2);
		if (hot || (ui.touch && enabled))
		{
			const float k = s.held && ui.touch ? 9.f : 6.f;
			ui.g.fillRect({line.x + line.w * s.value - k, r.cy() - k, 2 * k, 2 * k}, ui.t.text, k);
		}
		return s;
	}

	void playerBar(App &app, Ui &ui, const Rect &r)
	{
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		Player &p = *app.player;
		ui.pushId("player");
		g.fillRect(r, t.sidebar);
		g.fillRect({r.x, r.y, r.w, 1}, t.border);
		const Track *track = p.current();
		const float middleW = std::clamp(r.w * 0.42f, 320.f, 620.f), sideW = (r.w - middleW) / 2 - 16;

		// what is playing
		if (track)
		{
			const Rect art{r.x + 14, r.cy() - 28, 56, 56};
			cover(app, ui, art, track, t.sidebar, 6);
			const Ui::Hit artHit = ui.interact(ui.id("art"), art);
			const float x = art.right() + 14, w = sideW - (x - r.x);
			const float titleW = std::min(w, g.textWidth(FontWeight::SemiBold, 14, track->title));
			const Rect title{x, r.cy() - g.lineHeight(14) - 1, titleW, g.lineHeight(14)};
			const Ui::Hit titleHit = ui.interact(ui.id("title"), title);
			g.textIn(FontWeight::SemiBold, 14, {x, title.y, w, title.h}, track->title, t.text);
			if (artHit.hovered || titleHit.hovered)
			{
				ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
				ui.tooltip(track->album);
			}
			if (titleHit.hovered)
			{
				g.fillRect({x, title.bottom() - 1, titleW, 1}, t.text);
			}
			if ((artHit.clicked || titleHit.clicked) && app.library.album(track->albumId))
			{
				app.go({View::Kind::Album, track->albumId});
			}
			// every artist is a link of its own
			float ax = x;
			for (size_t i = 0; i < track->artists.size() && ax < x + w - 12; ++i)
			{
				const std::string &name = track->artists[i];
				const std::string shown = name + (i + 1 < track->artists.size() ? "," : "");
				const float tw = std::min(g.textWidth(FontWeight::Regular, 13, shown), x + w - ax);
				const Rect link{ax, r.cy() + 2, tw, g.lineHeight(13)};
				const Ui::Hit h = ui.interact(ui.id("artist", i), link);
				g.textIn(FontWeight::Regular, 13, link, shown, h.hovered ? t.text : t.textDim);
				if (h.hovered)
				{
					ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
				}
				const std::string id = Library::artistId(name);
				if (h.clicked && app.library.artist(id))
				{
					app.go({View::Kind::Artist, id});
					break;
				}
				ax += tw + 4;
			}
		}
		else
		{
			g.textIn(FontWeight::Regular, 14, {r.x + 24, r.y, sideW - 24, r.h}, "Nothing is playing", t.textDim);
		}

		// buttons
		const float cx = r.cx(), by = r.y + 30;
		const bool any = p.queue().current() != nullptr;
		const PlayQueue &q = p.queue();
		if (ui.iconButton(ui.id("shuffle"), {cx - 118, by - 17, 34, 34}, "shuffle", q.shuffle() ? "Shuffle is on" : "Shuffle", q.shuffle() ? t.accent : t.textDim))
		{
			p.setShuffle(!q.shuffle());
		}
		if (ui.iconButton(ui.id("previous"), {cx - 74, by - 17, 34, 34}, "previous", "Previous", any ? t.text : t.textDim.alpha(0.5f)))
		{
			p.previous();
		}
		if (roundButton(ui, ui.id("play"), cx, by, 20, p.playing() ? "pause" : "play", p.playing() ? "Pause" : "Play"))
		{
			any ? p.toggle() : app.playAll(app.library.songs(), false);
		}
		if (ui.iconButton(ui.id("next"), {cx + 40, by - 17, 34, 34}, "next", "Next", any ? t.text : t.textDim.alpha(0.5f)))
		{
			p.next();
		}
		const Repeat rep = q.repeat();
		static const char *repeatTips[] = {"Repeat", "Repeating the queue", "Repeating this song"};
		if (ui.iconButton(ui.id("repeat"), {cx + 84, by - 17, 34, 34}, rep == Repeat::One ? "repeat-one" : "repeat", repeatTips[int(rep)], rep == Repeat::Off ? t.textDim : t.accent))
		{
			p.setRepeat(Repeat((int(rep) + 1) % 3));
		}

		// time
		const float ty = r.y + 64;
		const double duration = p.duration(), position = p.position();
		const Rect line{cx - middleW / 2 + 52, ty - 8, middleW - 104, 16};
		const Slide seek = slide(ui, ui.id("seek"), line, duration > 0 ? float(position / duration) : 0.f, any && duration > 0);
		if (seek.released)
		{
			p.seek(double(seek.value) * duration);
		}
		const double shown = seek.held ? double(seek.value) * duration : position;
		g.textIn(FontWeight::Regular, 12, {line.x - 58, ty - 10, 48, 20}, any ? formatTime(int64_t(shown * 1000)) : "0:00", t.textDim, 2);
		g.textIn(FontWeight::Regular, 12, {line.right() + 10, ty - 10, 48, 20}, any ? formatTime(int64_t(duration * 1000)) : "0:00", t.textDim);
		if (p.playing())
		{
			// often enough for the line to move smoothly, seldom when nobody is looking
			const bool focused = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
			ui.redrawIn(focused ? 0.25 : 1.0);
		}

		// volume and queue
		const bool queueOpen = app.view().kind == View::Kind::Queue;
		if (ui.touch) // the volume is on the side of the device
		{
			if (ui.iconButton(ui.id("queue"), {r.right() - 64, r.cy() - 22, 44, 44}, "queue", {}, queueOpen ? t.accent : t.textDim))
			{
				queueOpen && app.canBack() ? app.back() : app.go({View::Kind::Queue});
			}
			ui.popId();
			return;
		}
		const float vx = r.right() - 20 - 110;
		const Rect volume{vx, r.cy() - 10, 110, 20};
		const float v = app.settings.muted ? 0.f : float(app.settings.volume) / 100;
		if (ui.iconButton(ui.id("mute"), {vx - 42, r.cy() - 17, 34, 34}, v <= 0 ? "volume-x" : "volume", app.settings.muted ? "Unmute" : "Mute", t.textDim))
		{
			app.toggleMute();
		}
		const Slide vol = slide(ui, ui.id("volume"), volume, v, true);
		if (vol.held)
		{
			app.settings.muted = false;
			app.setVolume(vol.value);
		}
		if (ui.hovering({vx - 42, r.y, r.right() - vx + 42, r.h}) && ui.in.wheelY != 0)
		{
			app.settings.muted = false;
			app.setVolume(v + (ui.in.wheelY > 0 ? 0.05f : -0.05f));
			ui.redraw();
		}
		if (ui.iconButton(ui.id("queue"), {vx - 82, r.cy() - 17, 34, 34}, "queue", "Queue", queueOpen ? t.accent : t.textDim))
		{
			queueOpen && app.canBack() ? app.back() : app.go({View::Kind::Queue});
		}
		ui.popId();
	}
}
