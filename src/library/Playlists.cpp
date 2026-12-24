#include "library/Playlists.h"
#include "core/Util.h"
#include "library/Text.h"
#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace mp
{
	namespace
	{
		bool absolute(const std::string &p)
		{
			return startsWith(p, "/") || startsWith(p, "\\") || (p.size() > 2 && std::isalpha(static_cast<unsigned char>(p[0])) && p[1] == ':');
		}

		// one spelling for comparing: '/' and no "." or ".."
		std::string normal(const std::string &p)
		{
			std::vector<std::string> out;
			const std::string s = replaceAll(p, "\\", "/");
			for (const std::string &part : split(s, '/'))
			{
				if (part == ".." && !out.empty())
				{
					out.pop_back();
				}
				else if (part != "." && part != "..")
				{
					out.push_back(part);
				}
			}
			return (startsWith(s, "/") ? "/" : "") + join(out, "/");
		}

		// path below dir, empty when it is somewhere else
		std::string below(const std::string &path, const std::string &dir)
		{
			const std::string prefix = dir == "/" ? dir : dir + "/";
			return startsWith(path, prefix) ? path.substr(prefix.size()) : std::string();
		}
	}

	std::string writeM3u(const Library &library, const std::vector<int64_t> &tracks, const std::string &musicRoot, const std::string &m3uPath)
	{
		const std::string dir = normal(parentDir(m3uPath)), root = normal(musicRoot);
		std::string out = "#EXTM3U\n";
		for (const int64_t id : tracks)
		{
			const Track *t = library.track(id);
			if (!t)
			{
				continue;
			}
			const std::string full = joinPath(root, t->path), relative = below(full, dir);
			out += "#EXTINF:" + std::to_string((t->tags.durationMs + 500) / 1000) + "," + t->artist + " - " + t->title + "\n";
			out += (relative.empty() ? full : relative) + "\n";
		}
		return out;
	}

	M3uImport readM3u(const Library &library, std::string_view raw, const std::string &musicRoot, const std::string &m3uPath)
	{
		M3uImport result;
		if (startsWith(raw, "\xEF\xBB\xBF"))
		{
			raw.remove_prefix(3);
		}
		const std::string text = validUtf8(raw) ? std::string(raw) : cp1250ToUtf8(raw);
		const std::string dir = normal(parentDir(m3uPath)), root = normal(musicRoot);

		// lists from another computer: the end of the path is enough when it names one song only
		std::unordered_map<std::string, std::vector<int64_t>> byName;
		for (const int64_t id : library.songs())
		{
			byName[foldText(fileName(library.track(id)->path))].push_back(id);
		}
		auto guess = [&](const std::string &path) -> const Track *
		{
			const auto it = byName.find(foldText(fileName(path)));
			if (it == byName.end())
			{
				return nullptr;
			}
			const Track *best = nullptr;
			size_t bestLen = 0;
			bool tie = false;
			const std::string wanted = foldText(path);
			for (const int64_t id : it->second)
			{
				const Track *t = library.track(id);
				const std::string have = foldText(t->path);
				size_t n = 0;
				while (n < have.size() && n < wanted.size() && have[have.size() - 1 - n] == wanted[wanted.size() - 1 - n])
				{
					++n;
				}
				tie = best && n == bestLen;
				if (!best || n > bestLen)
				{
					best = t;
					bestLen = n;
				}
			}
			return tie ? nullptr : best;
		};

		for (std::string line : split(text, '\n'))
		{
			line = trim(line);
			if (line.empty() || line[0] == '#')
			{
				continue;
			}
			if (startsWith(line, "file://"))
			{
				line = percentDecode(line.substr(7));
			}
			const std::string full = normal(absolute(line) ? line : joinPath(dir, line));
			const std::string relative = below(full, root);
			const Track *t = relative.empty() ? nullptr : library.trackByPath(relative);
			if (!t)
			{
				t = library.trackByPath(normal(line)); // relative to the music folder
			}
			if (!t)
			{
				t = guess(full);
			}
			if (t)
			{
				result.tracks.push_back(t->id);
			}
			else
			{
				++result.notFound;
			}
		}
		return result;
	}
}
