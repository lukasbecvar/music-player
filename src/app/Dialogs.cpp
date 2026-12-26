#include "app/App.h"
#include "core/Util.h"
#include <algorithm>

namespace mp
{
	void App::dialogs(Ui &ui)
	{
		if (dialog.kind == Dialog::Kind::None)
		{
			return;
		}
		Gfx &g = ui.g;
		const Theme &t = ui.t;
		ui.setLayer(1);
		ui.pushId("dialog");
		g.fillRect({0, 0, ui.width, ui.height}, t.scrim);

		const bool list = dialog.kind == Dialog::Kind::AddToPlaylist;
		const float rowH = 44, w = std::min(440.f, ui.width - 40);
		const float listH = std::min(float(m_playlists.size()) * rowH, std::max(rowH, ui.height - 300));
		const float h = list ? 140 + rowH + listH : 196;
		const Rect r{(ui.width - w) / 2, std::max(20.f, (ui.height - h) * (ui.touch && !list ? 0.22f : 0.42f)), w, h};
		g.shadow(r, 12, 24, Color::rgb(0x000000, 0x90));
		g.fillRect(r, t.surface, 12);
		g.strokeRect(r, t.border, 12);
		const Rect in = r.inset(24, 22);
		auto title = [&](const std::string &s)
		{
			g.textIn(FontWeight::SemiBold, 18, {in.x, in.y, in.w, 26}, s, t.text);
		};
		const Rect ok{in.right() - 110, in.bottom() - 38, 110, 38}, cancel{ok.x - 110, ok.y, 100, 38};
		bool close = ui.in.key(SDLK_ESCAPE) && !dialog.fresh;
		if (ui.in.pressed[0] && !r.contains(ui.in.mx, ui.in.my) && !dialog.fresh)
		{
			close = true;
		}

		if (dialog.kind == Dialog::Kind::NewPlaylist || dialog.kind == Dialog::Kind::RenamePlaylist)
		{
			const bool create = dialog.kind == Dialog::Kind::NewPlaylist;
			title(create ? "New playlist" : "Rename playlist");
			const Ui::Id field = ui.id("name");
			if (dialog.fresh)
			{
				ui.focus(field);
				ui.redraw();
			}
			const bool enter = ui.textField(field, {in.x, in.y + 44, in.w, 42}, dialog.text, "Name");
			const std::string name = trim(dialog.text);
			close = ui.button(ui.id("cancel"), cancel, "Cancel", {}, ButtonStyle::Ghost) || close;
			if ((ui.button(ui.id("ok"), ok, create ? "Create" : "Rename", {}, ButtonStyle::Primary) || enter) && !name.empty())
			{
				if (create)
				{
					const std::vector<int64_t> tracks = dialog.tracks;
					const int64_t id = createPlaylist(name, tracks);
					if (id && tracks.empty())
					{
						go({View::Kind::Playlist, {}, id});
					}
					else if (id)
					{
						toast(formatCount(int64_t(tracks.size()), "song", "songs") + " added to " + name);
					}
				}
				else
				{
					renamePlaylist(dialog.playlist, name);
				}
				close = true;
			}
		}
		else if (dialog.kind == Dialog::Kind::DeletePlaylist)
		{
			const Playlist *p = playlist(dialog.playlist);
			title("Delete playlist?");
			g.textBlock(FontWeight::Regular, 14, {in.x, in.y + 42, in.w, 60}, "\"" + (p ? p->name : std::string()) + "\" will be deleted. The music files stay where they are.", t.textDim);
			close = ui.button(ui.id("cancel"), cancel, "Cancel", {}, ButtonStyle::Ghost) || close;
			if (ui.button(ui.id("ok"), ok, "Delete", {}, ButtonStyle::Danger) || (ui.in.key(SDLK_RETURN) && !dialog.fresh))
			{
				deletePlaylist(dialog.playlist);
				close = true;
			}
		}
		else
		{
			title("Add to playlist");
			g.textIn(FontWeight::Regular, 13, {in.x, in.y + 28, in.w, 20}, formatCount(int64_t(dialog.tracks.size()), "song", "songs"), t.textDim);
			auto row = [&](Ui::Id id, const Rect &rr, const char *icon, const std::string &name, const std::string &info)
			{
				const Ui::Hit hit = ui.interact(id, rr);
				if (hit.hovered)
				{
					g.fillRect(rr, t.hover, 6);
					ui.setCursor(SDL_SYSTEM_CURSOR_POINTER);
				}
				g.icon(icon, {rr.x + 12, rr.cy() - 9, 18, 18}, t.textDim);
				g.textIn(FontWeight::Regular, 14, {rr.x + 42, rr.y, rr.w - 130, rr.h}, name, t.text);
				g.textIn(FontWeight::Regular, 13, {rr.right() - 90, rr.y, 78, rr.h}, info, t.textDim, 2);
				return hit.clicked;
			};
			float y = in.y + 56;
			if (row(ui.id("new"), {in.x, y, in.w, rowH}, "plus", "New playlist…", ""))
			{
				openDialog(Dialog::Kind::NewPlaylist, 0, {}, dialog.tracks);
				ui.popId();
				ui.setLayer(0);
				ui.redraw();
				return;
			}
			y += rowH;
			const Rect view{in.x, y, in.w, listH};
			const float off = ui.beginScroll(ui.id("list"), view, float(m_playlists.size()) * rowH);
			int64_t chosen = 0;
			for (size_t i = 0; i < m_playlists.size(); ++i)
			{
				const Playlist &p = m_playlists[i];
				if (row(ui.id("playlist", uint64_t(p.id)), {view.x, view.y + float(i) * rowH - off, view.w - 10, rowH}, "playlist", p.name, std::to_string(p.tracks.size())))
				{
					chosen = p.id;
				}
			}
			ui.endScroll();
			if (chosen)
			{
				addToPlaylist(chosen, dialog.tracks);
				close = true;
			}
			close = ui.button(ui.id("cancel"), ok, "Cancel", {}, ButtonStyle::Ghost) || close;
		}
		dialog.fresh = false;
		if (close)
		{
			dialog = {};
			ui.blur();
			ui.redraw();
		}
		ui.popId();
		ui.setLayer(0);
	}
}
