#include "core/Log.h"
#include "core/Util.h"
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace mp::log
{
	namespace
	{
		std::mutex g_mutex;
		std::FILE *g_file = nullptr;
		std::string g_path;
		bool g_debug = false;
		constexpr long kMaxLogBytes = 2 * 1024 * 1024;

		// keeps one previous file (".1"), called under g_mutex
		void rotateIfLarge(std::FILE *&file, const std::string &path)
		{
			if (!file || path.empty() || std::ftell(file) <= kMaxLogBytes)
			{
				return;
			}
			std::fclose(file);
			std::error_code ec;
			std::filesystem::rename(u8path(path), u8path(path + ".1"), ec);
			file = openFile(path, "a");
		}
	}

	void init(const std::string &dir)
	{
		const std::lock_guard l(g_mutex);
		const std::string logDir = joinPath(dir, "logs");
		makeDirs(logDir);
		const std::string path = joinPath(logDir, "music-player.log");
		std::error_code ec;
		if (std::filesystem::file_size(u8path(path), ec) > 2 * 1024 * 1024 && !ec)
		{
			std::filesystem::rename(u8path(path), u8path(path + ".1"), ec);
		}
		g_path = path;
		g_file = openFile(path, "a");
	}

	void setDebug(bool on)
	{
		g_debug = on;
	}

	void write(Level level, const char *category, const std::string &message)
	{
		if (level == Level::Debug && !g_debug)
		{
			return;
		}
		static const char *names[] = {"debug", "info", "warning", "error"};
		const int64_t ms = nowMs();
		const std::time_t t = std::time_t(ms / 1000);
		std::tm tm{};
#ifdef _WIN32
		localtime_s(&tm, &t);
#else
		localtime_r(&t, &tm);
#endif
		char ts[32];
		std::strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", &tm);
		const std::lock_guard l(g_mutex);
#ifdef __ANDROID__
		static const int priorities[] = {ANDROID_LOG_DEBUG, ANDROID_LOG_INFO, ANDROID_LOG_WARN, ANDROID_LOG_ERROR};
		__android_log_print(priorities[int(level)], "MusicPlayer", "%s: %s", category, message.c_str());
#else
		std::fprintf(stderr, "%s.%03d [%s] %s: %s\n", ts, int(ms % 1000), names[int(level)], category, message.c_str());
#endif
		if (g_file)
		{
			std::fprintf(g_file, "%s.%03d [%s] %s: %s\n", ts, int(ms % 1000), names[int(level)], category, message.c_str());
			std::fflush(g_file);
			rotateIfLarge(g_file, g_path);
		}
	}
}
