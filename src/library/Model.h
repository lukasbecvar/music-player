#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mp
{
	// what a file says about itself, empty or 0 when the tag is missing
	struct Tags
	{
		std::string title, artist, album, albumArtist;
		int track = 0, disc = 0;
		int date = 0; // of release as 20170414, 20170400 without the day, 20170000 without the month
		int64_t durationMs = 0;
		std::string coverHash; // embedded picture, empty when there is none
		std::optional<float> trackGain, albumGain; // ReplayGain in dB
		float trackPeak = 0, albumPeak = 0; // 1 = full scale, 0 = unknown
	};

	// one row of the database plus the names shown for it
	struct Track
	{
		int64_t id = 0;
		std::string path; // relative to the music folder, always with '/'
		int64_t size = 0, mtime = 0, added = 0;
		bool missing = false;
		Tags tags;
		std::string cover; // "e:<hash>" embedded, "f:<path>" picture in the folder, empty for none

		// filled by Library
		std::string title, artist, album, albumArtist;
		std::vector<std::string> artists;
		std::string titleKey, artistKey, albumKey, fileKey, search;
		std::string albumId;
	};

	struct Album
	{
		std::string id, title, artist;
		std::string titleKey, artistKey, search;
		int date = 0; // as in Tags
		int64_t durationMs = 0, added = 0;
		int64_t coverTrack = 0; // track whose picture stands for the album, 0 = none
		int discs = 1;
		std::vector<int64_t> tracks; // by disc and number
	};

	struct Artist
	{
		std::string id, name, key, search;
		std::vector<std::string> albums; // own albums, newest first
		std::vector<int64_t> tracks; // everything the artist plays on
		int64_t coverTrack = 0;
	};

	struct Playlist
	{
		int64_t id = 0;
		std::string name;
		std::vector<int64_t> tracks;
	};
}
