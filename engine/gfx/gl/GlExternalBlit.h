// Copy a device render target into a framebuffer owned by someone else (GL / GLES / WebGL2): the WebXR layer
// framebuffer (roadmap xr-ar X9b). Destination is borrowed for the call. False when the device is not GL, the
// source is not a single-sampled RGBA8 render target, or no frame is active / a pass is open.
#pragma once
#include "engine/gfx/Gfx.h"

namespace aiverse::gfx {
bool blitGlColorToFramebuffer(Device& device, TextureHandle source, unsigned framebuffer, int x, int y, int width, int height);
}
