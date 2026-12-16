// One public API version for every surface a game, plugin or agent programs against (build/api-version-policy,
// docs/api-versioning.md): the native module ABI, Lua, MCP operations, Studio plugins and the project format.
// The major follows the engine major and changes only in a major release; the minor grows when something is
// added. A surface never carries its own independent number: it reports this one (MCP serverInfo.apiVersion,
// studio.apiVersion, aiversebuild --version, the project file's "format").
#pragma once
#include <cstdint>

namespace aiverse {

inline constexpr int kApiVersionMajor = 5;
inline constexpr int kApiVersionMinor = 0;
// Comparable single number: major * 100 + minor (5.0 -> 500, 5.1 -> 501).
inline constexpr int kApiVersion = kApiVersionMajor * 100 + kApiVersionMinor;
inline constexpr const char* kApiVersionString = "5.0";

// Oldest API major whose projects this engine still opens after `aiversebuild migrate` (docs/api-versioning.md:
// a major reads the previous major's projects only through the migration).
inline constexpr int kApiOldestMigratableMajor = 4;

// True when code written against `major.minor` runs on this engine without changes: same major, and the
// engine's minor is the same or newer (minors only add).
constexpr bool apiCompatible(int major, int minor) {
    return major == kApiVersionMajor && minor >= 0 && minor <= kApiVersionMinor;
}

} // namespace aiverse
