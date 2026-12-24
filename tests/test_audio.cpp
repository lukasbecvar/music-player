// play queue, decoder, engine and player
#include "audio/Engine.h"
#include "audio/Player.h"
#include "audio/PlayQueue.h"
#include "core/Tasks.h"
#include "helpers.h"
#include "library/Scanner.h"
#include <SDL3/SDL.h>
extern "C"
{
#include <libavutil/frame.h>
}
#include <algorithm>
#include <cmath>
#include <set>

using namespace mp;

namespace
{
	std::vector<int64_t> order(const PlayQueue &q)
	{
		std::vector<int64_t> out;
		for (const auto &i : q.items())
		{
			out.push_back(i.track);
		}
		return out;
	}
	using Ids = std::vector<int64_t>;

	struct Events
	{
		std::mutex mutex;
		std::vector<EngineEvent> list;
		Engine::Handler handler()
		{
			return [this](EngineEvent e)
			{
				const std::lock_guard l(mutex);
				list.push_back(std::move(e));
			};
		}
		int count(EngineEvent::Kind kind, uint64_t token)
		{
			const std::lock_guard l(mutex);
			return int(std::count_if(list.begin(), list.end(), [&](const EngineEvent &e) { return e.kind == kind && e.token == token; }));
		}
	};

	// plays without a sound card until the engine reports the end
	std::vector<float> record(Engine &engine, Events &events, uint64_t last)
	{
		std::vector<float> out;
		float block[512 * 2];
		test::eventually([&]
		{
			engine.render(block, 512);
			out.insert(out.end(), block, block + 1024);
			return events.count(EngineEvent::Kind::Finished, last) > 0;
		}, 20000);
		size_t a = 0, b = out.size();
		while (a + 2 <= b && out[a] == 0.f)
		{
			a += 2;
		}
		while (b >= a + 2 && out[b - 2] == 0.f)
		{
			b -= 2;
		}
		return std::vector<float>(out.begin() + std::ptrdiff_t(a), out.begin() + std::ptrdiff_t(b));
	}
	Source src(uint64_t token, const std::string &name, float gain = 1.f)
	{
		return {token, test::fixture(name), gain};
	}
}

TEST_CASE("queue order")
{
	PlayQueue q(7);
	CHECK_FALSE(q.following(true));
	CHECK_FALSE(q.previous());
	q.set({1, 2, 3}, 1);
	CHECK(q.current()->track == 2);
	q.playNext({8, 9});
	q.append({5});
	CHECK(order(q) == Ids{1, 2, 8, 9, 3, 5});
	q.select(*q.following(true));
	CHECK(q.current()->track == 8);
	CHECK(q.item(*q.previous())->track == 2);
	q.move(q.items()[5].uid, 0);
	CHECK(order(q) == Ids{5, 1, 2, 8, 9, 3});
	CHECK(q.current()->track == 8);
	q.move(q.items()[0].uid, 6);
	CHECK(order(q) == Ids{1, 2, 8, 9, 3, 5});
	q.remove(q.items()[0].uid);
	CHECK(q.current()->track == 8);
	q.clearUpcoming();
	CHECK(order(q) == Ids{2, 8});
	CHECK_FALSE(q.following(true));
}

TEST_CASE("repeat")
{
	PlayQueue q(7);
	q.set({1, 2}, 1);
	q.setRepeat(Repeat::All);
	CHECK(q.item(*q.following(true))->track == 1);
	q.setRepeat(Repeat::One);
	CHECK(q.item(*q.following(true))->track == 2); // by itself
	CHECK(q.item(*q.following(false))->track == 1); // by hand
	q.setRepeat(Repeat::Off);
	CHECK_FALSE(q.following(true));
}

TEST_CASE("shuffle plays everything once and can be undone")
{
	Ids all;
	for (int i = 0; i < 100; ++i)
	{
		all.push_back(i);
	}
	PlayQueue q(42);
	q.set(all, 30);
	q.setShuffle(true);
	CHECK(q.current()->track == 30);
	CHECK(q.index() == 0);
	CHECK(order(q) != all);
	std::set<int64_t> heard{q.current()->track};
	while (const auto n = q.following(true))
	{
		q.select(*n);
		CHECK(heard.insert(q.current()->track).second);
	}
	CHECK(heard.size() == 100);
	const int64_t playing = q.current()->track;
	q.setShuffle(false);
	CHECK(order(q) == all);
	CHECK(q.current()->track == playing);

	q.setShuffle(true);
	q.playNext({777});
	q.setShuffle(false);
	CHECK(order(q)[size_t(playing) + 1] == 777);

	q.setShuffle(true);
	q.set(all, 5);
	CHECK(q.current()->track == 5);
	CHECK(q.index() == 0);

	q.setRepeat(Repeat::All);
	PlayQueue copy(1);
	REQUIRE(copy.load(q.save()));
	CHECK(order(copy) == order(q));
	CHECK(copy.shuffle());
	CHECK(copy.repeat() == Repeat::All);
	copy.setShuffle(false);
	CHECK(order(copy) == all);
	CHECK_FALSE(copy.load("{}"));
	CHECK_FALSE(copy.load(R"({"tracks":[1],"order":[4],"index":0,"shuffle":false,"repeat":"off"})"));
}

TEST_CASE("every format decodes to its full length")
{
	for (const char *name : {"full.mp3", "full.flac", "aac.m4a", "alac.m4a", "full.ogg", "full.opus", "full.wav", "full.aiff", "full.wma", "full.wv", "full.ape"})
	{
		CAPTURE(name);
		Decoder d;
		std::string error;
		REQUIRE(d.open(test::fixture(name), &error));
		Resampler r(48000);
		std::vector<float> out;
		while (const AVFrame *f = d.read())
		{
			r.convert(f, out);
		}
		r.finish(out);
		CHECK_FALSE(d.failed());
		const double sec = double(out.size()) / 2 / 48000;
		const bool wma = std::string(name) == "full.wma"; // does not say how much padding it has
		CHECK(sec >= (wma ? 0.45 : 0.48));
		CHECK(sec <= (wma ? 0.65 : 0.52));
	}
}

TEST_CASE("seeking is exact")
{
	for (const char *name : {"part44-1.flac", "part44-1.mp3"})
	{
		CAPTURE(name);
		Decoder d;
		REQUIRE(d.open(test::fixture(name), nullptr));
		int left = 0;
		REQUIRE(d.seek(0.35));
		while (const AVFrame *f = d.read())
		{
			left += f->nb_samples;
		}
		CHECK(std::abs(left - 0.25 * 44100) < 3);
	}
}

TEST_CASE("two halves of a tone join without a gap")
{
	struct Case
	{
		const char *a, *b;
		float tolerance;
	};
	for (const Case &c : {Case{"part48-1.flac", "part48-2.flac", 0.001f}, Case{"part44-1.flac", "part44-2.flac", 0.004f}, Case{"part44-1.mp3", "part44-2.mp3", 0.1f}})
	{
		CAPTURE(c.a);
		Events events;
		Engine engine(48000, events.handler());
		engine.play(src(1, c.a));
		engine.setNext(src(2, c.b));
		const std::vector<float> out = record(engine, events, 2);
		CHECK(events.count(EngineEvent::Kind::Started, 2) == 1);
		CHECK(engine.underruns() == 0);
		const double length = double(out.size()) / 2;
		CHECK(std::abs(length - 1.2 * 48000) < 60);
		// a sine follows x[n+1] = 2 cos(w) x[n] - x[n-1], a gap or a click breaks that
		const double k = 2 * std::cos(2 * M_PI * 441 / 48000);
		float worst = 0; // MP3 is less exact at its ends
		for (size_t i = 48000 * 2 / 5; i + 48000 * 2 / 5 < out.size(); i += 2)
		{
			worst = std::max(worst, std::abs(float(k * out[i] - out[i - 2] - out[i + 2])));
		}
		CHECK(worst < c.tolerance);
	}
}

TEST_CASE("engine: next song, seeking, pausing, errors")
{
	Events events;
	Engine engine(48000, events.handler());
	float block[256 * 2];
	auto play = [&](double sec)
	{
		for (int i = 0; i < int(sec * 48000 / 256); ++i)
		{
			engine.render(block, 256);
			std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
	};

	SUBCASE("a replaced next song is not heard")
	{
		engine.play(src(1, "part48-1.flac"));
		engine.setNext(src(2, "full.flac"));
		std::this_thread::sleep_for(std::chrono::milliseconds(150)); // both are in the buffer now
		engine.setNext(src(3, "part48-2.flac"));
		const auto out = record(engine, events, 3);
		CHECK(events.count(EngineEvent::Kind::Started, 2) == 0);
		CHECK(events.count(EngineEvent::Kind::Started, 3) == 1);
		CHECK(std::abs(double(out.size()) / 2 - 1.2 * 48000) < 60);
	}
	SUBCASE("no next song after all")
	{
		engine.play(src(1, "part48-1.flac"));
		engine.setNext(src(2, "part48-2.flac"));
		std::this_thread::sleep_for(std::chrono::milliseconds(150));
		engine.setNext(std::nullopt);
		CHECK(std::abs(double(record(engine, events, 1).size()) / 2 - 0.6 * 48000) < 60);
	}
	SUBCASE("a jump back repeats the song and keeps the next one")
	{
		engine.play(src(1, "part48-1.flac"));
		engine.setNext(src(2, "part48-2.flac"));
		std::this_thread::sleep_for(std::chrono::milliseconds(150));
		play(0.3);
		CHECK(engine.position() == doctest::Approx(0.3).epsilon(0.1));
		engine.seek(0.1);
		CHECK(engine.position() == doctest::Approx(0.1));
		const auto out = record(engine, events, 2);
		CHECK(events.count(EngineEvent::Kind::Started, 2) == 1);
		CHECK(std::abs(double(out.size()) / 2 - 1.1 * 48000) < 4000); // a jump may be followed by a moment of silence, longest under sanitizers
	}
	SUBCASE("pause fades to silence and holds the position")
	{
		engine.play(src(1, "part48-1.flac"));
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		play(0.2);
		engine.setPaused(true);
		play(0.05);
		const double at = engine.position();
		play(0.1);
		CHECK(engine.position() == at);
		CHECK(std::all_of(std::begin(block), std::end(block), [](float v) { return v == 0.f; }));
		engine.setPaused(false);
		play(0.1);
		CHECK(engine.position() > at + 0.05);
	}
	SUBCASE("start in the middle, paused")
	{
		engine.play(src(1, "part48-1.flac"), 0.4, true);
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		CHECK(engine.position() == doctest::Approx(0.4));
		engine.setPaused(false);
		CHECK(std::abs(double(record(engine, events, 1).size()) / 2 - 0.2 * 48000) < 60);
	}
	SUBCASE("broken files are reported")
	{
		engine.play(src(1, "broken.mp3"));
		CHECK(test::eventually([&] { return events.count(EngineEvent::Kind::Failed, 1) == 1; }));
		engine.play(src(2, "part48-1.flac"));
		engine.setNext(src(3, "gone.mp3"));
		CHECK(test::eventually([&] { return events.count(EngineEvent::Kind::Failed, 3) == 1; }));
		engine.setNext(src(4, "part48-2.flac"));
		record(engine, events, 4);
		CHECK(events.count(EngineEvent::Kind::Started, 4) == 1);
	}
	SUBCASE("gain is applied")
	{
		engine.play(src(1, "part48-1.flac", 0.5f));
		const auto out = record(engine, events, 1);
		const float peak = *std::max_element(out.begin(), out.end());
		CHECK(peak == doctest::Approx(12000.0 / 32768 / 2).epsilon(0.02));
	}
	SUBCASE("quick changes of mind")
	{
		for (uint64_t i = 1; i <= 60; ++i)
		{
			engine.play(src(i * 2, i % 2 ? "part48-1.flac" : "part44-1.mp3"), i % 3 ? 0 : 0.2);
			engine.setNext(src(i * 2 + 1, "part48-2.flac"));
			engine.seek(0.1 * double(i % 5));
			play(0.01);
		}
		record(engine, events, 121);
		CHECK(events.count(EngineEvent::Kind::Started, 121) == 1);
	}
}

TEST_CASE("ReplayGain factor")
{
	Track t;
	CHECK(gainFactor(t, GainMode::Track) == 1.f);
	t.tags.trackGain = -6.0206f;
	CHECK(gainFactor(t, GainMode::Track) == doctest::Approx(0.5));
	CHECK(gainFactor(t, GainMode::Album) == doctest::Approx(0.5)); // falls back to the song
	CHECK(gainFactor(t, GainMode::Off) == 1.f);
	t.tags.trackGain = 6.0206f;
	CHECK(gainFactor(t, GainMode::Track) == 1.f); // unknown peak: never louder
	t.tags.trackPeak = 0.8f;
	CHECK(gainFactor(t, GainMode::Track) == doctest::Approx(1.25));
}

TEST_CASE("player: skips broken songs, stops after five, restores its state")
{
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
	const test::TempDir music;
	test::TempDir data;
	Database db;
	std::string error;
	REQUIRE(db.open(data.str("library.db"), &error));
	music.put("full.mp3", "good.mp3");
	music.put("part48-1.flac", "tone.flac");
	for (int i = 0; i < 7; ++i)
	{
		music.put("full.wav", "bad" + std::to_string(i) + ".wav");
	}
	const std::atomic<bool> stop{false};
	scanFolder(db, music.str(), false, {}, stop);
	Library l;
	l.update(db.tracks());
	l.rebuild();
	std::vector<int64_t> bad;
	for (int i = 0; i < 7; ++i)
	{
		music.put("broken.mp3", "bad" + std::to_string(i) + ".wav");
		bad.push_back(l.trackByPath("bad" + std::to_string(i) + ".wav")->id);
	}
	const int64_t good = l.trackByPath("good.mp3")->id, tone = l.trackByPath("tone.flac")->id;
	auto until = [](const std::function<bool()> &ok)
	{
		return test::eventually([&]
		{
			MainQueue::drain();
			return ok();
		});
	};
	int messages = 0;
	{
		Player p(l, db);
		p.setRoot(music.str());
		p.onMessage = [&](const std::string &) { ++messages; };
		p.playTracks({bad[0], bad[1], tone, bad[2], good}, 0);
		CHECK(until([&] { return p.current()->id == tone; }));
		CHECK(until([&] { return p.current()->id == good; }));
		CHECK(messages == 3);
		CHECK(until([&] { return !p.playing(); })); // the end of the queue
		CHECK(p.current()->id == good);
		p.play();
		CHECK(until([&] { return p.position() > 0.05; }));

		messages = 0;
		p.playTracks(bad, 0);
		CHECK(until([&] { return !p.playing(); }));
		CHECK(messages == 6); // five songs and the reason for stopping

		p.playTracks({good, tone}, 1);
		p.setRepeat(Repeat::All);
		p.pause();
		p.seek(0.3);
		p.save();
	}
	MainQueue::drain();
	Player p(l, db);
	p.setRoot(music.str());
	p.restore();
	CHECK_FALSE(p.playing());
	CHECK(p.current()->id == tone);
	CHECK(p.position() == doctest::Approx(0.3));
	CHECK(p.queue().repeat() == Repeat::All);
	p.play();
	CHECK(until([&] { return p.position() > 0.35; }));
	CHECK(until([&] { return p.current()->id == good; })); // repeats from the start
}
