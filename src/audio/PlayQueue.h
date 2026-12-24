#pragma once

#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace mp
{
	enum class Repeat
	{
		Off,
		All,
		One
	};

	// order of play, numbers only so the rules are easy to test
	class PlayQueue
	{
		public:
			struct Item
			{
				uint64_t uid = 0; // one place in the queue, the same song can be there twice
				int64_t track = 0;
			};
			explicit PlayQueue(uint64_t seed = std::random_device{}()): m_rng(seed) {}

			// starts at tracks[index]; without an index at the first song, or a random one when shuffling
			void set(const std::vector<int64_t> &tracks, std::optional<size_t> index);
			void playNext(const std::vector<int64_t> &tracks); // right behind the current song
			void append(const std::vector<int64_t> &tracks);
			void remove(uint64_t uid);
			void move(uint64_t uid, size_t to); // to: position in items() before the move
			void clearUpcoming(); // keeps the current song
			void clear();

			const std::vector<Item> &items() const { return m_items; }
			const Item *current() const { return m_index < m_items.size() ? &m_items[m_index] : nullptr; }
			size_t index() const { return m_index; }
			const Item *item(uint64_t uid) const;

			std::optional<uint64_t> following(bool automatic) const; // automatic: the song ended, repeat one applies
			std::optional<uint64_t> after(uint64_t uid) const; // the song behind that one, skips a broken next song
			std::optional<uint64_t> previous() const;
			void select(uint64_t uid);

			bool shuffle() const { return m_shuffle; }
			void setShuffle(bool on); // the current song keeps playing
			Repeat repeat() const { return m_repeat; }
			void setRepeat(Repeat r) { m_repeat = r; }

			std::string save() const; // JSON
			[[nodiscard]] bool load(const std::string &json);

		private:
			std::vector<Item> make(const std::vector<int64_t> &tracks);
			size_t find(uint64_t uid) const;
			std::vector<Item> m_items;
			std::vector<uint64_t> m_order; // uids as they were before shuffling
			size_t m_index = 0;
			uint64_t m_lastUid = 0;
			bool m_shuffle = false;
			Repeat m_repeat = Repeat::Off;
			std::mt19937_64 m_rng;
	};
}
