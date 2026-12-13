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
bool requestWebGPUDevice(const char* canvasSelector, WebGPUDeviceReady ready);

// True after the device of this backend reported loss (GPU process reset, driver update, tab eviction).
// The platform recreates the device; resources of the lost device are gone.
bool webGPUDeviceLost(const Device& device);

} // namespace aiverse::gfx
