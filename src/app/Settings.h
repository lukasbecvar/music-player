#pragma once

#include "library/Library.h"
#include <map>
#include <string>

namespace mp
{
	struct Settings
	{
			std::string musicDir;
			std::string replayGain = "track"; // off | track | album
			int volume = 80; // percent
			bool muted = false;
			int textScale = 100; // percent, 80 … 140
			int windowW = 1280, windowH = 800;
			bool windowMaximized = false;
			std::string lastView = "songs"; // songs | albums | artists | queue | playlist:<id>
			void load(const std::string &path);
			bool save() const;

			Sorting sorting(const std::string &view, Sorting fallback) const; // every view keeps its own
			void setSorting(const std::string &view, Sorting s);

		private:
			std::string m_path;
			std::map<std::string, Sorting> m_sorting;
	};
}
