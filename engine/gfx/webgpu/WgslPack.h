// Offline-translated WGSL for the WebGPU web backend (docs/webgpu.md, stage W2): the pack written by
// tools/webgpu/wgsl_pack.py and the resource bindings a WGSL module declares. Header-only and free of
// WebGPU types so native tests can check it.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiverse::gfx::webgpu {

// Views into the pack's module texts; valid while the pack lives and is not re-parsed.
struct WgslProgramSource { const std::string* vertexText = nullptr; const std::string* fragmentText = nullptr;
                           const std::string& vertex() const { return *vertexText; }
                           const std::string& fragment() const { return *fragmentText; } };

class WgslPack {
public:
    // Format 2 (written by tools/webgpu/wgsl_pack.py): "AIVERSE-WGSL 2\n", then records
    //   "M <bytes>\n<wgsl>"              one stage module; modules are numbered from 0 in file order
    //   "P <vfnv> <ffnv> <vmod> <fmod>\n"  a program: both stage keys and their module numbers
    //   "C <fnv> <mod>\n"                 a compute module
    // Programs share stage modules (most vertex stages serve many programs). Format 1 (inline texts:
    // "P <vfnv> <ffnv> <vbytes> <fbytes>\n<v><f>", "C <fnv> <bytes>\n<c>") is still read.
    // Returns false (pack left empty) on a malformed file.
    bool parse(std::string_view data) {
        clear();
        constexpr std::string_view magic1 = "AIVERSE-WGSL 1\n", magic2 = "AIVERSE-WGSL 2\n";
        const bool v2 = data.substr(0, magic2.size()) == magic2;
        if (!v2 && data.substr(0, magic1.size()) != magic1) return false;
        size_t p = magic1.size();
        auto add = [&](std::string_view text) { modules_.emplace_back(text); return modules_.size() - 1; };
        while (p < data.size()) {
            const size_t nl = data.find('\n', p);
            if (nl == std::string_view::npos) return fail();
            const std::string head(data.substr(p, nl - p));
            p = nl + 1;
            char a[17] = {}, b[17] = {};
            unsigned long long n1 = 0, n2 = 0;
            if (v2) {
                if (std::sscanf(head.c_str(), "M %llu", &n1) == 1 && head[0] == 'M') {
                    if (n1 > data.size() - p) return fail();
                    add(data.substr(p, n1)); p += n1;
                } else if (std::sscanf(head.c_str(), "P %16s %16s %llu %llu", a, b, &n1, &n2) == 4) {
                    if (n1 >= modules_.size() || n2 >= modules_.size()) return fail();
                    programs_[pairKey(hex(a), hex(b))] = {size_t(n1), size_t(n2)};
                } else if (std::sscanf(head.c_str(), "C %16s %llu", a, &n1) == 2) {
                    if (n1 >= modules_.size()) return fail();
                    compute_[hex(a)] = size_t(n1);
                } else return fail();
                continue;
            }
            if (std::sscanf(head.c_str(), "P %16s %16s %llu %llu", a, b, &n1, &n2) == 4) {
                if (n1 + n2 > data.size() - p) return fail();
                const size_t vm = add(data.substr(p, n1)), fm = add(data.substr(p + n1, n2));
                programs_[pairKey(hex(a), hex(b))] = {vm, fm};
                p += n1 + n2;
            } else if (std::sscanf(head.c_str(), "C %16s %llu", a, &n1) == 2) {
                if (n1 > data.size() - p) return fail();
                compute_[hex(a)] = add(data.substr(p, n1));
                p += n1;
            } else return fail();
        }
        return true;
    }
    bool program(uint64_t vertexKey, uint64_t fragmentKey, WgslProgramSource& out) const {
        auto it = programs_.find(pairKey(vertexKey, fragmentKey));
        if (it == programs_.end()) return false;
        out.vertexText = &modules_[it->second.first];
        out.fragmentText = &modules_[it->second.second];
        return true;
    }
    const std::string* compute(uint64_t key) const {
        auto it = compute_.find(key);
        return it == compute_.end() ? nullptr : &modules_[it->second];
    }
    size_t programCount() const { return programs_.size(); }
    size_t computeCount() const { return compute_.size(); }
    size_t moduleCount() const { return modules_.size(); }

private:
    static uint64_t hex(const char* s) { return std::strtoull(s, nullptr, 16); }
    static uint64_t pairKey(uint64_t v, uint64_t f) { return v * 1099511628211ull ^ (f + 0x9e3779b97f4a7c15ull); }
    void clear() { programs_.clear(); compute_.clear(); modules_.clear(); }
    bool fail() { clear(); return false; }
    std::deque<std::string> modules_;   // deque: stable addresses while records are appended
    std::unordered_map<uint64_t, std::pair<size_t, size_t>> programs_;
    std::unordered_map<uint64_t, size_t> compute_;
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
                auto trim = [](std::string_view s) {
                    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
                    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
                    return std::string(s);
                };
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
