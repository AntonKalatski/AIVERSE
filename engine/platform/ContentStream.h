#pragma once
#include "engine/pack/Pack.h"

namespace aiverse::platform {

// Optional seekable source for loose files. If absent use readContentFile,
// which handles packs, overlays, protected builds and platform assets.
std::unique_ptr<pack::Source> openLooseContent(const std::string& relativePath);

} // namespace aiverse::platform
