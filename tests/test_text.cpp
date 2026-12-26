// search text, repair of old encodings, artists and titles
#include "core/Util.h"
#include "library/Text.h"
#include <doctest.h>
#include <algorithm>

using namespace mp;
using Names = std::vector<std::string>;

TEST_CASE("search text has no case and no diacritics")
{
	CHECK(foldText("Žluté SVĚTLO") == "zlute svetlo");
	CHECK(foldText("Beyoncé – Déjà Vu") == "beyonce - deja vu");
	CHECK(foldText("Straße Łódź Ærø") == "strasse lodz aero");
	CHECK(foldText("Z\xCC\x8Clute\xCC\x81") == "zlute"); // letters with separate marks
	CHECK(foldText("ПРИВЕТ") == "привет");
}

TEST_CASE("Czech alphabet")
{
	Names names = {"Zima", "Žába", "chata", "Cukr", "Čaj", "Hora", "Ivan", "Řeka", "Rak", "Růže", "Sova", "Šála", "Dům", "Ďábel", "citron", "Chrám", "10 let", "2 dny", "úl", "Ucho", "!Bang"};
	std::sort(names.begin(), names.end(), [](const auto &a, const auto &b) { return sortKey(a) < sortKey(b); });
	CHECK(names == Names{"!Bang", "2 dny", "10 let", "citron", "Cukr", "Čaj", "Ďábel", "Dům", "Hora", "chata", "Chrám", "Ivan", "Rak", "Růže", "Řeka", "Sova", "Šála", "Ucho", "úl", "Zima", "Žába"});
	CHECK(sortKey("a") < sortKey("A"));
	CHECK(sortKey("a") < sortKey("á"));
	CHECK(sortKey("áb") < sortKey("ac"));
	CHECK(sortKey("Track 9") < sortKey("Track 10"));
	CHECK(sortKey("Moje") < sortKey("Moje píseň"));
}

namespace
{
	std::string repaired(const std::string &s)
	{
		return repairTag(s, looksLikeCp1250(s));
	}
}

TEST_CASE("broken Windows-1250 tags are repaired, foreign names are left alone")
{
	CHECK(repaired("R\xF9\x9Eov\xFD \x9A\xE1l") == "Růžový šál"); // raw bytes
	CHECK(repaired("RùŸ") == "RùŸ"); // not Latin-1 at all
	CHECK(repaired("R\xC3\xB9\xC2\x9Eov\xC3\xBD \xC2\x9A\xC3\xA1l") == "Růžový šál"); // read as Latin-1
	CHECK(repaired("P\xC3\xB8\xC3\xAD\xC5\xA1t\xC4\x9B") == "Pøíště"); // has real Czech letters, so it was no Latin-1
	CHECK(repaired("Pøíbìh") == "Příběh");
	CHECK(repaired("Crème Brûlée") == "Crème Brûlée");
	CHECK(repaired("Sigur Rós – Glósóli") == "Sigur Rós – Glósóli");
	CHECK(repaired("Møme") == "Møme");
	CHECK(repaired("Žluté světlo") == "Žluté světlo");
	CHECK(repaired("  a\tb\n") == "a b");
}

TEST_CASE("several artists in one tag")
{
	CHECK(splitArtists("Tyga/A Boogie Wit da Hoodie") == Names{"Tyga", "A Boogie Wit da Hoodie"});
	CHECK(splitArtists("Zuna; Azet;Zuna") == Names{"Zuna", "Azet"});
	CHECK(splitArtists("AC/DC") == Names{"AC/DC"});
	CHECK(splitArtists("AC/DC/Axl Rose") == Names{"AC/DC", "Axl Rose"});
	CHECK(splitArtists("K/DA") == Names{"K/DA"});
	CHECK(splitArtists("Simon & Garfunkel") == Names{"Simon & Garfunkel"});
	CHECK(splitArtists(" / ").empty());
	CHECK(splitArtists("").empty());
	CHECK(displayArtists("Huncho Jack/Travis Scott") == "Huncho Jack, Travis Scott");
}

TEST_CASE("titles from file names")
{
	CHECK(titleFromFileName("dir/03 - Odjezdy.mp3") == "Odjezdy");
	CHECK(titleFromFileName("01. Intro.flac") == "Intro");
	CHECK(titleFromFileName("07 Orbit.flac") == "Orbit");
	CHECK(titleFromFileName("7 rings.mp3") == "7 rings");
	CHECK(titleFromFileName("1999.mp3") == "1999");
	CHECK(titleFromFileName("99 Luftballons.mp3") == "99 Luftballons");
}

TEST_CASE("numbers and years")
{
	CHECK(parseNumber("4/12") == 4);
	CHECK(parseNumber(" 07 ") == 7);
	CHECK(parseNumber("A1") == 0);
	CHECK(parseYear("2017-04-14") == 2017);
	CHECK(parseYear("14.4.2017") == 2017);
	CHECK(parseYear("20170414") == 2017);
	CHECK(parseYear("unknown") == 0);
	CHECK(parseDate("2017-04-14") == 20170414);
	CHECK(parseDate("2017-04-14T10:20:30Z") == 20170414);
	CHECK(parseDate("2017-04-14 10:20") == 20170414);
	CHECK(parseDate("20170414") == 20170414);
	CHECK(parseDate("14. 4. 2017") == 20170414);
	CHECK(parseDate("16-05-2019") == 20190516);
	CHECK(parseDate("05/16/2019") == 20190516);
	CHECK(parseDate("2017-04") == 20170400);
	CHECK(parseDate("04/2017") == 20170400);
	CHECK(parseDate("2017") == 20170000);
	CHECK(parseDate("2017-00-00") == 20170000);
	CHECK(parseDate("2017-02-31") == 20170200);
	CHECK(parseDate("2017-02-29") == 20170200);
	CHECK(parseDate("2016-02-29") == 20160229);
	CHECK(parseDate("2017-12-31") == 20171231);
	CHECK(parseDate("8. december 2019") == 20190000);
	CHECK(parseDate("℗ 2020 Label 7") == 20200000);
	CHECK(parseDate("unknown") == 0);
	CHECK(parseDate("") == 0);
	CHECK(formatDate(20170414) == "14 Apr 2017");
	CHECK(formatDate(20170400) == "Apr 2017");
	CHECK(formatDate(20170000) == "2017");
	CHECK(formatDate(0) == "");
	CHECK(formatTime(222000) == "3:42");
	CHECK(formatTime(3727000) == "1:02:07");
	CHECK(formatCount(1248, "song", "songs") == "1 248 songs");
	CHECK(percentDecode(percentEncode("/a b/č%.jpg")) == "/a b/č%.jpg");
}
