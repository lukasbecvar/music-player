#pragma once

#include "core/Tasks.h"
#include "core/Util.h"
#include "library/Model.h"
#include <SDL3/SDL_render.h>
#include <atomic>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>

namespace mp
{
	struct Picture
	{
		int w = 0, h = 0;
		Bytes rgba;
	};

	Picture decodePicture(const Bytes &file); // JPEG or PNG
	Picture shrinkToSquare(const Picture &p, int size); // middle part, never enlarged

	// album pictures scaled down once, kept as small files and as textures while on screen
	class Covers
	{
		public:
			Covers(SDL_Renderer *renderer, std::string cacheDir);
			~Covers();
			Covers(const Covers &) = delete;
			Covers &operator=(const Covers &) = delete;
			void setRoot(const std::string &root); // music folder

			// texture for a song at this many pixels, nothing while it loads or when there is no picture
			SDL_Texture *get(const Track *t, int px);
			void frame(); // once per frame, frees textures that were not used lately
			std::string file(const Track &t); // cached JPEG for the media controls, empty until it exists
			void prepare(const Track &t); // makes sure file() exists soon
			std::function<void()> onLoaded;

			void setSuspended(bool on) { m_suspended = on; } // no window to make textures for
			void dropTextures();

			static int64_t cacheBytes(const std::string &dir);
			void clearCache();

		private:
			struct Entry
			{
				SDL_Texture *texture = nullptr;
				bool loading = false, failed = false;
				uint64_t used = 0;
				size_t bytes = 0;
			};
			struct Job
			{
				std::string key, cover, source;
				int size;
			};
			static std::string keyOf(const std::string &cover, int size);
			std::string pathOf(const std::string &cover, int size) const;
			void load(const Job &job);
			Picture produce(const Job &job);
			SDL_Renderer *m_renderer;
			std::string m_dir, m_root;
			std::unordered_map<std::string, Entry> m_entries;
			size_t m_bytes = 0;
			uint64_t m_frame = 0;
			bool m_suspended = false;
			std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
			std::mutex m_wantedMutex;
			std::unordered_map<std::string, uint64_t> m_wanted; // jobs that scrolled away are skipped
			std::atomic<uint64_t> m_frameSeen{0};
			ThreadPool m_pool; // last: stops before the rest goes away
	};
}
