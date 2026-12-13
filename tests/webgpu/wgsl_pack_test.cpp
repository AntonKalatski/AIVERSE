// CPU test of the WebGPU backend's WGSL pack reader and binding parser (engine/gfx/webgpu/WgslPack.h).
#include "engine/gfx/webgpu/WgslPack.h"

#include <cstdio>
#include <string>

using namespace aiverse::gfx::webgpu;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    // Shape of Tint's output for an engine fragment program (U0 block, sampler2D tex0, sampler2DShadow tex1).
    const std::string frag = R"(struct U0 { u_tint : vec4f, }
@group(0) @binding(0) var<uniform> x_12 : U0;
@group(0) @binding(8) var tex0 : texture_2d<f32>;
@group(1) @binding(8) var tex0_sampler : sampler;
@group(0) @binding(9) var tex1 : texture_depth_2d;
@group(1) @binding(9) var tex1_sampler : sampler_comparison;
@group(0) @binding(10) var tex2 : texture_cube<f32>;
@group(0) @binding(11) var tex3 : texture_2d<u32>;
@group(0) @binding(0) var img : texture_storage_2d<rgba8unorm, write>;
@group(0) @binding(12) var<storage, read_write> buf : array<u32>;
@group(0) @binding(13) var<storage, read> ro : array<u32>;
@fragment fn main() {}
)";
    const auto b = parseWgslBindings(frag);
    CHECK(b.size() == 10);
    if (b.size() == 10) {
        CHECK(b[0].kind == WgslBinding::Kind::Uniform && b[0].group == 0 && b[0].binding == 0);
        CHECK(b[1].kind == WgslBinding::Kind::Texture && b[1].binding == 8 && b[1].dim == WgslBinding::Dim::D2);
        CHECK(b[2].kind == WgslBinding::Kind::Sampler && b[2].group == 1 && b[2].binding == 8);
        CHECK(b[3].kind == WgslBinding::Kind::DepthTexture && b[3].binding == 9);
        CHECK(b[4].kind == WgslBinding::Kind::ComparisonSampler && b[4].group == 1);
        CHECK(b[5].kind == WgslBinding::Kind::Texture && b[5].dim == WgslBinding::Dim::Cube);
        CHECK(b[6].sample == WgslBinding::Sample::Uint);
        CHECK(b[7].kind == WgslBinding::Kind::StorageTexture && b[7].storageFormat == "rgba8unorm" && b[7].access == "write");
        CHECK(b[8].kind == WgslBinding::Kind::Storage);
        CHECK(b[9].kind == WgslBinding::Kind::ReadOnlyStorage);
    }

    std::string pack = "AIVERSE-WGSL 1\n";
    pack += "P 00000000000000ab 00000000000000cd 3 4\nVVVFFFF";
    pack += "C 0000000000000001 2\nCC";
    WgslPack p;
    CHECK(p.parse(pack));
    CHECK(p.programCount() == 1 && p.computeCount() == 1);
    WgslProgramSource prog;
    CHECK(p.program(0xab, 0xcd, prog) && prog.vertex() == "VVV" && prog.fragment() == "FFFF");
    CHECK(!p.program(0xcd, 0xab, prog));
    CHECK(p.compute(1) && *p.compute(1) == "CC");
    CHECK(!p.parse("AIVERSE-WGSL 1\nP 1 2 100 100\nshort"));   // truncated record
    CHECK(p.programCount() == 0);
    CHECK(!p.parse("not a pack"));
    // Format 2: shared stage modules referenced by number.
    std::string v2 = "AIVERSE-WGSL 2\n";
    v2 += "M 3\nVVV"; v2 += "M 2\nF1"; v2 += "M 2\nF2"; v2 += "M 2\nCC";
    v2 += "P 00000000000000ab 00000000000000c1 0 1\n";
    v2 += "P 00000000000000ab 00000000000000c2 0 2\n";
    v2 += "C 0000000000000007 3\n";
    CHECK(p.parse(v2));
    CHECK(p.programCount() == 2 && p.computeCount() == 1 && p.moduleCount() == 4);
    WgslProgramSource pa, pb;
    CHECK(p.program(0xab, 0xc1, pa) && p.program(0xab, 0xc2, pb));
    CHECK(pa.vertexText == pb.vertexText && pa.fragment() == "F1" && pb.fragment() == "F2");
    CHECK(p.compute(7) && *p.compute(7) == "CC");
    CHECK(!p.parse("AIVERSE-WGSL 2\nM 1\nVP 1 2 0 5\n"));       // module number out of range
    CHECK(!p.parse("AIVERSE-WGSL 2\nP 1 2 0 0\n"));           // program before any module
    if (g_fail) return 1;
    std::printf("wgsl_pack: ok\n");
    return 0;
}
