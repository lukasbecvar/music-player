#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mp
{
	// what the desktop shows about the player
	struct MediaState
	{
		uint64_t song = 0; // changes with every song, 0 = nothing loaded
		std::string title, album, albumArtist;
		std::vector<std::string> artists;
		std::string coverFile; // local path
		int trackNumber = 0;
		double duration = 0, position = 0, volume = 1;
		bool playing = false, shuffle = false;
		bool canNext = false, canPrevious = false;
		int repeat = 0; // off, all, one
	};

	// media keys and the player widget of the desktop, MPRIS over D-Bus on Linux, a media session on Android, nothing elsewhere
	class MediaControls
	{
		public:
			struct Actions // called on the main thread
			{
				std::function<void()> play, pause, toggle, next, previous, stop, raise, quit;
				std::function<void(double)> seekTo, seekBy, volume;
				std::function<void(bool)> shuffle;
				std::function<void(int)> repeat;
			};
			explicit MediaControls(Actions actions);
			~MediaControls();
			MediaControls(const MediaControls &) = delete;
			MediaControls &operator=(const MediaControls &) = delete;
			void update(const MediaState &s);
			void seeked(double position);

			static bool raiseRunning(); // another instance is running and was brought to the front

		private:
			struct Impl;
			std::unique_ptr<Impl> m_impl;
	};
}
