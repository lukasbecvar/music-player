#pragma once

#include <functional>
#include <string>
#include <vector>

// what only the Java side can do (packaging/android/MainActivity.java); call on the main thread, answers come there too
namespace mp::android
{
	enum class Pick
	{
		Folder,
		OpenPlaylists,
		SavePlaylist
	};
	using Picked = std::function<void(const std::vector<std::string> &, bool failed)>; // a path for a folder, content:// addresses for files
	void pick(Pick kind, const std::string &name, Picked done);
	std::string displayName(const std::string &uri);

	bool musicAccess();
	void askMusicAccess(std::function<void(bool)> done);
	void openSettings(); // system settings of this app

	std::string storage(); // /storage/emulated/0
	void toBackground();
	void haptic();
}
