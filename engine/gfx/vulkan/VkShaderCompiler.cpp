#include <algorithm>
#include <cstdlib>
#include "VkShaderCompiler.h"
#include "VkGlslText.h"
#ifndef ENABLE_OPT
#define ENABLE_OPT 0
#endif

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include <cctype>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace aiverse::gfx::vk {
namespace {

std::once_flag g_init;
std::mutex g_mutex;
std::unordered_map<uint64_t, std::shared_ptr<SpirvProgram>> g_cache;

uint64_t fnv(const std::string& a, const std::string& b, bool linear) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const std::string& s) { for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; } h ^= 0xff; h *= 1099511628211ull; };
    mix(a); mix(b); h ^= linear ? 1 : 2;
    return h;
}

} // namespace


// AIVERSE_SHADER_CORPUS_DIR=<dir>: every GLSL program this compiler builds is written there
// as <fnv>.<stage>.glsl + <fnv>.<stage>.spv (stage = vert, frag, comp, rq). Offline input
// of the WGSL translator (tools/webgpu/wgsl_corpus.py, WebGPU web backend, docs/webgpu.md).
// Off unless the variable is set; costs one getenv per process.
void dumpCorpus(const std::string& glsl, const char* stage, const std::vector<uint32_t>& spirv) {
    static const char* dir = std::getenv("AIVERSE_SHADER_CORPUS_DIR");
    if (!dir || !*dir || spirv.empty()) return;
    const uint64_t h = glslTextHash(glsl);
    char base[1100];
    std::snprintf(base, sizeof base, "%s/%016llx.%s", dir, static_cast<unsigned long long>(h), stage);
    if (std::FILE* f = std::fopen((std::string(base) + ".glsl").c_str(), "wb")) { std::fwrite(glsl.data(), 1, glsl.size(), f); std::fclose(f); }
    if (std::FILE* f = std::fopen((std::string(base) + ".spv").c_str(), "wb")) { std::fwrite(spirv.data(), 4, spirv.size(), f); std::fclose(f); }
}

// AIVERSE_VK_SPV_DIR=<dir> (experiment): every program's SPIR-V is written there as
// <key>.vert.spv / <key>.frag.spv; when <key>.vert.opt.spv and <key>.frag.opt.spv exist
// (e.g. made offline with spirv-opt -O) they are used instead.
// Graphics programs also leave an empty <vertex fnv>-<fragment fnv>.pair marker: the WGSL translator links
// the two stages of each pair so varying locations match (tools/webgpu/wgsl_corpus.py).
void dumpCorpusPair(const std::string& vs, const std::string& fs) {
    static const char* dir = std::getenv("AIVERSE_SHADER_CORPUS_DIR");
    if (!dir || !*dir) return;
    char path[1100];
    std::snprintf(path, sizeof path, "%s/%016llx-%016llx.pair", dir, static_cast<unsigned long long>(glslTextHash(vs)),
                  static_cast<unsigned long long>(glslTextHash(fs)));
    if (std::FILE* f = std::fopen(path, "wb")) std::fclose(f);
}

void exchangeSpirv(uint64_t key, SpirvProgram& p) {
    static const char* dir = std::getenv("AIVERSE_VK_SPV_DIR");
    if (!dir || !*dir) return;
    char base[1024];
    std::snprintf(base, sizeof base, "%s/%016llx", dir, static_cast<unsigned long long>(key));
    auto read = [](const std::string& path, std::vector<uint32_t>& out) {
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::vector<uint32_t> words;
        uint32_t w;
        while (std::fread(&w, 4, 1, f) == 1) words.push_back(w);
        std::fclose(f);
        if (words.size() < 5 || words[0] != 0x07230203u) return false;
        out = std::move(words);
        return true;
    };
    auto write = [](const std::string& path, const std::vector<uint32_t>& words) {
        if (std::FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(words.data(), 4, words.size(), f); std::fclose(f); }
    };
    std::vector<uint32_t> v, f;
    if (read(std::string(base) + ".vert.opt.spv", v) && read(std::string(base) + ".frag.opt.spv", f)) {
        std::fprintf(stderr, "[vk-spv] %016llx: optimized SPIR-V (%zu+%zu words, was %zu+%zu)\n",
                     static_cast<unsigned long long>(key), v.size(), f.size(), p.vertex.size(), p.fragment.size());
        p.vertex = std::move(v);
        p.fragment = std::move(f);
        return;
    }
    write(std::string(base) + ".vert.spv", p.vertex);
    write(std::string(base) + ".frag.spv", p.fragment);
}

// ---- on-disk program cache ----
constexpr uint32_t kSpirvCacheVersion = 1;
std::string g_cacheDir;
std::string shaderTranslatorBuildId() {
    const char* stamp = __DATE__ " " __TIME__;
    uint64_t h = 1469598103934665603ull;
    for (const char* c = stamp; *c; ++c) { h ^= uint8_t(*c); h *= 1099511628211ull; }
    h ^= kSpirvCacheVersion;
    char out[20];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}
void setShaderCacheDir(const std::string& dir) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_cacheDir = dir;
    if (!dir.empty()) { std::error_code ec; std::filesystem::create_directories(dir, ec); }
}
namespace {
std::string cachePath(uint64_t key, bool optimized) {
    if (g_cacheDir.empty()) return {};
    char name[64];
    std::snprintf(name, sizeof name, "/%016llx-%u%s.spvc", static_cast<unsigned long long>(key), kSpirvCacheVersion, optimized ? "o" : "");
    return g_cacheDir + name;
}
// Layout: magic, vertex words, fragment words, shadowSlots, then the words.
bool loadCached(const std::string& path, SpirvProgram& p) {
    if (path.empty()) return false;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint32_t h[4] = {};
    bool ok = std::fread(h, 4, 4, f) == 4 && h[0] == 0x41565350u && h[1] > 4 && h[2] > 4 && h[1] < (1u << 24) && h[2] < (1u << 24);
    if (ok) {
        p.vertex.resize(h[1]); p.fragment.resize(h[2]); p.shadowSlots = h[3];
        ok = std::fread(p.vertex.data(), 4, h[1], f) == h[1] && std::fread(p.fragment.data(), 4, h[2], f) == h[2] &&
             p.vertex[0] == 0x07230203u && p.fragment[0] == 0x07230203u;
    }
    std::fclose(f);
    if (!ok) { p = SpirvProgram{}; }
    return ok;
}
void storeCached(const std::string& path, const SpirvProgram& p) {
    if (path.empty() || !p.error.empty()) return;
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    const uint32_t h[4] = {0x41565350u, uint32_t(p.vertex.size()), uint32_t(p.fragment.size()), p.shadowSlots};
    bool ok = std::fwrite(h, 4, 4, f) == 4 && std::fwrite(p.vertex.data(), 4, p.vertex.size(), f) == p.vertex.size() &&
              std::fwrite(p.fragment.data(), 4, p.fragment.size(), f) == p.fragment.size();
    ok = std::fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok) std::filesystem::rename(tmp, path, ec);
    if (!ok || ec) std::filesystem::remove(tmp, ec);
}
}

bool compileProgram(const std::string& vertexBody, const std::string& fragmentBody, bool linearTarget, SpirvProgram& out) {
    const uint64_t key = fnv(vertexBody, fragmentBody, linearTarget);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (auto it = g_cache.find(key); it != g_cache.end()) { out = *it->second; return out.error.empty(); }
    static const bool optimize = [] { const char* e = std::getenv("AIVERSE_VK_SPV_OPT"); return ENABLE_OPT && !(e && e[0] == '0'); }();
    // Corpus recording must see every program, so it bypasses the disk cache like the SPIR-V exchange.
    const std::string cached = std::getenv("AIVERSE_VK_SPV_DIR") || std::getenv("AIVERSE_SHADER_CORPUS_DIR") ? std::string() : cachePath(key, optimize);
    if (SpirvProgram hit; loadCached(cached, hit)) {
        g_cache.emplace(key, std::make_shared<SpirvProgram>(hit));
        out = std::move(hit);
        return true;
    }
    std::call_once(g_init, [] { glslang::InitializeProcess(); });

    uint32_t shadow = 0;
    const std::string vs = translateGlsl(vertexBody, true, linearTarget, &shadow), fs = translateGlsl(fragmentBody, false, linearTarget, &shadow);
    const EShMessages msgs = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
    glslang::TShader vsh(EShLangVertex), fsh(EShLangFragment);
    auto setup = [&](glslang::TShader& sh, const std::string& src, EShLanguage stage) {
        const char* p = src.c_str();
        sh.setStrings(&p, 1);
        sh.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
        sh.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
        sh.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
        sh.setAutoMapLocations(true);
        return sh.parse(GetDefaultResources(), 450, false, msgs);
    };
    SpirvProgram result;
    result.shadowSlots = shadow;
    if (!setup(vsh, vs, EShLangVertex)) result.error = std::string("vertex shader: ") + vsh.getInfoLog();
    else if (!setup(fsh, fs, EShLangFragment)) result.error = std::string("fragment shader: ") + fsh.getInfoLog();
    else {
        glslang::TProgram program;
        program.addShader(&vsh);
        program.addShader(&fsh);
        if (!program.link(msgs)) result.error = std::string("link: ") + program.getInfoLog();
        else {
            // varyings get matching locations by name across the two stages (the default mapper numbers each stage alone)
            std::unique_ptr<glslang::TIoMapper> mapper(glslang::GetGlslIoMapper());
            std::unique_ptr<glslang::TIoMapResolver> resolver(program.getGlslIoResolver(EShLangVertex));
            if (!program.mapIO(resolver.get(), mapper.get())) result.error = std::string("io mapping: ") + program.getInfoLog();
        }
        if (result.error.empty()) {
            glslang::SpvOptions opt;
            // SPIRV-Tools performance passes when built in (ENABLE_OPT, AIVERSE_SPIRV_OPT);
            // AIVERSE_VK_SPV_OPT=0 turns them off at run time for comparisons.
            opt.disableOptimizer = !optimize;
            opt.optimizePerformance = !opt.disableOptimizer;
            opt.validate = false;
            glslang::GlslangToSpv(*program.getIntermediate(EShLangVertex), result.vertex, &opt);
            glslang::GlslangToSpv(*program.getIntermediate(EShLangFragment), result.fragment, &opt);
            dumpCorpus(vs, "vert", result.vertex);
            dumpCorpus(fs, "frag", result.fragment);
            dumpCorpusPair(vs, fs);
            exchangeSpirv(key, result);
        }
    }
    storeCached(cached, result);
    g_cache.emplace(key, std::make_shared<SpirvProgram>(result));
    out = std::move(result);
    return out.error.empty();
}

namespace {
bool compileComputeBody(const std::string& glslBody, std::vector<uint32_t>& spirv,
                        std::string& error, bool rayQuery);
}
bool compileComputeProgram(const std::string& glslBody,
                           std::vector<uint32_t>& spirv,std::string& error) {
    return compileComputeBody(glslBody,spirv,error,false);
}
bool compileRayQueryComputeProgram(const std::string& glslBody,
                                   std::vector<uint32_t>& spirv,std::string& error) {
    return compileComputeBody(glslBody,spirv,error,true);
}
namespace {
bool compileComputeBody(const std::string& glslBody, std::vector<uint32_t>& spirv,
                        std::string& error, bool rayQuery) {
    spirv.clear();error.clear();
    if (glslBody.empty() || glslBody.size() > (size_t(1)<<20)) {
        error="compute shader source empty or exceeds 1MiB limit";
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    std::call_once(g_init, [] { glslang::InitializeProcess(); });
    std::string source="#version 460\n#define AIVERSE_VULKAN 1\n";
    if (!rayQuery) source="#version 450\n#define AIVERSE_VULKAN 1\n";
    else source+="#extension GL_EXT_ray_query : require\n#define AIVERSE_RAY_QUERY 1\n";
    if (glslBody.find("local_size_x") == std::string::npos)
        source+="layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;\n";
    source+=glslBody;
    glslang::TShader shader(EShLangCompute);
    const char* ptr=source.c_str();
    shader.setStrings(&ptr,1);
    shader.setEnvInput(glslang::EShSourceGlsl,EShLangCompute,
                       glslang::EShClientVulkan,100);
    shader.setEnvClient(glslang::EShClientVulkan,glslang::EShTargetVulkan_1_1);
    // Ray queries need SPIR-V 1.4 (VK_KHR_spirv_1_4 is enabled with ray tracing).
    shader.setEnvTarget(glslang::EShTargetSpv,rayQuery?glslang::EShTargetSpv_1_4:glslang::EShTargetSpv_1_3);
    const EShMessages messages=EShMessages(EShMsgSpvRules|EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(),rayQuery?460:450,false,messages)) {
        error=std::string("compute GLSL: ")+shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages) ||
        !program.getIntermediate(EShLangCompute)) {
        error=std::string("compute link: ")+program.getInfoLog();
        return false;
    }
    glslang::SpvOptions options;
    options.disableOptimizer=true;
    options.validate=false;
    glslang::GlslangToSpv(*program.getIntermediate(EShLangCompute),spirv,&options);
    if (spirv.empty()) {
        error="compute SPIR-V compilation returned no words";
        return false;
    }
    dumpCorpus(source, rayQuery ? "rq" : "comp", spirv);
    return true;
}
} // namespace

bool compileComputeProgram(const std::string& source,
                           std::vector<uint32_t>& spirv,
                           std::string* error) {
    if (error) error->clear();
    if (source.empty() || source.size()>256u*1024u) {
        if (error) *error="Vulkan compute: empty or oversized GLSL";
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    std::call_once(g_init, [] { glslang::InitializeProcess(); });
    const char* raw=source.c_str();
    glslang::TShader shader(EShLangCompute);
    shader.setStrings(&raw,1);
    shader.setEnvInput(glslang::EShSourceGlsl, EShLangCompute,
                       glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan,
                        glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv,
                        glslang::EShTargetSpv_1_3);
    const auto messages=EShMessages(EShMsgSpvRules|EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(),450,false,messages)) {
        if (error) *error=std::string("Vulkan compute: ")+shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages) || !program.getIntermediate(EShLangCompute)) {
        if (error) *error=std::string("Vulkan compute link: ")+program.getInfoLog();
        return false;
    }
    std::vector<uint32_t> compiled;
    glslang::SpvOptions options;
    options.disableOptimizer=true;
    options.validate=false;
    glslang::GlslangToSpv(*program.getIntermediate(EShLangCompute),
                         compiled,&options);
    if (compiled.empty()) {
        if (error) *error="Vulkan compute: compiler returned empty SPIR-V";
        return false;
    }
    dumpCorpus(source, "comp", compiled);
    spirv=std::move(compiled);
    return true;
}


} // namespace aiverse::gfx::vk
