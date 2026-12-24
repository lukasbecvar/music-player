#include "audio/PlayQueue.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <unordered_map>

namespace mp
{
	std::vector<PlayQueue::Item> PlayQueue::make(const std::vector<int64_t> &tracks)
	{
		std::vector<Item> out;
		out.reserve(tracks.size());
		for (const int64_t t : tracks)
		{
			out.push_back({++m_lastUid, t});
		}
		return out;
	}

	size_t PlayQueue::find(uint64_t uid) const
	{
		return size_t(std::find_if(m_items.begin(), m_items.end(), [&](const Item &i) { return i.uid == uid; }) - m_items.begin());
	}

	const PlayQueue::Item *PlayQueue::item(uint64_t uid) const
	{
		const size_t i = find(uid);
		return i < m_items.size() ? &m_items[i] : nullptr;
	}

	void PlayQueue::set(const std::vector<int64_t> &tracks, std::optional<size_t> index)
	{
		m_items = make(tracks);
		m_order.clear();
		for (const Item &i : m_items)
		{
			m_order.push_back(i.uid);
		}
		m_index = 0;
		if (m_items.empty())
		{
			return;
		}
		if (m_shuffle)
		{
			const size_t first = index ? std::min(*index, m_items.size() - 1) : size_t(m_rng() % m_items.size());
			std::swap(m_items[0], m_items[first]);
			std::shuffle(m_items.begin() + 1, m_items.end(), m_rng);
		}
		else
		{
			m_index = std::min(index.value_or(0), m_items.size() - 1);
		}
	}

	void PlayQueue::playNext(const std::vector<int64_t> &tracks)
	{
		const std::vector<Item> add = make(tracks);
		const Item *cur = current();
		auto place = cur ? std::find(m_order.begin(), m_order.end(), cur->uid) : m_order.end();
		if (place != m_order.end())
		{
			++place;
		}
		std::vector<uint64_t> uids;
		for (const Item &i : add)
		{
			uids.push_back(i.uid);
		}
		m_order.insert(place, uids.begin(), uids.end());
		m_items.insert(cur ? m_items.begin() + std::ptrdiff_t(m_index) + 1 : m_items.end(), add.begin(), add.end());
	}

	void PlayQueue::append(const std::vector<int64_t> &tracks)
	{
		for (const Item &i : make(tracks))
		{
			m_items.push_back(i);
			m_order.push_back(i.uid);
		}
	}

	void PlayQueue::remove(uint64_t uid)
	{
		const size_t i = find(uid);
		if (i >= m_items.size())
		{
			return;
		}
		m_items.erase(m_items.begin() + std::ptrdiff_t(i));
		std::erase(m_order, uid);
		if (i < m_index || (m_index >= m_items.size() && m_index > 0))
		{
			--m_index;
		}
	}

	void PlayQueue::move(uint64_t uid, size_t to)
	{
		const size_t from = find(uid);
		if (from >= m_items.size())
		{
			return;
		}
		const uint64_t playing = m_items[m_index].uid;
		to = std::min(to, m_items.size());
		const Item item = m_items[from];
		m_items.erase(m_items.begin() + std::ptrdiff_t(from));
		m_items.insert(m_items.begin() + std::ptrdiff_t(to > from ? to - 1 : to), item);
		m_index = find(playing);
		if (!m_shuffle)
		{
			m_order.clear();
			for (const Item &i : m_items)
			{
				m_order.push_back(i.uid);
			}
		}
	}

	void PlayQueue::clearUpcoming()
	{
		if (!current())
		{
			return;
		}
		for (size_t i = m_index + 1; i < m_items.size(); ++i)
		{
			std::erase(m_order, m_items[i].uid);
		}
		m_items.resize(m_index + 1);
	}

	void PlayQueue::clear()
	{
		m_items.clear();
		m_order.clear();
		m_index = 0;
	}

	std::optional<uint64_t> PlayQueue::following(bool automatic) const
	{
		const Item *cur = current();
		if (!cur)
		{
			return std::nullopt;
		}
		return automatic && m_repeat == Repeat::One ? cur->uid : after(cur->uid);
	}

	std::optional<uint64_t> PlayQueue::after(uint64_t uid) const
	{
		const size_t i = find(uid);
		if (i + 1 < m_items.size())
		{
			return m_items[i + 1].uid;
		}
		// repeat one: skipping forward by hand still goes around at the end
		return m_items.empty() || m_repeat == Repeat::Off ? std::nullopt : std::optional<uint64_t>(m_items[0].uid);
	}

	std::optional<uint64_t> PlayQueue::previous() const
	{
		if (m_items.empty())
		{
			return std::nullopt;
		}
		if (m_index > 0)
		{
			return m_items[m_index - 1].uid;
		}
		return m_repeat == Repeat::Off ? m_items[0].uid : m_items.back().uid;
	}

	void PlayQueue::select(uint64_t uid)
	{
		const size_t i = find(uid);
		if (i < m_items.size())
		{
			m_index = i;
		}
	}

	void PlayQueue::setShuffle(bool on)
	{
		if (on == m_shuffle)
		{
			return;
		}
		m_shuffle = on;
		if (m_items.empty())
		{
			return;
		}
		if (on)
		{
			std::swap(m_items[0], m_items[m_index]);
			m_index = 0;
			std::shuffle(m_items.begin() + 1, m_items.end(), m_rng);
			return;
		}
		const uint64_t playing = m_items[m_index].uid;
		std::unordered_map<uint64_t, Item> byUid;
		for (const Item &i : m_items)
		{
			byUid[i.uid] = i;
		}
		m_items.clear();
		for (const uint64_t uid : m_order)
		{
			m_items.push_back(byUid[uid]);
		}
		m_index = find(playing);
	}

	std::string PlayQueue::save() const
	{
		nlohmann::json tracks = nlohmann::json::array(), order = nlohmann::json::array();
		std::unordered_map<uint64_t, size_t> place;
		for (size_t i = 0; i < m_items.size(); ++i)
		{
			tracks.push_back(m_items[i].track);
			place[m_items[i].uid] = i;
		}
		for (const uint64_t uid : m_order)
		{
			order.push_back(place[uid]);
		}
		static const char *repeat[] = {"off", "all", "one"};
		return nlohmann::json{{"tracks", tracks}, {"order", order}, {"index", m_index}, {"shuffle", m_shuffle}, {"repeat", repeat[int(m_repeat)]}}.dump();
	}

	bool PlayQueue::load(const std::string &text)
	{
		const auto j = nlohmann::json::parse(text, nullptr, false);
		if (!j.is_object())
		{
			return false;
		}
		try
		{
			const auto tracks = j.at("tracks").get<std::vector<int64_t>>();
			const auto order = j.at("order").get<std::vector<size_t>>();
			std::vector<bool> used(tracks.size(), false);
			for (const size_t i : order)
			{
				if (i >= tracks.size() || used[i])
				{
					return false;
				}
				used[i] = true;
			}
			if (order.size() != tracks.size())
			{
				return false;
			}
			m_items = make(tracks);
			m_order.clear();
			for (const size_t i : order)
			{
				m_order.push_back(m_items[i].uid);
			}
			m_index = m_items.empty() ? 0 : std::min(j.at("index").get<size_t>(), m_items.size() - 1);
			m_shuffle = j.at("shuffle").get<bool>();
			const std::string r = j.at("repeat").get<std::string>();
			m_repeat = r == "all" ? Repeat::All : r == "one" ? Repeat::One : Repeat::Off;
			return true;
		}
		catch (const nlohmann::json::exception &)
		{
			return false;
		}
	}
}
