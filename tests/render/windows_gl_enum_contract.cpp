// Windows SDK gl.h exposes OpenGL 1.1 constants only. Our loaded GL 3.3
// backend must have the fragment texture-unit query available on both compilers.
#include "engine/gfx/gl/GLApi.h"
#if !defined(_WIN32) || !defined(AIVERSE_GL_LOADER)
#error This contract must exercise the Windows GL loader
#endif
static_assert(GL_MAX_TEXTURE_IMAGE_UNITS == 0x8872);
int main() { return 0; }
