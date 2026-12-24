#pragma once

#include <memory>
#include <string>
#include <vector>

struct AVFrame;

namespace mp
{
	// one audio file decoded frame by frame, encoder padding already cut off
	class Decoder
	{
		public:
			Decoder();
			~Decoder();
			[[nodiscard]] bool open(const std::string &path, std::string *error);
			bool seek(double seconds); // the next frame starts exactly there
			const AVFrame *read(); // nothing at the end of the file or after an error
			bool failed() const; // the end came from an error and nothing was decoded

		private:
			struct Impl;
			std::unique_ptr<Impl> m_impl;
	};

	// decoded frames to interleaved stereo floats at one rate, lives across songs so equal formats join without a gap
	class Resampler
	{
		public:
			explicit Resampler(int rate);
			~Resampler();
			void convert(const AVFrame *in, std::vector<float> &out); // appends
			void finish(std::vector<float> &out); // appends what the filter still holds
			void reset();

		private:
			struct Impl;
			std::unique_ptr<Impl> m_impl;
	};
}
