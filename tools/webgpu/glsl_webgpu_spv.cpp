// Host tool (not shipped): final engine GLSL (Vulkan GLSL 4.50 as VkShaderCompiler produces it) ->
// SPIR-V prepared for Tint's WGSL writer. WebGPU web backend, stage W0 (docs/webgpu.md).
//
//   aiverse_glsl_webgpu_spv <vert|frag|comp> in.glsl out.spv
//
// The WebGPU preparation is a GLSL prelude plus two textual rewrites, never a change of shader bodies:
//   * isnan/isinf -> bit tests (WGSL cannot represent NaN/Inf, Tint rejects OpIsNan/OpIsInf);
//   * uaddCarry/usubBorrow -> compare-based carry (no OpIAddCarry/OpISubBorrow in WGSL);
//   * imulExtended/umulExtended -> 16-bit split emulation (no OpSMulExtended/OpUMulExtended in WGSL);
//   * memoryBarrier*() / groupMemoryBarrier() -> no-op (WGSL has no standalone memory barrier; the
//     following barrier() becomes workgroupBarrier/storageBarrier semantics in the backend);
//   * `writeonly` on storage buffer blocks dropped (WGSL storage buffers are read or read_write).
//   * `layout(push_constant) uniform` -> std430 read-only storage buffer at set 3, binding 0;
//   * uintBitsToFloat(0x7f800000u) (+Inf) -> 3.402823466e38 (WGSL constants must be finite).
// Image `writeonly` qualifiers stay (write-only storage textures exist in WGSL).
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace {
const char* kPrelude = R"GLSL(
#define AIVERSE_WEBGPU 1
bool aiverse_isnan(float x){uint u=floatBitsToUint(x);return (u&0x7f800000u)==0x7f800000u&&(u&0x007fffffu)!=0u;}
bvec2 aiverse_isnan(vec2 v){return bvec2(aiverse_isnan(v.x),aiverse_isnan(v.y));}
bvec3 aiverse_isnan(vec3 v){return bvec3(aiverse_isnan(v.x),aiverse_isnan(v.y),aiverse_isnan(v.z));}
bvec4 aiverse_isnan(vec4 v){return bvec4(aiverse_isnan(v.x),aiverse_isnan(v.y),aiverse_isnan(v.z),aiverse_isnan(v.w));}
bool aiverse_isinf(float x){return (floatBitsToUint(x)&0x7fffffffu)==0x7f800000u;}
bvec2 aiverse_isinf(vec2 v){return bvec2(aiverse_isinf(v.x),aiverse_isinf(v.y));}
bvec3 aiverse_isinf(vec3 v){return bvec3(aiverse_isinf(v.x),aiverse_isinf(v.y),aiverse_isinf(v.z));}
bvec4 aiverse_isinf(vec4 v){return bvec4(aiverse_isinf(v.x),aiverse_isinf(v.y),aiverse_isinf(v.z),aiverse_isinf(v.w));}
void aiverse_umulExtended(uint a,uint b,out uint hi,out uint lo){
 uint a0=a&0xffffu,a1=a>>16,b0=b&0xffffu,b1=b>>16;
 uint p00=a0*b0,p01=a0*b1,p10=a1*b0,p11=a1*b1;
 uint mid=(p00>>16)+(p01&0xffffu)+(p10&0xffffu);
 lo=(p00&0xffffu)|(mid<<16);
 hi=p11+(p01>>16)+(p10>>16)+(mid>>16);
}
void aiverse_imulExtended(int a,int b,out int hi,out int lo){
 uint uh,ul;aiverse_umulExtended(uint(a),uint(b),uh,ul);
 if(a<0)uh-=uint(b);
 if(b<0)uh-=uint(a);
 hi=int(uh);lo=int(ul);
}
uint aiverse_uaddCarry(uint a,uint b,out uint carry){uint s=a+b;carry=s<a?1u:0u;return s;}
uvec2 aiverse_uaddCarry(uvec2 a,uvec2 b,out uvec2 carry){uvec2 s=a+b;carry=uvec2(lessThan(s,a));return s;}
uint aiverse_usubBorrow(uint a,uint b,out uint borrow){borrow=a<b?1u:0u;return a-b;}
uvec2 aiverse_usubBorrow(uvec2 a,uvec2 b,out uvec2 borrow){borrow=uvec2(lessThan(a,b));return a-b;}
#define uaddCarry aiverse_uaddCarry
#define usubBorrow aiverse_usubBorrow
#define isnan aiverse_isnan
#define isinf aiverse_isinf
#define umulExtended aiverse_umulExtended
#define imulExtended aiverse_imulExtended
#define memoryBarrier()
#define memoryBarrierBuffer()
#define memoryBarrierShared()
#define memoryBarrierImage()
#define groupMemoryBarrier()
)GLSL";

std::string prepare(std::string src) {
    // Prelude goes after #version and any #extension lines.
    size_t at = 0;
    std::istringstream in(src);
    std::string line;
    size_t pos = 0;
    while (std::getline(in, line)) {
        const size_t next = pos + line.size() + 1;
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string::npos && (line.compare(first, 8, "#version") == 0 || line.compare(first, 10, "#extension") == 0))
            at = next;
        else if (first != std::string::npos && line[first] != '/' && line.compare(first, 7, "#define") != 0)
            break;
        pos = next;
    }
    if (at > src.size()) at = src.size();
    src.insert(at, kPrelude);
    src = std::regex_replace(src, std::regex(R"(\bwriteonly\b(?=[^;{}()]*\bbuffer\b))"), "");
    // Push constants have no core WebGPU equivalent: the block becomes a read-only storage buffer in
    // its own bind group 3 (std430 keeps the push-constant member offsets byte for byte).
    src = std::regex_replace(src, std::regex(R"(layout\s*\(\s*push_constant\s*\)\s*uniform\b)"),
                             "layout(std430, set = 3, binding = 0) readonly buffer");
    // A +Inf literal folds to a non-finite WGSL constant, which WGSL forbids: use the largest finite
    // float (same ordering against every finite value; used as a "nothing selected yet" sentinel).
    src = std::regex_replace(src, std::regex(R"(uintBitsToFloat\s*\(\s*0x7[fF]800000u?\s*\))"), "3.402823466e38");
    return src;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 4) { std::fprintf(stderr, "usage: %s <vert|frag|comp> in.glsl out.spv\n", argv[0]); return 2; }
    const std::string stageName = argv[1];
    const EShLanguage stage = stageName == "vert" ? EShLangVertex : stageName == "frag" ? EShLangFragment : EShLangCompute;
    std::ifstream f(argv[2], std::ios::binary);
    if (!f) { std::fprintf(stderr, "cannot read %s\n", argv[2]); return 2; }
    std::stringstream ss; ss << f.rdbuf();
    const std::string src = std::getenv("AIVERSE_WEBGPU_RAW") ? ss.str() : prepare(ss.str());
    glslang::InitializeProcess();
    glslang::TShader sh(stage);
    const char* p = src.c_str();
    sh.setStrings(&p, 1);
    sh.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    sh.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    sh.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    sh.setAutoMapLocations(true);
    const auto msgs = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
    if (!sh.parse(GetDefaultResources(), 450, false, msgs)) { std::fprintf(stderr, "error: glsl: %s\n", sh.getInfoLog()); return 1; }
    glslang::TProgram prog;
    prog.addShader(&sh);
    if (!prog.link(msgs)) { std::fprintf(stderr, "error: link: %s\n", prog.getInfoLog()); return 1; }
    // Auto-mapped locations are only assigned by mapIO (same as VkShaderCompiler::compileProgram).
    if (!prog.mapIO()) { std::fprintf(stderr, "error: io mapping: %s\n", prog.getInfoLog()); return 1; }
    std::vector<uint32_t> spv;
    glslang::SpvOptions opt;
    opt.disableOptimizer = true;
    opt.validate = false;
    glslang::GlslangToSpv(*prog.getIntermediate(stage), spv, &opt);
    if (spv.empty()) { std::fprintf(stderr, "error: empty SPIR-V\n"); return 1; }
    std::FILE* o = std::fopen(argv[3], "wb");
    if (!o) return 2;
    std::fwrite(spv.data(), 4, spv.size(), o);
    std::fclose(o);
    glslang::FinalizeProcess();
    return 0;
}
