#include "app/Settings.h"
#include "core/Log.h"
#include "core/Util.h"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace mp
{
	using Json = nlohmann::json;

	void Settings::load(const std::string &path)
	{
		m_path = path;
		const auto file = readFile(path);
		if (!file)
		{
			return;
		}
		const Json j = Json::parse(file->begin(), file->end(), nullptr, false);
		if (!j.is_object())
		{
			log::warn("settings", "settings.json is damaged, using the defaults");
			return;
		}
		// a value of the wrong type keeps its default
		auto text = [&](const char *key, std::string &v)
		{
			if (j.contains(key) && j[key].is_string())
			{
				v = j[key].get<std::string>();
			}
		};
		auto number = [&](const char *key, int &v, int lo, int hi)
		{
			if (j.contains(key) && j[key].is_number())
			{
				v = int(std::clamp(j[key].get<double>(), double(lo), double(hi)));
			}
		};
		auto flag = [&](const char *key, bool &v)
		{
			if (j.contains(key) && j[key].is_boolean())
			{
				v = j[key].get<bool>();
			}
		};
		text("musicDir", musicDir);
		text("replayGain", replayGain);
		if (replayGain != "off" && replayGain != "album")
		{
			replayGain = "track";
		}
		number("volume", volume, 0, 100);
		flag("muted", muted);
		number("textScale", textScale, 80, 140);
		number("windowW", windowW, 640, 16000);
		number("windowH", windowH, 420, 16000);
		flag("windowMaximized", windowMaximized);
		text("lastView", lastView);
		if (j.contains("sorting") && j["sorting"].is_object())
		{
			for (const auto &[view, s] : j["sorting"].items())
			{
				if (s.is_object() && s.contains("by") && s["by"].is_string() && s.contains("descending") && s["descending"].is_boolean())
				{
					m_sorting[view] = {Sorting::parse(s["by"].get<std::string>(), SortBy::Title), s["descending"].get<bool>()};
				}
			}
		}
	}

	bool Settings::save() const
	{
		Json sorting = Json::object();
		for (const auto &[view, s] : m_sorting)
		{
			sorting[view] = {{"by", Sorting::name(s.by)}, {"descending", s.descending}};
		}
		const Json j = {{"musicDir", musicDir}, {"replayGain", replayGain}, {"volume", volume}, {"muted", muted}, {"textScale", textScale}, {"windowW", windowW},
			{"windowH", windowH}, {"windowMaximized", windowMaximized}, {"lastView", lastView}, {"sorting", sorting}};
		const std::string text = j.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
		if (!writeFileAtomic(m_path, text.data(), text.size()))
		{
			log::error("settings", "cannot write " + m_path);
			return false;
		}
		return true;
	}

	Sorting Settings::sorting(const std::string &view, Sorting fallback) const
	{
		const auto it = m_sorting.find(view);
		return it == m_sorting.end() ? fallback : it->second;
	}

	void Settings::setSorting(const std::string &view, Sorting s)
	{
		m_sorting[view] = s;
		save();
	}
}
