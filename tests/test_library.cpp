// tags, scanner, database, library and playlists
#include "covers/Covers.h"
#include "helpers.h"
#include "library/Library.h"
#include "library/Playlists.h"
#include "library/Scanner.h"
#include "library/TagReader.h"
#include <sqlite3.h>

using namespace mp;
using test::TempDir;

namespace
{
	int64_t g_id = 0;

	Track song(const std::string &path, const std::string &title, const std::string &artist, const std::string &album, const std::string &albumArtist = {}, int number = 0, int disc = 0)
	{
		Track t;
		t.id = ++g_id;
		t.path = path;
		t.tags.title = title;
		t.tags.artist = artist;
		t.tags.album = album;
		t.tags.albumArtist = albumArtist;
		t.tags.track = number;
		t.tags.disc = disc;
		t.tags.durationMs = 1000;
		return t;
	}

	Library make(std::vector<Track> tracks)
	{
		Library l;
		l.update(std::move(tracks));
		l.rebuild();
		return l;
	}

	std::vector<std::string> titles(const Library &l, const std::vector<int64_t> &ids)
	{
		std::vector<std::string> out;
		for (const int64_t id : ids)
		{
			out.push_back(l.track(id)->title);
		}
		return out;
	}
	using Names = std::vector<std::string>;

	struct Fixture
	{
		TempDir music, data;
		Database db;
		std::atomic<bool> stop{false};
		Fixture()
		{
			std::string error;
			REQUIRE(db.open(data.str("library.db"), &error));
		}
		ScanResult scan(bool all = false) { return scanFolder(db, music.str(), all, {}, stop); }
		Library library()
		{
			Library l;
			l.update(db.tracks());
			l.rebuild();
			return l;
		}
	};
}

TEST_CASE("tags of every supported format")
{
	for (const char *name : {"full.mp3", "full.flac", "aac.m4a", "alac.m4a", "full.ogg", "full.opus", "full.wav", "full.aiff", "full.wma", "full.wv", "full.ape"})
	{
		CAPTURE(name);
		REQUIRE(isAudioFile(name));
		const auto t = readTags(test::fixture(name));
		REQUIRE(t);
		CHECK(t->title == "Žluté světlo");
		CHECK(t->artist == "Kabinet 9");
		CHECK(t->album == "Noční směna");
		CHECK(t->date == (std::string(name) == "full.ape" ? 20190000 : 20190405));
		CHECK(t->track == 3);
		CHECK(t->durationMs >= 480);
		CHECK(t->durationMs <= 620);
		if (std::string(name) != "full.wav") // RIFF INFO has no field for these two
		{
			CHECK(t->albumArtist == "Kabinet 9");
			CHECK(t->disc == 2);
		}
	}
}

TEST_CASE("a library of version 1.1.0 gets whole dates and keeps the rest")
{
	Fixture f;
	test::fs::copy_file(test::fixture("full.flac"), f.music.path / "a.flac");
	f.scan();
	const Track before = f.db.tracks().at(0);
	CHECK(before.tags.date == 20190405);
	const int64_t list = f.db.createPlaylist("Mix");
	f.db.setPlaylistTracks(list, {before.id});

	// put the file back to how the old version wrote it
	const std::string path = f.data.str("library.db");
	sqlite3 *raw = nullptr;
	REQUIRE(sqlite3_open(path.c_str(), &raw) == SQLITE_OK);
	REQUIRE(sqlite3_exec(raw, "ALTER TABLE tracks RENAME COLUMN date TO year; UPDATE tracks SET year = 2019, added = 12345; PRAGMA user_version = 1;", nullptr, nullptr, nullptr) == SQLITE_OK);
	sqlite3_close(raw);

	Database db;
	std::string error;
	REQUIRE(db.open(path, &error));
	CHECK(db.tracks().at(0).tags.date == 20190000); // known even without the disk
	const ScanResult r = scanFolder(db, f.music.str(), false, {}, f.stop);
	CHECK(r.read == 1);
	CHECK(r.added == 0);
	const Track after = db.tracks().at(0);
	CHECK(after.id == before.id);
	CHECK(after.added == 12345);
	CHECK(after.tags.date == 20190405);
	CHECK(db.playlists().at(0).tracks == std::vector<int64_t>{before.id});
	CHECK(scanFolder(db, f.music.str(), false, {}, f.stop).read == 0);
}

TEST_CASE("ReplayGain, pictures and damaged files")
{
	const auto flac = readTags(test::fixture("full.flac"));
	CHECK(flac->trackGain.value() == doctest::Approx(-7.5));
	CHECK(flac->albumGain.value() == doctest::Approx(-6.25));
	CHECK(flac->trackPeak == doctest::Approx(0.98));
	CHECK(flac->coverHash.empty());

	CHECK_FALSE(readTags(test::fixture("cover.mp3"))->coverHash.empty());
	const Picture p = decodePicture(readEmbeddedCover(test::fixture("cover.mp3")));
	REQUIRE(p.w == 500);
	const Picture small = shrinkToSquare(p, 96);
	CHECK(small.w == 96);
	CHECK(int(small.rgba[0]) == 61);
	CHECK(int(small.rgba[1]) == 220);
	CHECK(int(small.rgba.back()) == 255);
	CHECK(shrinkToSquare(p, 4000).w == 500); // never enlarged

	CHECK_FALSE(readTags(test::fixture("broken.mp3")));
	CHECK_FALSE(readTags("/nowhere.mp3"));
	CHECK(readTags(test::fixture("cp1250.mp3"))->title == "Růžový šál");
	CHECK(readTags(test::fixture("cp1250.mp3"))->artist == "Řeka");
	const auto v1 = readTags(test::fixture("cp1250-v1.mp3"));
	CHECK(v1->title == "Růžový šál");
	CHECK(v1->album == "Příště");
	CHECK(v1->track == 7);
}

TEST_CASE("missing tags get readable names")
{
	const Library l = make({song("x/02 - Severní linka.mp3", "", "", "")});
	const Track &t = *l.track(l.songs()[0]);
	CHECK(t.title == "Severní linka");
	CHECK(t.artist == "Unknown artist");
	CHECK(t.album == "Unknown album");
	CHECK(l.albums()[0].title == "Unknown album");
}

TEST_CASE("albums")
{
	SUBCASE("a tagged album artist joins songs of different artists and folders")
	{
		const Library l = make({song("a/1.mp3", "A", "Cyril/Gustav", "Společně", "Cyril", 2), song("b/2.mp3", "B", "Cyril", "společně", "CYRIL", 1)});
		REQUIRE(l.albums().size() == 1);
		CHECK(titles(l, l.albums()[0].tracks) == Names{"B", "A"});
	}
	SUBCASE("a compilation without the tag shows once")
	{
		const Library l = make({song("mix/1.mp3", "A", "X", "Hity"), song("mix/2.mp3", "B", "Y", "Hity")});
		REQUIRE(l.albums().size() == 1);
		CHECK(l.albums()[0].artist == "Various artists");
		CHECK_FALSE(l.artist(Library::artistId("Various artists")));
		CHECK(l.artist(Library::artistId("x"))->tracks.size() == 1);
	}
	SUBCASE("guests do not make a compilation")
	{
		const Library l = make({song("a/1.mp3", "A", "Xaver", "Solo"), song("a/2.mp3", "B", "Xaver/Yvo", "Solo")});
		REQUIRE(l.albums().size() == 1);
		CHECK(l.albums()[0].artist == "Xaver");
	}
	SUBCASE("one song without the tag follows its neighbours")
	{
		const Library l = make({song("a/1.mp3", "A", "X", "Solo", "X"), song("a/2.mp3", "B", "Y", "Solo")});
		REQUIRE(l.albums().size() == 1);
		CHECK(l.albums()[0].artist == "X");
	}
	SUBCASE("same title, other artist, other folder: two albums")
	{
		CHECK(make({song("a/1.mp3", "A", "X", "Greatest Hits"), song("b/1.mp3", "B", "Y", "Greatest Hits")}).albums().size() == 2);
	}
	SUBCASE("songs without an album stay with their artists")
	{
		CHECK(make({song("a/1.mp3", "A", "X", ""), song("a/2.mp3", "B", "Y", "")}).albums().size() == 2);
	}
	SUBCASE("discs, numbers, then file names")
	{
		const Library l = make({song("a/z.mp3", "last", "X", "L", "X"), song("a/1.mp3", "2-1", "X", "L", "X", 1, 2), song("a/2.mp3", "1-2", "X", "L", "X", 2, 1), song("a/3.mp3", "1-1", "X", "L", "X", 1, 0)});
		CHECK(titles(l, l.albums()[0].tracks) == Names{"1-1", "1-2", "last", "2-1"});
	}
	SUBCASE("an album of two artists belongs to both")
	{
		const Library l = make({song("a/1.mp3", "A", "Adam/Boris", "Dvojice", "Adam/Boris")});
		CHECK(l.artist("adam")->albums.size() == 1);
		CHECK(l.artist("boris")->albums.size() == 1);
	}
}

TEST_CASE("sorting and search")
{
	std::vector<Track> list = {song("a", "Žluté světlo", "Kabinet 9", "Noční směna"), song("b", "Chata", "B", "X"), song("c", "Hora", "C", "X"), song("d", "Ivan", "A", "X")};
	list[0].tags.date = 20210305;
	list[1].tags.date = 20210310;
	list[2].tags.date = 20210000;
	const Library l = make(list);
	CHECK(titles(l, l.songs()) == Names{"Hora", "Chata", "Ivan", "Žluté světlo"});
	auto ids = l.songs();
	l.sort(ids, {SortBy::Released, true});
	CHECK(titles(l, ids) == Names{"Chata", "Žluté světlo", "Hora", "Ivan"});
	l.sort(ids, {SortBy::Artist, false});
	CHECK(titles(l, ids)[0] == "Ivan");
	CHECK(titles(l, l.filter(l.songs(), "zlute")) == Names{"Žluté světlo"});
	CHECK(titles(l, l.filter(l.songs(), "KABINET svet")) == Names{"Žluté světlo"});
	CHECK(l.filter(l.songs(), "nothing").empty());
	CHECK(l.findAlbums("nocni", {}).size() == 1);
	CHECK(l.findArtists("kab").size() == 1);
}

TEST_CASE("scanner")
{
	Fixture f;
	f.music.put("full.mp3", "A/song.mp3");
	f.music.put("full.flac", "B/deep/song.flac");
	f.music.put("cover.png", "B/deep/Folder.PNG");
	f.music.put("cover.png", "A/notes.png");
	f.music.put("broken.mp3", "A/broken.mp3");
	f.music.put("full.mp3", ".trash/hidden.mp3");

	ScanResult r = f.scan();
	CHECK(r.state == ScanResult::State::Done);
	CHECK(r.added == 2);
	CHECK(r.failed == 1);
	{
		const Library l = f.library();
		CHECK(l.songs().size() == 2);
		CHECK(l.trackByPath("B/deep/song.flac")->cover == "f:B/deep/Folder.PNG");
		CHECK(l.trackByPath("A/song.mp3")->cover.empty());
	}

	SUBCASE("the second run reads only what it could not read before")
	{
		test::fs::remove(f.music.path / "A/broken.mp3");
		r = f.scan();
		CHECK(r.read == 0);
		CHECK(r.added + r.missing + r.moved == 0);
		CHECK(f.scan(true).read == 2);
		CHECK(f.library().songs().size() == 2);
	}
	SUBCASE("a missing song keeps its place in the playlist and comes back")
	{
		const int64_t id = f.library().trackByPath("A/song.mp3")->id;
		const int64_t list = f.db.createPlaylist("Večer");
		REQUIRE(f.db.setPlaylistTracks(list, {id, id}));
		test::fs::rename(f.music.path / "A/song.mp3", f.data.path / "song.mp3");
		CHECK(f.scan().missing == 1);
		CHECK(f.library().songs().size() == 1);
		CHECK(f.library().track(id)->missing);
		CHECK(f.db.playlists()[0].tracks == std::vector<int64_t>{id, id});
		CHECK(f.scan().missing == 0);
		test::fs::rename(f.data.path / "song.mp3", f.music.path / "A/song.mp3");
		CHECK(f.scan().added == 0);
		CHECK_FALSE(f.library().track(id)->missing);
	}
	SUBCASE("a moved song keeps its identity")
	{
		const int64_t id = f.library().trackByPath("A/song.mp3")->id;
		test::fs::create_directories(f.music.path / "New");
		test::fs::rename(f.music.path / "A/song.mp3", f.music.path / "New/renamed.mp3");
		r = f.scan();
		CHECK(r.moved == 1);
		CHECK(r.added + r.missing == 0);
		CHECK(f.library().track(id)->path == "New/renamed.mp3");
	}
	SUBCASE("a copy is a new song")
	{
		f.music.put("full.mp3", "Copy/song.mp3");
		r = f.scan();
		CHECK(r.added == 1);
		CHECK(r.moved == 0);
	}
	SUBCASE("an unplugged disk changes nothing")
	{
		const std::atomic<bool> stop{false};
		CHECK(scanFolder(f.db, f.music.str("nowhere"), false, {}, stop).state == ScanResult::State::FolderMissing);
		test::fs::create_directories(f.data.path / "empty");
		CHECK(scanFolder(f.db, f.data.str("empty"), false, {}, stop).state == ScanResult::State::FolderMissing);
		CHECK(f.library().songs().size() == 2);
	}
	SUBCASE("a file damaged later disappears and returns after the repair")
	{
		const int64_t id = f.library().trackByPath("A/song.mp3")->id;
		f.music.put("broken.mp3", "A/song.mp3");
		f.scan();
		CHECK(f.library().track(id)->missing);
		f.scan();
		CHECK(f.library().track(id)->missing);
		f.music.put("full.mp3", "A/song.mp3");
		f.scan();
		CHECK_FALSE(f.library().track(id)->missing);
	}
	SUBCASE("links in a circle end")
	{
		test::fs::create_directory_symlink(f.music.path, f.music.path / "A/loop");
		CHECK(f.scan().files == 3);
	}
}

TEST_CASE("playlists and M3U8")
{
	Fixture f;
	f.music.put("full.mp3", "Kapela/Žluté.mp3");
	f.music.put("full.flac", "Jiná/b.flac");
	f.scan();
	const Library l = f.library();
	const int64_t a = l.trackByPath("Kapela/Žluté.mp3")->id, b = l.trackByPath("Jiná/b.flac")->id;
	const std::string root = f.music.str();

	const int64_t list = f.db.createPlaylist("Práce");
	f.db.setPlaylistTracks(list, {b, a});
	f.db.renamePlaylist(list, "Do auta");
	CHECK(f.db.playlists()[0].name == "Do auta");
	CHECK(f.db.playlists()[0].tracks == std::vector<int64_t>{b, a});

	const std::string inside = writeM3u(l, {a, b}, root, root + "/list.m3u8");
	CHECK(inside.find("\nKapela/Žluté.mp3\n") != std::string::npos);
	CHECK(inside.find("#EXTINF:1,Kabinet 9 - Žluté světlo\n") != std::string::npos);
	CHECK(readM3u(l, inside, root, root + "/list.m3u8").tracks == std::vector<int64_t>{a, b});
	const std::string outside = writeM3u(l, {b}, root, "/elsewhere/list.m3u8");
	CHECK(outside.find("\n" + root + "/Jiná/b.flac\n") != std::string::npos);
	CHECK(readM3u(l, outside, root, "/tmp/x.m3u8").tracks == std::vector<int64_t>{b});

	CHECK(readM3u(l, "\xEF\xBB\xBF" "C:\\Music\\Kapela\\\xC5\xBDlut\xC3\xA9.mp3\r\nC:\\gone.mp3\r\n", root, "/tmp/x.m3u").tracks == std::vector<int64_t>{a});
	CHECK(readM3u(l, "C:\\gone.mp3\n", root, "/tmp/x.m3u").notFound == 1);
	CHECK(readM3u(l, "Kapela/\x8Elut\xE9.mp3\n", root, "/tmp/x.m3u").tracks == std::vector<int64_t>{a}); // Windows-1250

	f.db.deletePlaylist(list);
	CHECK(f.db.playlists().empty());
	CHECK(f.db.tracks().size() == 2);
}
