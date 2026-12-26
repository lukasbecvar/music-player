#include "app/Screens.h"
#include "core/Util.h"

namespace mp::screens
{
	void queue(App &app, Ui &ui, const Rect &r)
	{
		const PlayQueue &q = app.player->queue();
		if (!q.current())
		{
			emptyState(ui, r, "queue", "The queue is empty", "Play a song or an album and everything around it lines up here.");
			return;
		}
		// the current song and what follows it
		std::vector<Row> rows;
		int64_t length = 0;
		for (size_t i = q.index(); i < q.items().size(); ++i)
		{
			const Track *t = app.library.track(q.items()[i].track);
			rows.push_back({q.items()[i].track, q.items()[i].uid});
			length += t && i > q.index() ? t->tags.durationMs : 0;
		}
		const float pad = ui.pad();
		SongTable t;
		t.key = "queue";
		t.rows = &rows;
		t.sections.emplace_back(0, "Now playing");
		if (rows.size() > 1)
		{
			t.sections.emplace_back(1, q.shuffle() ? "Next up, shuffled" : "Next up");
		}
		t.headerH = 92;
		t.header = [&](const Rect &h)
		{
			const Rect in{h.x + pad, h.y, h.w - 2 * pad, h.h};
			listHeader(app, ui, in, "Queue", rows.size() > 1 ? formatCount(int64_t(rows.size()) - 1, "song", "songs") + " to come · " + formatLength(length) : "Nothing follows", {});
			if (rows.size() > 1 && ui.button(ui.id("clear"), ui.phone ? Rect{in.right() - 100, in.y + 12, 100, 40} : Rect{in.right() - 130, in.y + 26, 130, 36}, "Clear", "trash", ButtonStyle::Ghost))
			{
				app.player->clearUpcoming();
			}
		};
		t.reorder = [&](const std::vector<uint64_t> &keys, size_t to)
		{
			// one after the other behind the row they were dropped at
			size_t place = q.index() + to;
			for (const uint64_t uid : keys)
			{
				size_t from = 0;
				while (from < q.items().size() && q.items()[from].uid != uid)
				{
					++from;
				}
				app.player->moveItem(uid, place);
				if (from >= place)
				{
					++place;
				}
			}
		};
		songTable(app, ui, r, t);
	}
}
