#include "audio/Decoder.h"
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <cmath>

namespace mp
{
	struct Decoder::Impl
	{
		AVFormatContext *format = nullptr;
		AVCodecContext *codec = nullptr;
		AVPacket *packet = av_packet_alloc();
		AVFrame *frame = av_frame_alloc();
		std::string path;
		int stream = -1;
		double skipTo = -1; // after a seek: drop everything before
		bool draining = false, ended = false, decoded = false;
		int errors = 0;

		Impl() = default;
		~Impl()
		{
			av_frame_free(&frame);
			av_packet_free(&packet);
			avcodec_free_context(&codec);
			avformat_close_input(&format);
		}
		Impl(const Impl &) = delete;
		Impl &operator=(const Impl &) = delete;

		double start() const
		{
			const AVStream *s = format->streams[stream];
			return s->start_time == AV_NOPTS_VALUE ? 0 : double(s->start_time) * av_q2d(s->time_base);
		}
	};

	Decoder::Decoder(): m_impl(std::make_unique<Impl>()) {}
	Decoder::~Decoder() = default;

	bool Decoder::open(const std::string &path, std::string *error)
	{
		m_impl = std::make_unique<Impl>();
		m_impl->path = path;
		auto fail = [&](const std::string &what)
		{
			if (error)
			{
				*error = what;
			}
			m_impl = std::make_unique<Impl>();
			return false;
		};
		const int rc = avformat_open_input(&m_impl->format, ("file:" + path).c_str(), nullptr, nullptr);
		if (rc < 0)
		{
			char text[AV_ERROR_MAX_STRING_SIZE] = {};
			av_strerror(rc, text, sizeof text);
			return fail(rc == AVERROR(ENOENT) ? "file not found" : rc == AVERROR_INVALIDDATA ? "not a readable audio file" : text);
		}
		if (avformat_find_stream_info(m_impl->format, nullptr) < 0)
		{
			return fail("not a readable audio file");
		}
		const AVCodec *codec = nullptr;
		m_impl->stream = av_find_best_stream(m_impl->format, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
		if (m_impl->stream < 0 || !codec)
		{
			return fail("no supported audio in the file");
		}
		for (unsigned i = 0; i < m_impl->format->nb_streams; ++i)
		{
			m_impl->format->streams[i]->discard = int(i) == m_impl->stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL; // cover pictures
		}
		const AVStream *s = m_impl->format->streams[m_impl->stream];
		m_impl->codec = avcodec_alloc_context3(codec);
		if (!m_impl->codec || avcodec_parameters_to_context(m_impl->codec, s->codecpar) < 0)
		{
			return fail("out of memory");
		}
		m_impl->codec->pkt_timebase = s->time_base; // needed to cut the encoder delay
		m_impl->codec->thread_count = 1;
		if (avcodec_open2(m_impl->codec, codec, nullptr) < 0)
		{
			return fail("the decoder cannot be opened");
		}
		return true;
	}

	bool Decoder::seek(double seconds)
	{
		if (!m_impl->codec)
		{
			return false;
		}
		seconds = std::max(0.0, seconds);
		const AVStream *s = m_impl->format->streams[m_impl->stream];
		const int64_t target = int64_t(std::llround((seconds + m_impl->start()) / av_q2d(s->time_base)));
		if (avformat_seek_file(m_impl->format, m_impl->stream, INT64_MIN, target, target, 0) < 0 && av_seek_frame(m_impl->format, m_impl->stream, target, AVSEEK_FLAG_BACKWARD) < 0)
		{
			// short FLAC files and damaged ones have nothing to search in: decode from the start and drop the beginning
			const std::string path = m_impl->path;
			if (!open(path, nullptr))
			{
				return false;
			}
		}
		avcodec_flush_buffers(m_impl->codec);
		m_impl->skipTo = seconds;
		m_impl->draining = m_impl->ended = false;
		return true;
	}

	const AVFrame *Decoder::read()
	{
		if (!m_impl->codec || m_impl->ended)
		{
			return nullptr;
		}
		for (;;)
		{
			const int rc = avcodec_receive_frame(m_impl->codec, m_impl->frame);
			if (rc == 0)
			{
				AVFrame *f = m_impl->frame;
				m_impl->errors = 0;
				if (f->nb_samples <= 0 || f->sample_rate <= 0)
				{
					continue;
				}
				m_impl->decoded = true;
				if (m_impl->skipTo >= 0)
				{
					const int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
					const double at = ts == AV_NOPTS_VALUE ? m_impl->skipTo : double(ts) * av_q2d(m_impl->codec->pkt_timebase) - m_impl->start();
					const int64_t skip = std::llround((m_impl->skipTo - at) * f->sample_rate);
					if (skip >= f->nb_samples)
					{
						continue;
					}
					m_impl->skipTo = -1;
					if (skip > 0)
					{
						// move the start of the frame, the buffers behind it stay as they are
						const bool planar = av_sample_fmt_is_planar(AVSampleFormat(f->format));
						const int channels = f->ch_layout.nb_channels;
						const size_t bytes = size_t(skip) * size_t(av_get_bytes_per_sample(AVSampleFormat(f->format))) * size_t(planar ? 1 : channels);
						for (int i = 0; i < (planar ? channels : 1); ++i)
						{
							f->extended_data[i] += bytes;
							if (f->extended_data != f->data && i < AV_NUM_DATA_POINTERS)
							{
								f->data[i] += bytes;
							}
						}
						f->nb_samples -= int(skip);
					}
				}
				return f;
			}
			if (rc == AVERROR_EOF || m_impl->draining)
			{
				m_impl->ended = true;
				return nullptr;
			}
			const int got = av_read_frame(m_impl->format, m_impl->packet);
			if (got < 0)
			{
				m_impl->draining = true; // the end, or a damaged rest: play what is decoded
				avcodec_send_packet(m_impl->codec, nullptr);
				continue;
			}
			if (m_impl->packet->stream_index == m_impl->stream && avcodec_send_packet(m_impl->codec, m_impl->packet) < 0 && ++m_impl->errors > 500)
			{
				av_packet_unref(m_impl->packet);
				m_impl->ended = true;
				return nullptr;
			}
			av_packet_unref(m_impl->packet);
		}
	}

	bool Decoder::failed() const
	{
		return m_impl->ended && !m_impl->decoded;
	}

	struct Resampler::Impl
	{
		int rate;
		SwrContext *swr = nullptr;
		int inRate = 0, inFormat = -1;
		AVChannelLayout inLayout{};

		explicit Impl(int r): rate(r) {}
		~Impl()
		{
			swr_free(&swr);
			av_channel_layout_uninit(&inLayout);
		}
		Impl(const Impl &) = delete;
		Impl &operator=(const Impl &) = delete;

		void run(const uint8_t *const *data, int samples, std::vector<float> &out) const
		{
			const int room = swr_get_out_samples(swr, samples);
			if (room <= 0)
			{
				return;
			}
			const size_t old = out.size();
			out.resize(old + size_t(room) * 2);
			uint8_t *dst = reinterpret_cast<uint8_t *>(out.data() + old);
			const int n = swr_convert(swr, &dst, room, data, samples);
			out.resize(old + size_t(std::max(0, n)) * 2);
		}
	};

	Resampler::Resampler(int rate): m_impl(std::make_unique<Impl>(rate)) {}
	Resampler::~Resampler() = default;

	void Resampler::convert(const AVFrame *in, std::vector<float> &out)
	{
		if (!m_impl->swr || in->sample_rate != m_impl->inRate || in->format != m_impl->inFormat || av_channel_layout_compare(&in->ch_layout, &m_impl->inLayout) != 0)
		{
			finish(out);
			const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
			AVChannelLayout layout{};
			if (in->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
			{
				av_channel_layout_default(&layout, in->ch_layout.nb_channels);
			}
			else
			{
				av_channel_layout_copy(&layout, &in->ch_layout);
			}
			swr_free(&m_impl->swr);
			swr_alloc_set_opts2(&m_impl->swr, &stereo, AV_SAMPLE_FMT_FLT, m_impl->rate, &layout, AVSampleFormat(in->format), in->sample_rate, 0, nullptr);
			if (m_impl->swr && layout.nb_channels == 1)
			{
				// one channel goes to both sides at full level, the default would play it 3 dB quieter
				const double both[2] = {1.0, 1.0};
				swr_set_matrix(m_impl->swr, both, 1);
			}
			av_channel_layout_uninit(&layout);
			if (!m_impl->swr || swr_init(m_impl->swr) < 0)
			{
				swr_free(&m_impl->swr);
				return;
			}
			m_impl->inRate = in->sample_rate;
			m_impl->inFormat = in->format;
			av_channel_layout_copy(&m_impl->inLayout, &in->ch_layout);
		}
		m_impl->run(in->extended_data, in->nb_samples, out);
	}

	void Resampler::finish(std::vector<float> &out)
	{
		if (m_impl->swr)
		{
			m_impl->run(nullptr, 0, out);
			swr_free(&m_impl->swr);
		}
	}

	void Resampler::reset()
	{
		swr_free(&m_impl->swr);
	}
}
