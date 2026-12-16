// Sound generation: GPU twin of the note renderer (NoteRender.h / NoteRenderMath.h), Vulkan / GLES 3.1 / Metal from
// one kernel body. One thread per output frame: it walks the notes of its 256-frame block in the CPU's CSR order and
// evaluates the same closed-form voice (phase, pitch drop, vibrato, ADSR, additive partials, hashed noise).
//
// Check: Tolerance (presentation audio, never simulation state). The integer parts (block lists, spans, noise hash)
// are bit-identical; the float parts differ only by the GPU math library (sin, cos, exp) and contraction. Stated
// bound, per stem before the mix gain: max |gpu - cpu| <= 2e-3 and PSNR >= 70 dB against the stem's peak (fixture
// tests/render/compute_gpu_audio_fixture.h; measured values are printed by the fixture and recorded in the handoff).
// Large scores are dispatched in chunks of at most kMaxGpuQueryEntries frames (`first`).
#pragma once
#include "NoteRenderMath.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <vector>

namespace aiverse::audio::gen {

struct alignas(16) GpuNote {
    std::array<uint32_t, 4> a{};   // start, gate, instrument, seed
    std::array<float, 3> b{};      // freq, velocity, pan
    uint32_t increment{};          // unsigned turns per frame, scaled by 2^32
};
static_assert(sizeof(GpuNote) == 32);

struct alignas(16) GpuNoteRenderParams {
    std::array<uint32_t, 4> info{};   // first frame of this dispatch, total frames, blocks, threads
    std::array<float, 4> values{};    // sample rate
};

// Everything the kernel reads, packed from a Score (identical integers to the CPU: noteSpan, bucketNotes).
struct GpuScorePack {
    std::vector<GpuNote> notes;
    std::vector<uint32_t> spans;
    std::vector<PackedInstrument> instruments;
    std::vector<uint32_t> offsets, blockNotes;
};
inline GpuScorePack gpuPackScore(const Score& s) {
    GpuScorePack p;
    p.notes.reserve(s.notes.size());
    p.spans.reserve(s.notes.size());
    for (const auto& n : s.notes) {
        GpuNote g;
        g.a = {n.start, n.gate, n.instrument, n.seed};
        g.b = {n.freq, n.velocity, n.pan};
        g.increment = math::phaseIncrement(n.freq, s.sampleRate);
        p.notes.push_back(g);
        p.spans.push_back(noteSpan(s, n));
    }
    for (const auto& in : s.instruments) p.instruments.push_back(packInstrument(in));
    NoteBlocks b = bucketNotes(s);
    p.offsets = std::move(b.offsets);
    p.blockNotes = std::move(b.notes);
    if (p.notes.empty()) { p.notes.push_back({}); p.spans.push_back(0); }      // buffers are never empty
    if (p.blockNotes.empty()) p.blockNotes.push_back(0);
    return p;
}

// Four contiguous vectors follow the three instrument parameter vectors.
static_assert(kMaxHarmonics == 16 && sizeof(PackedInstrument) == 7 * 16);

namespace gpu_note_render_detail {
inline constexpr char kDecl[] = R"S(
struct GNote { uvec4 a; float freq; float velocity; float pan; uint increment; };
struct GInst { vec4 adsr; vec4 motion; vec4 mix; vec4 amp0; vec4 amp1; vec4 amp2; vec4 amp3; };
float gnHash(uint seed,uint local){
    uint h=seed^(local*0x9E3779B9u);
    h^=h>>16u;h*=0x7FEB352Du;
    h^=h>>15u;h*=0x846CA68Bu;
    h^=h>>16u;
    return float(h>>8u)*(1.0/8388608.0)-1.0;
}
float gnEnv(GInst g,float t){
    float a=g.adsr.x;float d=g.adsr.y;float s=g.adsr.z;
    if(t<a)return t/a;
    if(t<a+d)return 1.0-(1.0-s)*((t-a)/d);
    return s;
}
float gnVoice(GInst g,uint local,uint gate,uint seed,float freq,float velocity,float sr,uint increment){
    float t=float(local)/sr;
    float gateT=float(gate)/sr;
    float env;
    if(t<gateT){
        env=gnEnv(g,t);
    }else{
        float rel=g.adsr.w>0.0?(t-gateT)/g.adsr.w:1.0;
        float k=max(0.0,1.0-rel);
        env=gnEnv(g,gateT)*k*k;
    }
    float cycles=float(local*increment)*(1.0/4294967296.0);
    if(g.motion.x>0.0)cycles+=freq*g.motion.x*g.motion.y*(1.0-exp(-t/g.motion.y));
    if(g.motion.z>0.0){
        float w=6.28318530718*g.motion.z;
        cycles+=freq*g.motion.w*(1.0-cos(w*t))/w;
    }
    float ph=cycles-floor(cycles);
    float tone=0.0;
    float step=g.mix.z;
    int count=int(g.mix.w);
    float nyquist=0.45*sr;
    for(int i=0;i<count;++i){
        float k=1.0+float(i)*step;
        if(k*freq>=nyquist)break;
        float q=k*ph;
        // Some GLES drivers read zero for dynamically indexed arrays inside a struct parameter.
        vec4 amps=i<4?g.amp0:(i<8?g.amp1:(i<12?g.amp2:g.amp3));
        tone+=amps[i%4]*sin(6.28318530718*(q-floor(q)));
    }
    float n=g.mix.x;
    float raw=n>0.0?(1.0-n)*tone+n*gnHash(seed,local):tone;
    return raw*env*velocity*g.mix.y;
}
)S";
inline constexpr char kBody[] = R"S(
    if(i>=p.info.w)return;
    uint f=p.info.x+i;
    if(f>=p.info.y)return;
    uint blk=f/256u;
    if(blk>=p.info.z){outp[f]=vec2(0.0,0.0);return;}
    float sr=p.values.x;
    float l=0.0;float r=0.0;
    uint b1=offsets[blk+1u];
    for(uint k=offsets[blk];k<b1;++k){
        uint idx=blockNotes[k];
        GNote n=notes[idx];
        if(f<n.a.x)continue;
        uint local=f-n.a.x;
        if(local>=spans[idx])continue;
        GInst ins=instruments[n.a.z];
        float v=gnVoice(ins,local,n.a.y,n.a.w,n.freq,n.velocity,sr,n.increment);
        l+=v*min(1.0,1.0-n.pan);
        r+=v*min(1.0,1.0+n.pan);
    }
    outp[f]=vec2(l,r);
)S";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal,
                                    {{"GNote", "notes"}, {"uint", "spans"}, {"GInst", "instruments"}, {"uint", "offsets"},
                                     {"uint", "blockNotes"}, {"vec2", "outp", false}},
                                    "uvec4 info; vec4 values;", kDecl, kBody);
}
} // namespace gpu_note_render_detail

static_assert(kNoteBlockFrames == 256, "the kernel divides by 256");

class GpuNoteRender {
    spatial::GpuKernelSet set_;
public:
    static constexpr uint32_t kBuffers = 6;
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, kBuffers); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_note_render_detail::source(true), gpu_note_render_detail::source(false), kBuffers}}, "GPU note render");
    }
    // Renders frames [first, first + count) of a score with `frames` frames into `out` (vec2 per frame, frames long).
    bool render(gfx::Device& d, gfx::BufferHandle notes, gfx::BufferHandle spans, gfx::BufferHandle instruments, gfx::BufferHandle offsets,
                gfx::BufferHandle blockNotes, gfx::BufferHandle out, uint32_t frames, uint32_t blocks, int sampleRate, uint32_t first, uint32_t count) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries || frames == 0 || frames > kMaxScoreFrames ||
            first >= frames || count > frames - first || sampleRate < 8000 || sampleRate > 96000 ||
            !spatial::gpuBuffersDistinct({notes, spans, instruments, offsets, blockNotes, out}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, out, size_t(frames) * 8) || !bufferFits(d, offsets, size_t(blocks + 1) * 4)) return false;
        GpuNoteRenderParams p;
        p.info = {first, frames, blocks, count};
        p.values = {float(sampleRate), 0, 0, 0};
        return set_.encode(d, 0, {notes, spans, instruments, offsets, blockNotes, out}, &p, sizeof p, count);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::audio::gen
