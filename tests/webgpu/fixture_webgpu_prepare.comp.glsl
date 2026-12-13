#version 450
layout(local_size_x=64) in;
// Every construct the WebGPU preparation rewrites (tools/webgpu/glsl_webgpu_spv.cpp).
layout(push_constant) uniform Params { uint count; float scale; } pc;
layout(std430, binding = 0) writeonly buffer Out { vec4 values[]; } outBuf;
layout(std430, binding = 1) readonly buffer In { vec4 values[]; } inBuf;
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= pc.count) return;
    vec4 v = inBuf.values[i] * pc.scale;
    float best = uintBitsToFloat(0x7f800000u);
    if (isnan(v.x) || any(isinf(v))) v = vec4(0.0);
    best = min(best, v.y);
    int hi, lo; imulExtended(int(i), -7, hi, lo);
    uint hu, lu; umulExtended(i, 3000000000u, hu, lu);
    uint carry; uint s = uaddCarry(lu, 4000000000u, carry);
    uint borrow; uint d = usubBorrow(s, hu, borrow);
    memoryBarrierBuffer();
    groupMemoryBarrier();
    outBuf.values[i] = vec4(v.x + best, float(hi + lo), float(carry + borrow), float(d));
}
