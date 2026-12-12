// GPU twin of the VOCE speech renderer (renderSample in Speech.h): Vulkan / GLES 3.1 / Metal from one kernel body.
// One invocation per output sample; every sample reads only the control track (frame values, harmonic amplitudes,
// noise kernels), so the GPU evaluates them in parallel exactly as the CPU reference does one by one.
// Check: Tolerance (presentation audio, float mode): max abs error 2e-3 and PSNR >= 70 dB against renderSample over
// whole utterances for every voice preset. Differences come from float sin of the harmonic phase (computed in cycles
// and wrapped per harmonic on the GPU, double radians on the CPU) and float accumulation order; the noise hash is
// integer and identical. Fixture: tests/render/compute_gpu_speech_fixture.h. Switch CPU<->GPU only between lines
// (a new utterance is the safe point), never inside one.
#pragma once
#include "Speech.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <vector>

namespace aiverse::audio::speech {

struct alignas(16) GpuSpeechParams {
    std::array<uint32_t, 4> info{};    // frameSamples, harmonics, taps, seed
    std::array<uint32_t, 4> range{};   // first sample, sample count, frames, total samples
    std::array<float, 4> time{};       // 1 / sampleRate, frame seconds, 0, 0
};

// Per-frame values packed for the GPU: (phase0 / 2pi, f0a, f0b, noiseMod).
inline std::vector<float> gpuPackFrames(const ControlTrack& t) {
    std::vector<float> out(t.frames() * 4);
    for (size_t f = 0; f < t.frames(); ++f) {
        out[f * 4 + 0] = float(double(t.phase0[f]) / 6.283185307179586);
        out[f * 4 + 1] = t.f0a[f];
        out[f * 4 + 2] = t.f0b[f];
        out[f * 4 + 3] = t.noiseMod[f];
    }
    return out;
}

namespace gpu_speech_detail {
inline constexpr char kParams[] = "uvec4 info; uvec4 range; vec4 time;";
inline constexpr char kDecl[] = R"S(
uint spHash(uint x){
    x=x^(x>>16u);x=x*0x7feb352du;x=x^(x>>15u);x=x*0x846ca68bu;x=x^(x>>16u);
    return x;
}
float spUnit(uint x){return float(spHash(x)>>8u)*(1.0/8388608.0)-1.0;}
)S";
inline constexpr char kBody[] = R"S(
    if(i>=p.range.y)return;
    uint s=p.range.x+i;
    if(s>=p.range.w){outv[i]=0.0;return;}
    uint FS=p.info.x;uint K=p.info.y;uint TAPS=p.info.z;uint frames=p.range.z;
    uint f=min(s/FS,frames-1u);uint g=min(f+1u,frames-1u);
    float tau=float(s-f*FS)*p.time.x;float Tf=p.time.y;float w=tau/Tf;
    vec4 A=fr[f];vec4 B=fr[g];
    // fundamental phase in cycles (exact integral of the linear F0 inside the frame)
    float cyc=A.x+A.y*tau+(A.z-A.y)*tau*tau/(2.0*Tf);
    float voiced=0.0;
    for(uint k=0u;k<K;++k){
        float ha=harm[f*K+k];float hb=harm[g*K+k];
        float a=ha+(hb-ha)*w;
        if(a!=0.0){
            float c=float(k+1u)*cyc;
            c=c-floor(c);
            voiced=voiced+a*sin(6.283185307179586*c);
        }
    }
    float n=0.0;
    for(uint j=0u;j<TAPS;++j){
        float na=noise[f*TAPS+j];float nb=noise[g*TAPS+j];
        float h=na+(nb-na)*w;
        if(h!=0.0)n=n+h*spUnit(((s-j)*0x9E3779B1u)^p.info.w);
    }
    float m=A.w+(B.w-A.w)*w;
    float c1=cyc-floor(cyc);
    n=n*(1.0-m+m*(0.5+0.5*sin(6.283185307179586*c1)));
    outv[i]=voiced+n;
)S";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "fr"}, {"float", "harm"}, {"float", "noise"}, {"float", "outv", false}}, kParams, kDecl,
                                    kBody);
}
} // namespace gpu_speech_detail

class GpuSpeechRender {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_speech_detail::source(true), gpu_speech_detail::source(false), 4}}, "GPU speech render");
    }
    // Renders samples [first, first + count) of `t` into `out` (count floats). frames: gpuPackFrames(t) (frames*4 floats),
    // harm: t.harm, noise: t.noise. False = nothing encoded (use render() on the CPU).
    bool render(gfx::Device& d, const ControlTrack& t, gfx::BufferHandle frames, gfx::BufferHandle harm, gfx::BufferHandle noise,
                gfx::BufferHandle out, size_t first, size_t count) {
        if (!set_.ready(d) || !d.frameSerial() || !count || t.frames() == 0 || !spatial::gpuBuffersDistinct({frames, harm, noise, out}))
            return false;
        if (count > spatial::kMaxGpuQueryEntries || first + count > 0xffffffffull || t.samples > 0xffffffffull) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, frames, t.frames() * 16) || !bufferFits(d, harm, t.harm.size() * 4) || !bufferFits(d, noise, t.noise.size() * 4) ||
            !bufferFits(d, out, count * 4))
            return false;
        GpuSpeechParams p;
        p.info = {uint32_t(t.frameSamples), uint32_t(t.harmonics), uint32_t(t.taps), t.seed};
        p.range = {uint32_t(first), uint32_t(count), uint32_t(t.frames()), uint32_t(t.samples)};
        p.time = {1.0f / float(t.sampleRate), float(t.frameSamples) / float(t.sampleRate), 0, 0};
        return set_.encode(d, 0, {frames, harm, noise, out}, &p, sizeof p, uint32_t(count));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::audio::speech
