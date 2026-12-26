#include "covers/Covers.h"
#include "core/Log.h"
#include "library/TagReader.h"
#include <stb_image.h>
#include <stb_image_write.h>
#include <algorithm>
#include <filesystem>

namespace mp
{
	namespace
	{
		constexpr int kSizes[] = {96, 320, 640};
		constexpr size_t kTextureBudget = 96u * 1024 * 1024;
		constexpr int kMaxSide = 12000;

		int sizeFor(int px)
		{
			for (const int s : kSizes)
			{
				if (px <= s)
				{
					return s;
				}
			}
			return kSizes[2];
		}

		void append(void *ctx, void *data, int size)
		{
			auto *out = static_cast<Bytes *>(ctx);
			const auto *p = static_cast<const uint8_t *>(data);
			out->insert(out->end(), p, p + size);
		}
	}

	Picture decodePicture(const Bytes &file)
	{
		Picture p;
		int channels = 0;
		if (file.empty() || !stbi_info_from_memory(file.data(), int(file.size()), &p.w, &p.h, &channels) || p.w > kMaxSide || p.h > kMaxSide)
		{
			return {};
		}
		uint8_t *data = stbi_load_from_memory(file.data(), int(file.size()), &p.w, &p.h, &channels, 4);
		if (!data)
		{
			return {};
		}
		p.rgba.assign(data, data + size_t(p.w) * size_t(p.h) * 4);
		stbi_image_free(data);
		return p;
	}

	Picture shrinkToSquare(const Picture &p, int size)
	{
		const int side = std::min(p.w, p.h);
		if (side <= 0)
		{
			return {};
		}
		size = std::min(size, side);
		const int x0 = (p.w - side) / 2, y0 = (p.h - side) / 2;
		Picture out;
		out.w = out.h = size;
		out.rgba.resize(size_t(size) * size_t(size) * 4);
		// every target pixel is the average of the source area it covers
		const double step = double(side) / size;
		for (int y = 0; y < size; ++y)
		{
			const double top = y * step, bottom = top + step;
			for (int x = 0; x < size; ++x)
			{
				const double left = x * step, right = left + step;
				double sum[4] = {}, weight = 0;
				for (int sy = int(top); sy < std::min(side, int(bottom) + 1); ++sy)
				{
					const double wy = std::min<double>(bottom, sy + 1) - std::max<double>(top, sy);
					for (int sx = int(left); sx < std::min(side, int(right) + 1); ++sx)
					{
						const double w = wy * (std::min<double>(right, sx + 1) - std::max<double>(left, sx));
						if (w <= 0)
						{
							continue;
						}
						const uint8_t *s = &p.rgba[(size_t(y0 + sy) * size_t(p.w) + size_t(x0 + sx)) * 4];
						for (int c = 0; c < 4; ++c)
						{
							sum[c] += s[c] * w;
						}
						weight += w;
					}
				}
				for (int c = 0; c < 4; ++c)
				{
					out.rgba[(size_t(y) * size_t(size) + size_t(x)) * 4 + size_t(c)] = uint8_t(weight > 0 ? sum[c] / weight + 0.5 : 0);
				}
			}
		}
		return out;
	}

	Covers::Covers(SDL_Renderer *renderer, std::string cacheDir): m_renderer(renderer), m_dir(std::move(cacheDir)), m_pool(2, true, true)
	{
		makeDirs(m_dir);
	}

	Covers::~Covers()
	{
		m_alive.reset();
		dropTextures();
	}

	void Covers::dropTextures()
	{
		std::erase_if(m_entries, [](const auto &e)
		{
			if (e.second.texture)
			{
				SDL_DestroyTexture(e.second.texture);
			}
			return e.second.texture != nullptr;
		});
		m_bytes = 0;
	}

	void Covers::setRoot(const std::string &root)
	{
		m_root = root;
		std::erase_if(m_entries, [](const auto &e) { return e.second.failed; }); // the disk may be back
	}

	std::string Covers::keyOf(const std::string &cover, int size)
	{
		return cover + "@" + std::to_string(size);
	}

	std::string Covers::pathOf(const std::string &cover, int size) const
	{
		const std::string name = startsWith(cover, "e:") ? cover.substr(2) : "f" + hashHex(cover.data(), cover.size());
		return joinPath(m_dir, name + "-" + std::to_string(size) + ".jpg");
	}

	SDL_Texture *Covers::get(const Track *t, int px)
	{
		if (!t || t->cover.empty())
		{
			return nullptr;
		}
		const int size = sizeFor(px);
		const std::string key = keyOf(t->cover, size);
		Entry &e = m_entries[key];
		e.used = m_frame;
		if (e.loading)
		{
			const std::lock_guard l(m_wantedMutex);
			m_wanted[key] = m_frame;
		}
		if (e.texture || e.failed || e.loading)
		{
			return e.texture;
		}
		e.loading = true;
		{
			const std::lock_guard l(m_wantedMutex);
			m_wanted[key] = m_frame;
		}
		const Job job{key, t->cover, joinPath(m_root, startsWith(t->cover, "f:") ? t->cover.substr(2) : t->path), size};
		m_pool.submit([this, job] { load(job); });
		return nullptr;
	}

	void Covers::load(const Job &job)
	{
		{
			const std::lock_guard l(m_wantedMutex);
			const auto it = m_wanted.find(job.key);
			const bool stale = it == m_wanted.end() || it->second + 30 < m_frameSeen;
			if (it != m_wanted.end())
			{
				m_wanted.erase(it);
			}
			if (stale)
			{
				MainQueue::post([this, alive = std::weak_ptr<bool>(m_alive), key = job.key]
				{
					if (alive.lock())
					{
						m_entries.erase(key); // asked for again when it comes back into view
					}
				});
				return;
			}
		}
		auto picture = std::make_shared<Picture>(produce(job));
		MainQueue::post([this, alive = std::weak_ptr<bool>(m_alive), key = job.key, picture]
		{
			if (!alive.lock())
			{
				return;
			}
			if (m_suspended)
			{
				m_entries.erase(key); // asked for again with the next frame
				return;
			}
			Entry &e = m_entries[key];
			e.loading = false;
			e.used = m_frame;
			if (picture->rgba.empty())
			{
				e.failed = true;
				return;
			}
			e.texture = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, picture->w, picture->h);
			if (!e.texture)
			{
				e.failed = true;
				return;
			}
			SDL_UpdateTexture(e.texture, nullptr, picture->rgba.data(), picture->w * 4);
			SDL_SetTextureBlendMode(e.texture, SDL_BLENDMODE_BLEND);
			SDL_SetTextureScaleMode(e.texture, SDL_SCALEMODE_LINEAR);
			e.bytes = picture->rgba.size();
			m_bytes += e.bytes;
			if (onLoaded)
			{
				onLoaded();
			}
		});
	}

	Picture Covers::produce(const Job &job)
	{
		const std::string path = pathOf(job.cover, job.size);
		if (const auto cached = readFile(path))
		{
			Picture p = decodePicture(*cached);
			if (!p.rgba.empty())
			{
				return p;
			}
		}
		Bytes original;
		if (startsWith(job.cover, "f:"))
		{
			original = readFile(job.source).value_or(Bytes());
		}
		else
		{
			original = readEmbeddedCover(job.source);
		}
		const Picture full = decodePicture(original);
		if (full.rgba.empty())
		{
			log::debug("covers", "no usable picture in " + job.source);
			return {};
		}
		// the source is decoded once for all sizes
		Picture result;
		for (const int size : kSizes)
		{
			Picture small = shrinkToSquare(full, size);
			Bytes jpeg;
			stbi_write_jpg_to_func(append, &jpeg, small.w, small.h, 4, small.rgba.data(), 90);
			writeFileAtomic(pathOf(job.cover, size), jpeg);
			if (size == job.size)
			{
				result = std::move(small);
			}
		}
		return result;
	}

	void Covers::frame()
	{
		++m_frame;
		m_frameSeen = m_frame;
		if (m_bytes <= kTextureBudget)
		{
			return;
		}
		std::vector<std::pair<uint64_t, std::string>> old;
		for (const auto &[key, e] : m_entries)
		{
			if (e.texture && e.used + 2 < m_frame)
			{
				old.emplace_back(e.used, key);
			}
		}
		std::sort(old.begin(), old.end());
		for (const auto &[used, key] : old)
		{
			if (m_bytes <= kTextureBudget * 3 / 4)
			{
				break;
			}
			const auto it = m_entries.find(key);
			SDL_DestroyTexture(it->second.texture);
			m_bytes -= it->second.bytes;
			m_entries.erase(it);
		}
	}

	std::string Covers::file(const Track &t)
	{
		if (t.cover.empty())
		{
			return {};
		}
		const std::string path = pathOf(t.cover, 320);
		return fileExists(path) ? path : std::string();
	}

	void Covers::prepare(const Track &t)
	{
		if (t.cover.empty() || fileExists(pathOf(t.cover, 320)))
		{
			return;
		}
		const Job job{keyOf(t.cover, 320), t.cover, joinPath(m_root, startsWith(t.cover, "f:") ? t.cover.substr(2) : t.path), 320};
		m_pool.submit([this, alive = std::weak_ptr<bool>(m_alive), job]
		{
			produce(job);
			MainQueue::post([this, alive]
			{
				if (alive.lock() && onLoaded)
				{
					onLoaded();
				}
			});
		});
	}

	int64_t Covers::cacheBytes(const std::string &dir)
	{
		int64_t sum = 0;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(u8path(dir), ec), end; !ec && it != end; it.increment(ec))
		{
			std::error_code fileEc;
			const auto size = it->file_size(fileEc);
			sum += fileEc ? 0 : int64_t(size);
		}
		return sum;
	}

	void Covers::clearCache()
	{
		std::error_code ec;
		for (std::filesystem::directory_iterator it(u8path(m_dir), ec), end; !ec && it != end; it.increment(ec))
		{
			if (it->path().extension() == ".jpg")
			{
				std::error_code fileEc;
				std::filesystem::remove(it->path(), fileEc);
			}
		}
	}
}
