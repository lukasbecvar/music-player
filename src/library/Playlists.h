#pragma once

#include "library/Library.h"
#include <string>
#include <vector>

namespace mp
{
	// M3U8 text, relative paths for songs below the folder of the playlist file, absolute for others
	std::string writeM3u(const Library &library, const std::vector<int64_t> &tracks, const std::string &musicRoot, const std::string &m3uPath);

	struct M3uImport
	{
		std::vector<int64_t> tracks;
		int notFound = 0;
	};
	M3uImport readM3u(const Library &library, std::string_view text, const std::string &musicRoot, const std::string &m3uPath);
}
