#pragma once

#include "core/Util.h"
#include "db/Database.h"
#include <doctest.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

namespace test
{
	namespace fs = std::filesystem;

	inline std::string fixture(const std::string &name)
	{
		return std::string(MP_FIXTURES_DIR) + "/" + name;
	}

	// a folder of its own for every test, gone afterwards
	struct TempDir
	{
		fs::path path = fs::temp_directory_path() / ("mp-test-" + mp::newUuid());
		TempDir() { fs::create_directories(path); }
		~TempDir()
		{
			std::error_code ec;
			fs::remove_all(path, ec);
		}
		TempDir(const TempDir &) = delete;
		TempDir &operator=(const TempDir &) = delete;
		std::string str(const std::string &sub = {}) const { return sub.empty() ? path.string() : (path / sub).string(); }
		void put(const std::string &name, const std::string &to) const
		{
			fs::create_directories((path / to).parent_path());
			fs::copy_file(fixture(name), path / to, fs::copy_options::overwrite_existing);
		}
	};

	inline bool eventually(const std::function<bool()> &ok, int ms = 5000)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		while (std::chrono::steady_clock::now() < end)
		{
			if (ok())
			{
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return ok();
	}
}
