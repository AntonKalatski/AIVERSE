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
// WebGPU asked for by name (URL or game.json), not by the build default: then no device policy applies.
inline bool webGPUAskedExplicitly(const AppConfig& cfg, const std::string& urlOverride) {
    if (!urlOverride.empty()) return urlOverride == "webgpu";
    return cfg.graphics == "webgpu";
}
// Device policy of the default (auto) choice: GPUs where the WebGPU path measured slower than WebGL2 start on
// WebGL2. Adreno 6xx and older (Samsung A05s, Chrome 158: match 35.8 fps on WebGPU vs 59.9 on WebGL2, the
// screen pass fragment work, docs/webgpu.md "Device policy"). Adapter info strings as the browser gives them
// (GPUAdapterInfo vendor / architecture / description, lower case in Chrome). Returns the reason or "".
inline std::string webGPUAutoPrefersWebGL2(std::string vendor, std::string arch, std::string desc) {
    for (std::string* s : {&vendor, &arch, &desc})
        for (char& c : *s) c = char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    const bool adreno = vendor.find("qualcomm") != std::string::npos || arch.find("adreno") != std::string::npos ||
                        desc.find("adreno") != std::string::npos;
    if (!adreno) return "";
    // "adreno-7xx", "adreno 830" ...: newer generations are not measured yet and keep WebGPU.
    const std::string& name = arch.find("adreno") != std::string::npos ? arch : desc;
    // First digit after "adreno" ("adreno-6xx", "adreno (tm) 610", "adreno 830") is the generation.
    // Laptop Adreno X1 ("adreno x1-85") is not the phone class.
    if (name.find("adreno x") != std::string::npos || name.find("adreno-x") != std::string::npos) return "";
    if (const size_t at = name.find("adreno"); at != std::string::npos)
        for (size_t i = at + 6; i < name.size() && i < at + 14; ++i)
            if (name[i] >= '0' && name[i] <= '9') { if (name[i] >= '7') return ""; break; }
    return "Adreno 6xx or older: WebGL2 is faster here";
}

} // namespace aiverse::platform
