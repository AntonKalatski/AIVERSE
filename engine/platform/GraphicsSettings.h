// Which RHI backend the window starts with on Windows, Linux and Android (macOS / iOS: Metal), and on the
// web (WebGPU or WebGL2, see wantWebGPU).
//
//   game.json  "graphics": "vulkan"                                 // every platform that has it
//              "graphics": {"windows": "vulkan", "android": "gl"}   // per platform, others keep GL
//              "graphics": {"web": "webgl2"}                        // web: "webgpu" | "webgl2"
//   command line  --gfx vulkan|gl        environment  AIVERSE_GFX=vulkan|gl   (wins over both)
//
// GL is the default. A Vulkan request falls back to GL when the machine has no Vulkan driver.
#pragma once
#include <cstdlib>
#include <string>
#include <vector>
#include "Platform.h"
#include "engine/data/Json.h"

namespace aiverse::platform {

// "webgpu" / "webgl2" only mean something on the web; other platforms treat them as GL.
inline bool graphicsNameValid(const std::string& s) { return s == "gl" || s == "vulkan" || s == "webgpu" || s == "webgl2"; }

// Problems of a "graphics" value; empty = fine. Russian, for the editor.
inline std::vector<std::string> graphicsSettingsProblems(const Json& g) {
    std::vector<std::string> out;
    if (g.isNull()) return out;
    auto check = [&](const Json& v, const std::string& where) {
        if (!v.isString() || !graphicsNameValid(v.str())) out.push_back(where + "graphics: нужно \"gl\", \"vulkan\", \"webgpu\" или \"webgl2\"");
    };
    if (g.isObject()) { for (auto& [k, v] : g.members()) check(v, k + ": "); }
    else check(g, "");
    return out;
}

// game.json "graphics" -> cfg.graphics for `platform`; keeps a value set before (command line).
inline void applyGraphicsSettings(AppConfig& cfg, const Json& g, const std::string& platform) {
    if (!cfg.graphics.empty()) return;
    const Json& v = g.isObject() ? g[platform] : g;
    if (v.isString() && graphicsNameValid(v.str())) cfg.graphics = v.str();
}

// The backend to try first: AIVERSE_GFX, then cfg.graphics.
inline bool wantVulkan(const AppConfig& cfg) {
    if (const char* e = std::getenv("AIVERSE_GFX"); e && e[0]) return std::string(e) == "vulkan";
    return cfg.graphics == "vulkan";
}

// Web: game.json "graphics" -> "webgpu" asks for the WebGPU backend, "webgl2" (or "gl") keeps WebGL2.
// The page URL `?gfx=webgpu|webgl2` overrides it (PlatformWeb). Without either, builds that ship a WGSL
// pack (CMake AIVERSE_WEBGPU + AIVERSE_WEBGPU_PACK -> AIVERSE_WEBGPU_DEFAULT) start on WebGPU (stage W5
// of docs/webgpu.md), others on WebGL2. WebGPU falls back to WebGL2 when the browser has no adapter or
// device, when the pack is missing, and reloads on WebGL2 on a pack miss or a lost device.
#if defined(AIVERSE_WEBGPU_DEFAULT)
inline constexpr bool kWebGPUByDefault = true;
#else
inline constexpr bool kWebGPUByDefault = false;
#endif
inline bool wantWebGPU(const AppConfig& cfg, const std::string& urlOverride) {
    if (urlOverride == "webgpu") return true;
    if (urlOverride == "webgl2" || urlOverride == "webgl" || urlOverride == "gles" || urlOverride == "gl") return false;
    if (cfg.graphics == "webgpu") return true;
    if (cfg.graphics == "webgl2" || cfg.graphics == "gl") return false;
    return kWebGPUByDefault;
}

} // namespace aiverse::platform
