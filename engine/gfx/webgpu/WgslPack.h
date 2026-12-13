// Offline-translated WGSL for the WebGPU web backend (docs/webgpu.md, stage W2): the pack written by
// tools/webgpu/wgsl_pack.py and the resource bindings a WGSL module declares. Header-only and free of
// WebGPU types so native tests can check it.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiverse::gfx::webgpu {

struct WgslProgramSource { std::string vertex, fragment; };

class WgslPack {
public:
    // Format: "AIVERSE-WGSL 1\n", then records "P <vfnv> <ffnv> <vbytes> <fbytes>\n<v><f>" and
    // "C <fnv> <bytes>\n<wgsl>". Returns false (pack left empty) on a malformed file.
    bool parse(std::string_view data) {
        programs_.clear(); compute_.clear();
        constexpr std::string_view magic = "AIVERSE-WGSL 1\n";
        if (data.substr(0, magic.size()) != magic) return false;
        size_t p = magic.size();
        while (p < data.size()) {
            const size_t nl = data.find('\n', p);
            if (nl == std::string_view::npos) return fail();
            const std::string head(data.substr(p, nl - p));
            p = nl + 1;
            char kind = 0;
            char a[17] = {}, b[17] = {};
            unsigned long long n1 = 0, n2 = 0;
            if (std::sscanf(head.c_str(), "P %16s %16s %llu %llu", a, b, &n1, &n2) == 4) kind = 'P';
            else if (std::sscanf(head.c_str(), "C %16s %llu", a, &n1) == 2) kind = 'C';
            else return fail();
            if (n1 + n2 > data.size() - p) return fail();
            if (kind == 'P') {
                programs_[pairKey(hex(a), hex(b))] = {std::string(data.substr(p, n1)), std::string(data.substr(p + n1, n2))};
                p += n1 + n2;
            } else {
                compute_[hex(a)] = std::string(data.substr(p, n1));
                p += n1;
            }
        }
        return true;
    }
    const WgslProgramSource* program(uint64_t vertexKey, uint64_t fragmentKey) const {
        auto it = programs_.find(pairKey(vertexKey, fragmentKey));
        return it == programs_.end() ? nullptr : &it->second;
    }
    const std::string* compute(uint64_t key) const {
        auto it = compute_.find(key);
        return it == compute_.end() ? nullptr : &it->second;
    }
    size_t programCount() const { return programs_.size(); }
    size_t computeCount() const { return compute_.size(); }

private:
    static uint64_t hex(const char* s) { return std::strtoull(s, nullptr, 16); }
    static uint64_t pairKey(uint64_t v, uint64_t f) { return v * 1099511628211ull ^ (f + 0x9e3779b97f4a7c15ull); }
    bool fail() { programs_.clear(); compute_.clear(); return false; }
    std::unordered_map<uint64_t, WgslProgramSource> programs_;
    std::unordered_map<uint64_t, std::string> compute_;
};

// One `@group(G) @binding(B) var...` declaration of a WGSL module.
struct WgslBinding {
    enum class Kind : uint8_t { Uniform, Storage, ReadOnlyStorage, Texture, DepthTexture, StorageTexture, Sampler, ComparisonSampler };
    enum class Dim : uint8_t { D2, D2Array, Cube, CubeArray, D3 };
    enum class Sample : uint8_t { Float, Sint, Uint };
    uint32_t group = 0, binding = 0;
    Kind kind = Kind::Uniform;
    Dim dim = Dim::D2;
    Sample sample = Sample::Float;
    bool multisampled = false;
    std::string storageFormat;   // storage textures: WGSL texel format ("rgba8unorm", ...)
    std::string access;          // storage textures: "write", "read", "read_write"
};

// Resource declarations of a Tint-written WGSL module, in source order.
inline std::vector<WgslBinding> parseWgslBindings(std::string_view w) {
    std::vector<WgslBinding> out;
    for (size_t p = w.find("@group("); p != std::string_view::npos; p = w.find("@group(", p + 7)) {
        WgslBinding b;
        b.group = uint32_t(std::strtoul(std::string(w.substr(p + 7, 4)).c_str(), nullptr, 10));
        const size_t bp = w.find("@binding(", p);
        const size_t semi = w.find(';', p);
        if (bp == std::string_view::npos || semi == std::string_view::npos || bp > semi) continue;
        b.binding = uint32_t(std::strtoul(std::string(w.substr(bp + 9, 4)).c_str(), nullptr, 10));
        const size_t var = w.find("var", bp);
        if (var == std::string_view::npos || var > semi) continue;
        const std::string_view decl = w.substr(var, semi - var);
        const size_t colon = decl.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view head = decl.substr(0, colon);
        std::string_view type = decl.substr(colon + 1);
        while (!type.empty() && type.front() == ' ') type.remove_prefix(1);
        auto has = [&](std::string_view s, std::string_view t) { return s.find(t) != std::string_view::npos; };
        auto starts = [&](std::string_view t) { return type.substr(0, t.size()) == t; };
        if (has(head, "<uniform")) b.kind = WgslBinding::Kind::Uniform;
        else if (has(head, "<storage")) b.kind = has(head, "read_write") ? WgslBinding::Kind::Storage : WgslBinding::Kind::ReadOnlyStorage;
        else if (starts("sampler_comparison")) b.kind = WgslBinding::Kind::ComparisonSampler;
        else if (starts("sampler")) b.kind = WgslBinding::Kind::Sampler;
        else if (starts("texture_storage_")) {
            b.kind = WgslBinding::Kind::StorageTexture;
            const size_t lt = type.find('<'), comma = type.find(',', lt), gt = type.find('>', lt);
            if (lt != std::string_view::npos && comma != std::string_view::npos && gt != std::string_view::npos) {
                auto trim = [](std::string_view s) { while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
                                                     while (!s.empty() && s.back() == ' ') s.remove_suffix(1); return std::string(s); };
                b.storageFormat = trim(type.substr(lt + 1, comma - lt - 1));
                b.access = trim(type.substr(comma + 1, gt - comma - 1));
            }
        } else if (starts("texture_depth_")) b.kind = WgslBinding::Kind::DepthTexture;
        else if (starts("texture_")) b.kind = WgslBinding::Kind::Texture;
        else continue;
        if (b.kind == WgslBinding::Kind::Texture || b.kind == WgslBinding::Kind::DepthTexture ||
            b.kind == WgslBinding::Kind::StorageTexture) {
            b.multisampled = has(type, "multisampled");
            if (has(type, "cube_array")) b.dim = WgslBinding::Dim::CubeArray;
            else if (has(type, "cube")) b.dim = WgslBinding::Dim::Cube;
            else if (has(type, "2d_array")) b.dim = WgslBinding::Dim::D2Array;
            else if (has(type, "3d")) b.dim = WgslBinding::Dim::D3;
            if (has(type, "<i32>")) b.sample = WgslBinding::Sample::Sint;
            else if (has(type, "<u32>")) b.sample = WgslBinding::Sample::Uint;
        }
        out.push_back(b);
    }
    return out;
}

} // namespace aiverse::gfx::webgpu
