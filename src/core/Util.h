#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mp
{
	using Bytes = std::vector<uint8_t>;

	std::string toLower(std::string s);
	bool startsWith(std::string_view s, std::string_view prefix);
	bool endsWith(std::string_view s, std::string_view suffix);
	std::string trim(std::string_view s);
	std::vector<std::string> split(std::string_view s, char sep, bool skipEmpty = true);
	std::string join(const std::vector<std::string> &parts, std::string_view sep);
	std::string replaceAll(std::string s, std::string_view from, std::string_view to);
	std::string formatSize(int64_t bytes);
	std::string percentDecode(std::string_view s);
	std::string percentEncode(std::string_view s); // for file:// URLs, keeps slashes
	bool validUtf8(std::string_view s);
	std::string hashHex(const void *data, size_t size); // 32 hex digits, not cryptographic
	std::string formatTime(int64_t ms); // 3:42, 1:02:07
	std::string formatLength(int64_t ms); // 48 min, 2 h 5 min
	std::string formatCount(int64_t n, std::string_view one, std::string_view many); // "1 248 songs"
	int naturalCompare(std::string_view a, std::string_view b);
	std::vector<uint32_t> utf8Decode(std::string_view s);
	std::string utf8Encode(uint32_t cp);
	size_t utf8PrevBoundary(std::string_view s, size_t pos);
	size_t utf8NextBoundary(std::string_view s, size_t pos);
	std::string newUuid();
	bool fileExists(const std::string &path);
	int64_t fileSize(const std::string &path);
	bool removeFile(const std::string &path);
	bool makeDirs(const std::string &path);
	std::string fileName(std::string_view path);
	std::string fileSuffix(std::string_view path);
	std::string fileBaseName(std::string_view path);
	std::string joinPath(std::string_view a, std::string_view b);
	std::string parentDir(std::string_view path);
	int64_t nowMs();
	// UTF-8 paths, std::filesystem would use the ANSI code page on Windows
	std::filesystem::path u8path(std::string_view utf8);
	std::string pathToUtf8(const std::filesystem::path &p);
	std::FILE *openFile(const std::string &utf8Path, const char *mode);
	[[nodiscard]] std::optional<Bytes> readFile(const std::string &path);
	[[nodiscard]] bool writeFileAtomic(const std::string &path, const void *data, size_t size, bool ownerOnly = false);

	inline bool writeFileAtomic(const std::string &path, const Bytes &b, bool ownerOnly = false)
	{
		return writeFileAtomic(path, b.data(), b.size(), ownerOnly);
	}
}
