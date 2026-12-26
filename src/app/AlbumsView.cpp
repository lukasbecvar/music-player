#include "app/Screens.h"
#include "core/Util.h"

namespace mp::screens
{
	void albums(App &app, Ui &ui, const Rect &r)
	{
		if (app.library.empty())
		{
			songs(app, ui, r); // the reason why there is nothing
			return;
		}
		const Sorting s = app.settings.sorting("albums", {SortBy::Artist, false});
		static std::vector<const Album *> list; // rebuilt only when something changed
		static std::string built;
		const std::string key = std::to_string(app.library.revision()) + "|" + Sorting::name(s.by) + (s.descending ? "-" : "+") + "|" + app.search;
		if (key != built)
		{
			built = key;
			list = app.library.findAlbums(app.search, s);
		}
		const float headerH = 92, pad = ui.pad();
		ui.pushId("albums");
		const float off = ui.beginScroll(ui.id("grid"), r, headerH + albumGridHeight(ui, r.w, list.size()) + 16);
		const Rect in{r.x + pad, r.y - off, r.w - 2 * pad, headerH};
		listHeader(app, ui, in, "Albums", formatCount(int64_t(list.size()), "album", "albums"), {});
		sortButton(app, ui, {in.x, in.y + 26, in.w, 36}, "albums", {SortBy::Artist, false}, {{SortBy::Title, "Title"}, {SortBy::Artist, "Artist"}, {SortBy::Released, "Release date"}, {SortBy::Added, "Date added"}, {SortBy::Length, "Length"}});
		if (list.empty())
		{
			ui.g.textIn(FontWeight::Regular, 14, {in.x, in.bottom() + 10, in.w, 24}, "Nothing found for \"" + app.search + "\"", ui.t.textDim);
		}
		albumGrid(app, ui, r, r.y - off + headerH + 8, list);
		ui.endScroll();
		ui.popId();
	}
}
