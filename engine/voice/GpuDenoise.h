// GPU twin `voice.denoise` (Vulkan, GLES 3.1, Metal from one body) of the noise suppressor's per-bin update
// denoiseBinUpdate() (VoiceDsp.h): minimum-statistics noise tracking plus the decision-directed Wiener gain.
//
// One thread owns one (stream, bin) pair and runs `hops` consecutive hops of it in order, so the recursive state
// (noise floor, smoothed power, previous gain and a posteriori SNR) stays on the thread exactly as on the CPU. The
// FFTs stay outside: the caller supplies |X|^2 per hop (scaled as NoiseSuppressor does) and applies the returned gains.
// Use: batches of many streams at once (a server-side or offline cleanup of recordings, Studio previews of the
// suppressor on clips, a relay that denoises for listeners). The client's own microphone stays on the CPU path:
// one speaker is 513 bins per 32 ms hop, far below the cost of a GPU round trip.
//
// Check: Tolerance (float, presentation only, never in the simulation). The floor gain 10^(-strengthDb/20) is computed
// on the host with the same float pow as the CPU, the kernel uses only + * / min max. Stated bound, checked by
// tests/render/compute_gpu_voice_fixture.h after 64 hops on mixed noise/speech powers: max |gain error| <= 1e-4 and
// max relative state error <= 1e-3 (division is correctly rounded on lavapipe; Metal/mobile may differ by ulps).
#pragma once
#include "VoiceDsp.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::voice {

// State of one bin as a vec4: noise, smoothed, prevGain, prevGamma (same order as DenoiseBin).
struct GpuDenoiseState {
    float noise = 1.f, smoothed = 1.f, prevGain = 1.f, prevGamma = 1.f;
};
static_assert(sizeof(GpuDenoiseState) == 16);

struct alignas(16) GpuDenoiseParams {
    std::array<float, 4> shape{};    // floorGain, alphaDD, powerSmooth, noiseRise
    std::array<float, 4> shape2{};   // bias
    std::array<uint32_t, 4> info{};  // count (stream*bins), hops
};

inline std::optional<GpuDenoiseParams> gpuDenoiseParams(const DenoiseParams& p, uint32_t count, uint32_t hops) {
    if (!count || !hops || count > spatial::kMaxGpuQueryEntries || uint64_t(count) * hops > (uint64_t(1) << 28))
        return std::nullopt;
    if (!(p.strengthDb >= 0.f) || !(p.alphaDD >= 0.f && p.alphaDD <= 1.f) ||
        !(p.powerSmooth >= 0.f && p.powerSmooth <= 1.f) || !(p.noiseRise >= 1.f) || !(p.bias > 0.f))
        return std::nullopt;
    GpuDenoiseParams g{};
    g.shape = {std::pow(10.f, -p.strengthDb / 20.f), p.alphaDD, p.powerSmooth, p.noiseRise};
    g.shape2 = {p.bias, 0.f, 0.f, 0.f};
    g.info = {count, hops, 0u, 0u};
    return g;
}

inline GpuDenoiseState toGpuState(const DenoiseBin& b) { return {b.noise, b.smoothed, b.prevGain, b.prevGamma}; }
inline DenoiseBin fromGpuState(const GpuDenoiseState& s) { return {s.noise, s.smoothed, s.prevGain, s.prevGamma}; }

// CPU reference with the GPU layout: power[h*count+i], gains written the same way, state updated in place.
inline void denoiseBatchReference(std::vector<GpuDenoiseState>& state, const std::vector<float>& power,
                                  std::vector<float>& gain, uint32_t hops, const DenoiseParams& p) {
    const size_t n = state.size();
    gain.assign(n * hops, 0.f);
    for (size_t i = 0; i < n; ++i) {
        DenoiseBin b = fromGpuState(state[i]);
        for (uint32_t h = 0; h < hops; ++h) gain[h * n + i] = denoiseBinUpdate(b, power[h * n + i], p);
        state[i] = toGpuState(b);
    }
}

namespace gpu_denoise_detail {
inline constexpr char kParams[] = "vec4 shape; vec4 shape2; uvec4 info;";
// Same operation order as denoiseBinUpdate(); std::max/min map to max/min.
inline constexpr char kBody[] = R"S(
    uint n=p.info.x;
    if(i>=n)return;
    vec4 s=st[i];
    float noise=s.x,smoothed=s.y,prevGain=s.z,prevGamma=s.w;
    for(uint h=0u;h<p.info.y;++h){
        float power=pw[h*n+i];
        smoothed=p.shape.z*smoothed+(1.0-p.shape.z)*power;
        if(smoothed<noise)noise=smoothed; else noise=noise*p.shape.w;
        float nz=max(noise*p.shape2.x,1e-12);
        float gamma=min(power/nz,1e4);
        float xi=p.shape.y*prevGain*prevGain*prevGamma+(1.0-p.shape.y)*max(gamma-1.0,0.0);
        float g=max(xi/(1.0+xi),p.shape.x);
        prevGain=g;prevGamma=gamma;
        gn[h*n+i]=g;
    }
    st[i]=vec4(noise,smoothed,prevGain,prevGamma);
)S";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "st", false}, {"float", "pw"}, {"float", "gn", false}}, kParams, "",
                                    kBody);
}
} // namespace gpu_denoise_detail

// state: GpuDenoiseState per (stream, bin), read and written; power: count*hops floats; gain: count*hops floats.
class GpuDenoise {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_denoise_detail::source(true), gpu_denoise_detail::source(false), 3}},
                               "GPU voice denoise");
    }
    bool dispatch(gfx::Device& d, gfx::BufferHandle state, gfx::BufferHandle power, gfx::BufferHandle gain,
                  const GpuDenoiseParams& p) {
        const uint32_t n = p.info[0], hops = p.info[1];
        if (!set_.ready(d) || !d.frameSerial() || !n || !hops || n > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({state, power, gain})) return false;
        using spatial::gpu_query_detail::bufferFits;
        const size_t cells = size_t(n) * hops * 4;
        if (!bufferFits(d, state, size_t(n) * 16) || !bufferFits(d, power, cells) || !bufferFits(d, gain, cells))
            return false;
        return set_.encode(d, 0, {state, power, gain}, &p, sizeof p, n);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::voice
