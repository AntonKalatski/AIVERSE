#pragma once
// Web graphics backend of a project (docs/webgpu.md, W7): game.json "graphics" for the web and the project's
// WGSL pack. Shared by aiversebuild (CMake variables of the web build), the editor op web_graphics (MCP) and
// Studio's Build window, so all three read the same rules.
//
//   game.json  "graphics": {"web": "webgpu" | "webgl2"}   (no "web" key = auto)
//   pack       <project>/webgpu/shaders.wgslpack          (tools/webgpu/record_pack.sh on this project's build)
//
// auto: WebGPU when the project ships a pack, WebGL2 otherwise. webgpu without a pack still builds the WebGPU
// backend, but the page falls back to WebGL2 until a pack is recorded. webgl2: no WebGPU code in the build.
#include "engine/data/Json.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

namespace aiverse::build {

inline constexpr const char* kWebGpuPackPath = "webgpu/shaders.wgslpack";

// "auto", "webgpu" or "webgl2". A string "graphics" names desktop backends ("gl"/"vulkan"): auto on the web.
inline std::string webGraphicsMode(const Json& game) {
    const Json& g = game["graphics"];
    const Json& v = g.isObject() ? g["web"] : g;
    if (v.isString() && (v.str() == "webgpu" || v.str() == "webgl2")) return v.str();
    return "auto";
}

struct WebGraphicsPlan {
    std::string mode;                 // as webGraphicsMode
    bool webgpu = false;              // compile the WebGPU backend (CMake AIVERSE_WEBGPU)
    std::filesystem::path pack;       // pack to ship (empty: none)
    uintmax_t packBytes = 0;
    std::string note;                 // one line for the build log / Studio
    std::string cmakeVars() const {
        std::string out = std::string(" -DAIVERSE_WEBGPU=") + (webgpu ? "ON" : "OFF");
        out += " -DAIVERSE_WEBGPU_PACK=" + (pack.empty() ? std::string() : "\"" + pack.generic_string() + "\"");
        return out;
    }
};

inline WebGraphicsPlan webGraphicsPlan(const Json& game, const std::filesystem::path& project) {
    WebGraphicsPlan p;
    p.mode = webGraphicsMode(game);
    std::error_code ec;
    const std::filesystem::path pack = project / kWebGpuPackPath;
    const bool hasPack = std::filesystem::is_regular_file(pack, ec) && std::filesystem::file_size(pack, ec) > 0;
    if (hasPack) p.packBytes = std::filesystem::file_size(pack, ec);
    if (p.mode == "webgl2") { p.note = "WebGL2 (game.json graphics.web)"; return p; }
    if (hasPack) {
        p.webgpu = true; p.pack = pack;
        p.note = "WebGPU by default, WebGL2 fallback (pack " + std::string(kWebGpuPackPath) + ")";
    } else if (p.mode == "webgpu") {
        p.webgpu = true;
        p.note = "WebGPU asked, but no " + std::string(kWebGpuPackPath) + ": players get WebGL2 until it is recorded (tools/webgpu/record_pack.sh)";
    } else {
        p.note = "WebGL2 (no WebGPU pack in the project)";
    }
    return p;
}

// game.json "graphics" with the web entry set to `mode` ("auto" removes it). A string value (one backend for
// every platform) becomes per-platform entries so desktop and Android keep it.
inline Json withWebGraphicsMode(const Json& game, const std::string& mode) {
    Json g = game["graphics"];
    if (g.isString()) {
        const std::string all = g.str();
        g = Json::object();
        if (all == "vulkan" || all == "gl")
            for (const char* t : {"windows", "linux", "android"}) g.set(t, Json::string(all));
    } else if (!g.isObject()) {
        g = Json::object();
    }
    if (mode == "auto") g.erase("web");
    else g.set("web", Json::string(mode));
    return g;
}

} // namespace aiverse::build
