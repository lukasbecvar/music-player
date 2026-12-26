#include "library/TagReader.h"
#include "library/Text.h"
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
}
#include <algorithm>
#include <cstdlib>
#include <memory>

namespace mp
{
	namespace
	{
		struct FormatDeleter
		{
			void operator()(AVFormatContext *f) const { avformat_close_input(&f); }
		};
		using Format = std::unique_ptr<AVFormatContext, FormatDeleter>;

		Format openFormat(const std::string &path)
		{
			AVFormatContext *f = nullptr;
			// the prefix keeps a colon in a file name from being read as a protocol
			if (avformat_open_input(&f, ("file:" + path).c_str(), nullptr, nullptr) < 0)
			{
				return nullptr;
			}
			return Format(f);
		}

		const AVStream *coverStream(const AVFormatContext *f)
		{
			const AVStream *best = nullptr;
			for (unsigned i = 0; i < f->nb_streams; ++i)
			{
				const AVStream *s = f->streams[i];
				if (!(s->disposition & AV_DISPOSITION_ATTACHED_PIC) || s->attached_pic.size <= 0)
				{
					continue;
				}
				const AVDictionaryEntry *kind = av_dict_get(s->metadata, "comment", nullptr, 0);
				if (kind && std::string_view(kind->value) == "Cover (front)")
				{
					return s;
				}
				if (!best)
				{
					best = s;
				}
			}
			return best;
		}

		std::optional<float> parseFloat(const std::string &s)
		{
			// "-7.89 dB"; strtof would follow the locale of the system
			size_t i = 0;
			float sign = 1, v = 0, scale = 0;
			while (i < s.size() && s[i] == ' ')
			{
				++i;
			}
			if (i < s.size() && (s[i] == '-' || s[i] == '+'))
			{
				sign = s[i++] == '-' ? -1.f : 1.f;
			}
			bool any = false;
			for (; i < s.size(); ++i)
			{
				if (s[i] >= '0' && s[i] <= '9')
				{
					any = true;
					v = v * 10 + float(s[i] - '0');
					scale *= 10;
				}
				else if ((s[i] == '.' || s[i] == ',') && scale == 0)
				{
					scale = 1;
				}
				else
				{
					break;
				}
			}
			return any ? std::optional<float>(sign * (scale > 0 ? v / scale : v)) : std::nullopt;
		}
	}

	bool isAudioFile(std::string_view name)
	{
		static const std::vector<std::string> suffixes = {"mp3", "flac", "m4a", "mp4", "m4b", "aac", "ogg", "oga", "opus", "wav", "aiff", "aif", "aifc", "wma", "ape", "wv"};
		return !name.empty() && name[0] != '.' && std::find(suffixes.begin(), suffixes.end(), fileSuffix(name)) != suffixes.end();
	}

	std::optional<Tags> readTags(const std::string &path)
	{
		const Format f = openFormat(path);
		if (!f || avformat_find_stream_info(f.get(), nullptr) < 0)
		{
			return std::nullopt;
		}
		const int audio = av_find_best_stream(f.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
		if (audio < 0 || f->streams[audio]->codecpar->sample_rate <= 0 || f->streams[audio]->codecpar->ch_layout.nb_channels <= 0)
		{
			return std::nullopt;
		}
		const AVStream *stream = f->streams[audio];
		// OGG and Opus keep their tags on the stream, everything else on the container
		auto raw = [&](std::initializer_list<const char *> names) -> std::string
		{
			for (const char *name : names)
			{
				for (const AVDictionary *d : {f->metadata, stream->metadata})
				{
					const AVDictionaryEntry *e = av_dict_get(d, name, nullptr, 0);
					if (e && !trim(e->value).empty())
					{
						return e->value;
					}
				}
			}
			return {};
		};
		Tags t;
		const std::string title = raw({"title"}), artist = raw({"artist"}), album = raw({"album"}), albumArtist = raw({"album_artist", "albumartist", "album artist"});
		const bool cp1250 = looksLikeCp1250(title + "\n" + artist + "\n" + album + "\n" + albumArtist);
		t.title = repairTag(title, cp1250);
		t.artist = repairTag(artist, cp1250);
		t.album = repairTag(album, cp1250);
		t.albumArtist = repairTag(albumArtist, cp1250);
		t.track = parseNumber(raw({"track", "tracknumber"}));
		t.disc = parseNumber(raw({"disc", "discnumber"}));
		for (const char *name : {"date", "year", "originaldate", "TDOR", "TYER", "TDAT", "TDRL"})
		{
			// the first tag decides the year, the others may only add the month and day it lacks
			const int date = parseDate(raw({name}));
			if (!t.date || (t.date % 100 == 0 && date / 10000 == t.date / 10000 && date > t.date))
			{
				t.date = date;
			}
		}
		if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0)
		{
			t.durationMs = av_rescale_q(stream->duration, stream->time_base, AVRational{1, 1000});
		}
		else if (f->duration != AV_NOPTS_VALUE && f->duration > 0)
		{
			t.durationMs = f->duration / (AV_TIME_BASE / 1000);
		}
		t.trackGain = parseFloat(raw({"replaygain_track_gain"}));
		t.albumGain = parseFloat(raw({"replaygain_album_gain"}));
		t.trackPeak = parseFloat(raw({"replaygain_track_peak"})).value_or(0.f);
		t.albumPeak = parseFloat(raw({"replaygain_album_peak"})).value_or(0.f);
		// Opus stores 1/256 dB against -23 LUFS, ReplayGain aims at -18
		if (const std::string r = raw({"R128_TRACK_GAIN"}); !t.trackGain && !r.empty())
		{
			t.trackGain = float(std::atoi(r.c_str())) / 256.f + 5.f;
		}
		if (const std::string r = raw({"R128_ALBUM_GAIN"}); !t.albumGain && !r.empty())
		{
			t.albumGain = float(std::atoi(r.c_str())) / 256.f + 5.f;
		}
		if (const AVStream *c = coverStream(f.get()))
		{
			t.coverHash = hashHex(c->attached_pic.data, size_t(c->attached_pic.size));
		}
		return t;
	}

	Bytes readEmbeddedCover(const std::string &path)
	{
		const Format f = openFormat(path);
		const AVStream *c = f ? coverStream(f.get()) : nullptr;
		if (!c)
		{
			return {};
		}
		return Bytes(c->attached_pic.data, c->attached_pic.data + c->attached_pic.size);
	}
}
