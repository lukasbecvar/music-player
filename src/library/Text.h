#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace mp
{
	std::string foldText(std::string_view s); // lower case without diacritics: "Žluť" -> "zlut"
	std::string sortKey(std::string_view s); // compares bytewise in Czech order: c < č, h < ch < i, numbers by value

	// Windows-1250 bytes in fields declared as Latin-1; needs all texts of a file, one short name is not enough evidence
	bool looksLikeCp1250(std::string_view s);
	std::string repairTag(std::string_view s, bool cp1250); // always clean UTF-8
	std::string cp1250ToUtf8(std::string_view s);

	// several artists in one tag: separated by a slash or a semicolon; names that contain a slash themselves stay whole
	std::vector<std::string> splitArtists(std::string_view s);
	std::string displayArtists(std::string_view s); // the same with commas

	std::string titleFromFileName(std::string_view fileName); // "03 - Title.mp3" -> "Title"
	int parseNumber(std::string_view s); // "4/12" -> 4, 0 when there is none
	int parseYear(std::string_view s); // "2017-04-14" -> 2017, 0 when there is none
	int parseDate(std::string_view s); // "2017-04-14", "20170414", "14.4.2017" -> 20170414, "2017" -> 20170000, 0 when there is none
	std::string formatDate(int date); // 14 Apr 2017, Apr 2017 or 2017
}
