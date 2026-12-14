#pragma once
// Prelude of the GL backend's graphics shaders (GfxGL compileStart).
// GLSL ES gives sampler2D and samplerCube a default precision of lowp. Drivers that honour it
// (Mesa, mobile GPUs) then fetch depth and HDR colour at reduced precision: PRISMA's ambient
// occlusion reconstructed terraced ground from depth and drew bands on grazing terrain. Every
// sampler defaults to highp, as the GLES compute prelude (GlesComputeSource.h) already does.
namespace aiverse::gfx {
inline constexpr const char* kGlCoreShaderPrelude = "#version 330 core\n";
inline constexpr const char* kGlesShaderPrelude =
    "#version 300 es\nprecision highp float;\nprecision highp int;\n"
    "precision highp sampler2D;\nprecision highp samplerCube;\n";
} // namespace aiverse::gfx
