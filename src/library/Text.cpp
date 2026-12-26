#include "library/Text.h"
#include "core/Util.h"
#include <algorithm>
#include <cctype>

namespace mp
{
	namespace
	{
		struct Folded
		{
			std::string base; // lower case ASCII, empty when the letter has no Latin base
			int accent = 0; // which mark was removed, orders "a" before "á"
			bool upper = false;
		};

		// base letters of U+00C0 … U+017F, '*' marks letters handled in fold()
		constexpr std::string_view kLatin1 = "aaaaaa*ceeeeiiiidnooooo*ouuuuy**aaaaaa*ceeeeiiiidnooooo*ouuuuy*y";
		constexpr std::string_view kLatinA = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii**jjkkklllllllllln"
			"nnnnnnnnoooooo**rrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

		uint32_t lowerCp(uint32_t c)
		{
			if (c >= 'A' && c <= 'Z')
			{
				return c + 32;
			}
			if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F))
			{
				return c + 32;
			}
			if (c >= 0x400 && c <= 0x40F)
			{
				return c + 80;
			}
			return c;
		}

		bool combining(uint32_t c)
		{
			return c >= 0x300 && c <= 0x36F;
		}

		Folded fold(uint32_t c)
		{
			Folded f;
			if (c < 0x80)
			{
				f.upper = c >= 'A' && c <= 'Z';
				f.base = std::string(1, char(lowerCp(c)));
				return f;
			}
			if (c == 0xDF)
			{
				f.base = "ss";
				f.accent = 1;
				return f;
			}
			if (c == 0xC6 || c == 0xE6)
			{
				f.base = "ae";
				f.upper = c == 0xC6;
				f.accent = 1;
				return f;
			}
			if (c == 0x152 || c == 0x153)
			{
				f.base = "oe";
				f.upper = c == 0x152;
				f.accent = 1;
				return f;
			}
			if (c == 0xDE || c == 0xFE)
			{
				f.base = "th";
				f.upper = c == 0xDE;
				f.accent = 1;
				return f;
			}
			if (c == 0x132 || c == 0x133)
			{
				f.base = "ij";
				f.upper = c == 0x132;
				f.accent = 1;
				return f;
			}
			if (c >= 0xC0 && c <= 0xFF && kLatin1[c - 0xC0] != '*')
			{
				f.base = std::string(1, kLatin1[c - 0xC0]);
				f.upper = c < 0xE0;
				f.accent = int(c & 0x1F) + 1;
				return f;
			}
			if (c >= 0x100 && c <= 0x17F && kLatinA[c - 0x100] != '*')
			{
				f.base = std::string(1, kLatinA[c - 0x100]);
				// pairs are upper, lower; the parity flips at U+0139 and back at U+014A, again at U+0179
				const bool odd = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
				f.upper = c == 0x178 || (odd ? (c & 1) == 1 : (c & 1) == 0);
				f.accent = 40 + int(odd ? (c - 1) / 2 : c / 2) % 80;
				return f;
			}
			if (c == 0x2018 || c == 0x2019 || c == 0x02BC)
			{
				f.base = "'";
				return f;
			}
			if (c >= 0x2010 && c <= 0x2015)
			{
				f.base = "-";
				return f;
			}
			if (c == 0xA0)
			{
				f.base = " ";
			}
			return f;
		}

		// letter + combining mark (names from macOS) to the single character the tables know
		std::vector<uint32_t> compose(std::string_view s)
		{
			const std::vector<uint32_t> in = utf8Decode(s);
			std::vector<uint32_t> out;
			out.reserve(in.size());
			struct Mark
			{
				uint32_t mark;
				const char *base;
				std::vector<uint32_t> result;
			};
			static const std::vector<Mark> marks = {
				{0x301, "aeiouyAEIOUY", {0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xFD, 0xC1, 0xC9, 0xCD, 0xD3, 0xDA, 0xDD}},
				{0x30C, "cdenrstzCDENRSTZ", {0x10D, 0x10F, 0x11B, 0x148, 0x159, 0x161, 0x165, 0x17E, 0x10C, 0x10E, 0x11A, 0x147, 0x158, 0x160, 0x164, 0x17D}},
				{0x30A, "uaUA", {0x16F, 0xE5, 0x16E, 0xC5}},
				{0x308, "aouAOU", {0xE4, 0xF6, 0xFC, 0xC4, 0xD6, 0xDC}},
			};
			for (const uint32_t c : in)
			{
				if (combining(c) && !out.empty())
				{
					for (const Mark &m : marks)
					{
						const std::string_view base = m.base;
						const size_t p = m.mark == c && out.back() < 0x80 ? base.find(char(out.back())) : std::string_view::npos;
						if (p != std::string_view::npos)
						{
							out.back() = m.result[p];
							break;
						}
					}
					continue;
				}
				out.push_back(c);
			}
			return out;
		}

		// position in the Czech alphabet, doubled so that č, ř, š, ž fit behind their base letter and ch behind h
		int primary(char base, uint32_t cp)
		{
			int w = 0x40 + (base - 'a') * 2;
			if (base > 'h')
			{
				w += 1;
			}
			if (cp == 0x10C || cp == 0x10D || cp == 0x158 || cp == 0x159 || cp == 0x160 || cp == 0x161 || cp == 0x17D || cp == 0x17E)
			{
				w += 1;
			}
			return w;
		}
		constexpr int kCh = 0x40 + ('h' - 'a') * 2 + 1;

		// what the bytes 0x80 … 0xFF mean in Windows-1250
		constexpr uint16_t kCp1250[128] = {
			0x20AC, 0x81, 0x201A, 0x83, 0x201E, 0x2026, 0x2020, 0x2021, 0x88, 0x2030, 0x160, 0x2039, 0x15A, 0x164, 0x17D, 0x179,
			0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x98, 0x2122, 0x161, 0x203A, 0x15B, 0x165, 0x17E, 0x17A,
			0xA0, 0x2C7, 0x2D8, 0x141, 0xA4, 0x104, 0xA6, 0xA7, 0xA8, 0xA9, 0x15E, 0xAB, 0xAC, 0xAD, 0xAE, 0x17B,
			0xB0, 0xB1, 0x2DB, 0x142, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0x105, 0x15F, 0xBB, 0x13D, 0x2DD, 0x13E, 0x17C,
			0x154, 0xC1, 0xC2, 0x102, 0xC4, 0x139, 0x106, 0xC7, 0x10C, 0xC9, 0x118, 0xCB, 0x11A, 0xCD, 0xCE, 0x10E,
			0x110, 0x143, 0x147, 0xD3, 0xD4, 0x150, 0xD6, 0xD7, 0x158, 0x16E, 0xDA, 0x170, 0xDC, 0xDD, 0x162, 0xDF,
			0x155, 0xE1, 0xE2, 0x103, 0xE4, 0x13A, 0x107, 0xE7, 0x10D, 0xE9, 0x119, 0xEB, 0x11B, 0xED, 0xEE, 0x10F,
			0x111, 0x144, 0x148, 0xF3, 0xF4, 0x151, 0xF6, 0xF7, 0x159, 0x16F, 0xFA, 0x171, 0xFC, 0xFD, 0x163, 0x2D9};
	}

	std::string foldText(std::string_view s)
	{
		std::string out;
		out.reserve(s.size());
		for (const uint32_t c : compose(s))
		{
			const Folded f = fold(c);
			out += f.base.empty() ? utf8Encode(lowerCp(c)) : f.base;
		}
		return out;
	}

	std::string sortKey(std::string_view s)
	{
		// letters, then accents, then case: a later part decides only when everything before it is equal
		std::string first, second, third;
		const std::vector<uint32_t> cps = compose(s);
		size_t i = 0;
		while (i < cps.size() && (cps[i] == ' ' || cps[i] == 0xA0))
		{
			++i;
		}
		for (; i < cps.size(); ++i)
		{
			const uint32_t c = cps[i];
			if (c >= '0' && c <= '9')
			{
				size_t end = i;
				while (end < cps.size() && cps[end] >= '0' && cps[end] <= '9')
				{
					++end;
				}
				size_t from = i;
				while (from + 1 < end && cps[from] == '0')
				{
					++from;
				}
				first += char(0x30);
				first += char(std::min<size_t>(end - from, 250) + 1);
				for (size_t k = from; k < end; ++k)
				{
					first += char(cps[k]);
				}
				i = end - 1;
				continue;
			}
			const Folded f = fold(c);
			if (f.base.empty())
			{
				first += char(0xF0);
				first += utf8Encode(lowerCp(c));
				continue;
			}
			if (f.base[0] < 'a' || f.base[0] > 'z')
			{
				first += f.base[0] == ' ' ? char(0x03) : char(0x04);
				if (f.base[0] != ' ')
				{
					first += f.base[0];
				}
				continue;
			}
			if (f.base == "c" && f.accent == 0 && i + 1 < cps.size() && (cps[i + 1] == 'h' || cps[i + 1] == 'H'))
			{
				first += char(kCh);
				second += char(2);
				third += char(f.upper ? 3 : 2);
				++i;
				continue;
			}
			for (const char b : f.base)
			{
				first += char(primary(b, c));
				second += char(2 + f.accent);
				third += char(f.upper ? 3 : 2);
			}
		}
		return first + '\1' + second + '\1' + third;
	}

	std::string cp1250ToUtf8(std::string_view s)
	{
		std::string out;
		for (const unsigned char c : s)
		{
			out += utf8Encode(c < 0x80 ? c : kCp1250[c - 0x80]);
		}
		return out;
	}

	bool looksLikeCp1250(std::string_view s)
	{
		// Windows-1250 read as Latin-1: š, ť and ž turn into control characters, ě, ř and ů into ì, ø and ù
		if (!validUtf8(s))
		{
			return true;
		}
		bool control = false, western = false;
		int czech = 0;
		bool seen[6] = {};
		constexpr uint32_t marks[6] = {0xEC, 0xF8, 0xF9, 0xF2, 0xE8, 0xEF};
		constexpr uint32_t foreign[] = {0xEA, 0xE7, 0xE0, 0xE2, 0xE5, 0xE6, 0xF1, 0xF6, 0xFC, 0xE4};
		for (const uint32_t c : utf8Decode(s))
		{
			if (c > 0xFF)
			{
				return false;
			}
			control = control || (c >= 0x80 && c <= 0x9F);
			western = western || std::find(std::begin(foreign), std::end(foreign), c) != std::end(foreign);
			for (int k = 0; k < 6; ++k)
			{
				if ((c == marks[k] || c == marks[k] - 0x20) && !seen[k])
				{
					seen[k] = true;
					++czech;
				}
			}
		}
		return control || (czech >= 2 && !western);
	}

	std::string repairTag(std::string_view raw, bool cp1250)
	{
		std::string s(raw);
		if (!validUtf8(s))
		{
			s = cp1250ToUtf8(s);
		}
		else if (cp1250)
		{
			std::string bytes;
			for (const uint32_t c : utf8Decode(s))
			{
				if (c > 0xFF)
				{
					bytes.clear();
					break;
				}
				bytes += char(c);
			}
			s = bytes.empty() ? s : cp1250ToUtf8(bytes);
		}
		for (char &c : s)
		{
			if (static_cast<unsigned char>(c) < 0x20)
			{
				c = ' ';
			}
		}
		return trim(s);
	}

	std::vector<std::string> splitArtists(std::string_view s)
	{
		static const std::vector<std::string> whole = {"ac/dc", "au/ra", "love/hate"};
		std::vector<std::string> out;
		auto add = [&](std::string_view part)
		{
			std::string name = trim(part);
			if (!name.empty() && std::find(out.begin(), out.end(), name) == out.end())
			{
				out.push_back(std::move(name));
			}
		};
		for (const std::string &group : split(s, ';'))
		{
			std::vector<std::string> parts = split(group, '/', false);
			for (size_t i = 0; i < parts.size(); ++i)
			{
				std::string name = parts[i];
				// glue back what is one name: a known one, or a single letter next to the slash
				while (i + 1 < parts.size())
				{
					const std::string joined = name + "/" + parts[i + 1];
					const bool known = std::find(whole.begin(), whole.end(), foldText(trim(joined))) != whole.end();
					const auto letter = [](const std::string &p)
					{
						return p.size() == 1 && p[0] != ' ';
					};
					if (!known && !letter(parts[i]) && !letter(parts[i + 1]))
					{
						break;
					}
					name = joined;
					++i;
				}
				add(name);
			}
		}
		return out;
	}

	std::string displayArtists(std::string_view s)
	{
		return join(splitArtists(s), ", ");
	}

	std::string titleFromFileName(std::string_view name)
	{
		const std::string base = fileBaseName(name);
		size_t i = 0;
		while (i < base.size() && std::isdigit(static_cast<unsigned char>(base[i])))
		{
			++i;
		}
		// a number of up to three digits followed by a separator is a position, a year or a number without one is not
		if (i > 0 && i <= 3 && i < base.size())
		{
			size_t j = i;
			while (j < base.size() && (base[j] == ' ' || base[j] == '.' || base[j] == '-' || base[j] == '_' || base[j] == ')'))
			{
				++j;
			}
			const std::string_view gap = std::string_view(base).substr(i, j - i);
			const bool separator = gap.find_first_of(".-_)") != std::string_view::npos || (base[0] == '0' && !gap.empty());
			if (separator && j < base.size())
			{
				return trim(base.substr(j));
			}
		}
		return trim(base);
	}

	int parseNumber(std::string_view s)
	{
		const std::string t = trim(s);
		int n = 0;
		for (const char c : t)
		{
			if (c < '0' || c > '9' || n > 99999)
			{
				break;
			}
			n = n * 10 + (c - '0');
		}
		return n;
	}

	int parseYear(std::string_view s)
	{
		for (size_t i = 0; i + 4 <= s.size(); ++i)
		{
			const auto digit = [&](size_t k)
			{
				return k < s.size() && std::isdigit(static_cast<unsigned char>(s[k]));
			};
			if (digit(i) && digit(i + 1) && digit(i + 2) && digit(i + 3) && (i == 0 || !digit(i - 1)))
			{
				const int y = parseNumber(s.substr(i, 4));
				if (y >= 1000 && y <= 2999)
				{
					return y;
				}
			}
		}
		return 0;
	}

	int parseDate(std::string_view s)
	{
		const int year = parseYear(s);
		if (!year)
		{
			return 0;
		}
		// numbers up to the first thing that does not belong to a date, such as the time of day
		std::vector<std::string_view> parts;
		for (size_t i = s.find_first_of("0123456789"); i < s.size() && parts.size() < 3;)
		{
			size_t end = i;
			while (end < s.size() && std::isdigit(static_cast<unsigned char>(s[end])))
			{
				++end;
			}
			parts.push_back(s.substr(i, end - i));
			i = end;
			while (i < s.size() && std::string_view("-./ ").find(s[i]) != std::string_view::npos)
			{
				++i;
			}
			if (i == end || i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i])))
			{
				break;
			}
		}
		const auto at = [&](size_t i)
		{
			return i < parts.size() && parts[i].size() <= 4 ? parseNumber(parts[i]) : 0;
		};
		int month = 0, day = 0;
		if (parts[0].size() == 8)
		{
			month = parseNumber(parts[0].substr(4, 2));
			day = parseNumber(parts[0].substr(6, 2));
		}
		else if (at(0) == year)
		{
			month = at(1);
			day = at(2);
		}
		else if (at(2) == year)
		{
			day = at(0);
			month = at(1);
			if (month > 12) // written the American way
			{
				std::swap(day, month);
			}
		}
		else if (at(1) == year)
		{
			month = at(0);
		}
		if (month < 1 || month > 12)
		{
			return year * 10000;
		}
		static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
		const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
		const int last = days[month - 1] + (month == 2 && leap);
		return year * 10000 + month * 100 + (day <= last ? day : 0);
	}

	std::string formatDate(int date)
	{
		static const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
		const int month = date / 100 % 100, day = date % 100;
		std::string s = date ? std::to_string(date / 10000) : "";
		if (month >= 1 && month <= 12)
		{
			s = months[month - 1] + (" " + s);
			if (day)
			{
				s = std::to_string(day) + " " + s;
			}
		}
		return s;
	}
}
