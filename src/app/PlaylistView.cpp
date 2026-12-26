#include "app/Screens.h"
#include "core/Util.h"
#include <algorithm>

namespace mp::screens
{
	void playlist(App &app, Ui &ui, const Rect &r)
	{
		const Playlist *p = app.playlist(app.view().playlist);
		if (!p)
		{
			emptyState(ui, r, "playlist", "This playlist is gone", "");
			return;
		}
		std::vector<Row> rows; // key = place in the playlist
		const std::vector<int64_t> found = app.library.filter(p->tracks, app.search);
		int64_t length = 0;
		int missing = 0;
		for (size_t i = 0, k = 0; i < p->tracks.size(); ++i)
		{
			const Track *t = app.library.track(p->tracks[i]);
			length += t && !t->missing ? t->tags.durationMs : 0;
			missing += t && t->missing;
			// filter() keeps the order, so both lists run side by side
			if (k < found.size() && found[k] == p->tracks[i])
			{
				rows.push_back({p->tracks[i], uint64_t(i)});
				++k;
			}
		}
		const float pad = ui.pad();
		SongTable t;
		t.key = app.view().key();
		t.rows = &rows;
		t.headerH = 152;
		t.header = [&](const Rect &h)
		{
			std::string info = formatCount(int64_t(p->tracks.size()), "song", "songs");
			if (!p->tracks.empty())
			{
				info += " · " + formatLength(length) + (missing ? " · " + std::to_string(missing) + " missing" : "");
			}
			const Rect in{h.x + pad, h.y, h.w - 2 * pad, h.h};
			listHeader(app, ui, in, p->name, info, p->tracks);
			if (roundButton(ui, ui.id("more-playlist"), in.x + (p->tracks.empty() ? 20.f : 126.f), in.y + 112, 20, "more", "More", false))
			{
				app.playlistMenu(ui, p->id);
			}
		};
		if (app.search.empty())
		{
			t.reorder = [&](const std::vector<uint64_t> &keys, size_t to)
			{
				std::vector<int64_t> order;
				for (size_t i = 0; i <= p->tracks.size(); ++i)
				{
					if (i == to)
					{
						for (const uint64_t k : keys)
						{
							order.push_back(p->tracks[size_t(k)]);
						}
					}
					if (i < p->tracks.size() && std::find(keys.begin(), keys.end(), uint64_t(i)) == keys.end())
					{
						order.push_back(p->tracks[i]);
					}
				}
				app.selected.clear();
				app.setPlaylistTracks(p->id, std::move(order));
			};
		}
		t.empty = p->tracks.empty() ? ui.touch ? "Hold a song or an album to add it here." : "Right-click songs or albums to add them, or drag them onto the playlist." : "Nothing found for \"" + app.search + "\"";
		songTable(app, ui, r, t);
	}
}
