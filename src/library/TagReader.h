#pragma once

#include "core/Util.h"
#include "library/Model.h"
#include <optional>
#include <string>

namespace mp
{
	bool isAudioFile(std::string_view name); // by extension
	[[nodiscard]] std::optional<Tags> readTags(const std::string &path); // nothing when the file has no readable audio
	Bytes readEmbeddedCover(const std::string &path);
}
