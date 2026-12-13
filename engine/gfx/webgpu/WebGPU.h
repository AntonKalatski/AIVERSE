// WebGPU RHI backend for the web build (docs/webgpu.md, feature webgpu-web).
//
// The browser creates adapters and devices asynchronously, so the factory takes a callback instead of
// returning a device. The callback runs once on the main thread, from a browser promise: with a device,
// or with nullptr and a reason, and then the caller falls back to WebGL2 (createGLDevice(GLES3)).
// The canvas only gets a "webgpu" context after the device exists, so a refusal before that point
// leaves the canvas free for WebGL2.
#pragma once
#include <functional>
#include <memory>
#include <string>

#include "engine/gfx/Gfx.h"

namespace aiverse::gfx {

using WebGPUDeviceReady = std::function<void(std::unique_ptr<Device> device, const std::string& error)>;

// canvasSelector: CSS selector of the canvas ("#canvas"). Returns false when the backend is not compiled in
// or navigator.gpu is missing; then `ready` is never called.
// adapterFilter (optional): sees the adapter's vendor / architecture / description and returns a non-empty
// reason to decline it; `ready` then gets nullptr and that reason (device policy, platform/GraphicsSettings.h).
using WebGPUAdapterFilter = std::function<std::string(const std::string& vendor, const std::string& architecture,
                                                      const std::string& description)>;
bool requestWebGPUDevice(const char* canvasSelector, WebGPUDeviceReady ready, WebGPUAdapterFilter adapterFilter = {});

// True after the device of this backend reported loss (GPU process reset, driver update, tab eviction).
// The platform recreates the device; resources of the lost device are gone.
bool webGPUDeviceLost(const Device& device);

// True once the device met a program its WGSL pack lacks (stale or partial pack). Outside record mode
// (?wgslrecord) the platform then reloads the page with ?gfx=webgl2 rather than draw without them.
bool webGPUWantsWebGL2(const Device& device);

// The WGSL pack (docs/webgpu.md, W3) is a file next to index.html, fetched only when WebGPU is asked for,
// in parallel with the adapter/device request; a pack preloaded at /shaders.wgslpack wins. Without a
// usable pack the request ends with nullptr (WebGL2), except in record mode.
constexpr const char* kWebGPUPackUrl = "shaders.wgslpack";

} // namespace aiverse::gfx
