// Desktop Debug hot reload of project native modules (docs/livepatch.md, Stage 35). Loads a shared library built
// from the module's sources (aiverse_native_module_hot in CMake), checks the C ABI (NativeAbi.h) and offers the new
// code version to NativeModules under the library's SHA-256. Activation is a LivePatch Kind Logic edit of target
// code:<id> with payload {"code":"<sha256>"}; rollback is {"code":"static"} or the Session rollback.
//
// Not on iOS/Android; hosts enable it only in Debug builds (no executable code loading there; those use the next build or the
// Stage 36 hot relaunch). Web loads WebAssembly side modules only in the opt-in dynamic Debug flavour
// (livepatch-web-code, AIVERSE_NATIVE_HOT_RELOAD on Emscripten); there the module reaches the browser from the Agent
// Bridge by the hash the proposal names (stageNativeCode), since a browser has no build folder. Libraries come only from a folder the host chose (its own build output); packets carry
// only the content hash, never a path or code. Loaded libraries stay loaded for the life of the process: Lua
// functions, rollback and older code versions may still refer to them, so none is ever unloaded.
#pragma once
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include "Native.h"

namespace aiverse::game {

// Browsers refuse synchronous WebAssembly compilation above this size on the main thread (dlopen compiles synchronously).
inline constexpr std::size_t kNativeWebModuleMaxBytes = 8u << 20;

struct LoadedNativeCode {
    std::string id, sha256;
    uint32_t version = 0;
    std::shared_ptr<NativeModule> instance;   // the deleter keeps the library loaded
};

bool nativeHotReloadAvailable() noexcept;
// Loads `path` (copied first to a unique temporary name, so a rebuilt library at the same path loads again), checks
// the ABI and the module id. Refuses with *why on any mismatch.
std::optional<LoadedNativeCode> loadNativeCode(const std::string& path, const std::string& expectedId, std::string* why);
// Scans `folder` for libraries named <id>.* / lib<id>.* and offers every valid one to `modules`. Returns the hashes
// offered. The folder is host configuration (for example $BUILD/livepatch-modules), never a patch input.
std::vector<std::string> offerNativeCodeFolder(NativeModules& modules, const std::string& folder, const std::string& id,
                                               std::string* why);
// The host's module folder: environment AIVERSE_LIVEPATCH_MODULES, default livepatch-modules (working folder; on Web the
// in-memory file system).
std::string nativeCodeFolder();
// Web: writes module bytes fetched from the Agent Bridge into `folder` as <id>.<sha16>.<ext> after checking that their
// SHA-256 equals `sha256` (the hash the authenticated proposal names) and the size limit. Loading still goes through
// offerNativeCodeFolder / loadNativeCode with every ABI check.
bool stageNativeCode(const std::string& folder, const std::string& id, const std::string& sha256,
                     const std::string& bytes, std::string* why);

} // namespace aiverse::game
