#pragma once
// aiverse_tests helpers: model loading fixtures (glTF, readers, a recording null device, MDX).
#include "UnitTests.h"
#include "engine/render/Model.h"
#include "engine/gfx/Gfx.h"
namespace modeltest {
using namespace aiverse::render;
inline bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
inline std::string b64(const std::string& in) {
    static const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        uint32_t v = (uint8_t(in[i]) << 16) | (uint8_t(in[i + 1]) << 8) | uint8_t(in[i + 2]);
        out += a[v >> 18]; out += a[(v >> 12) & 63]; out += a[(v >> 6) & 63]; out += a[v & 63];
    }
    if (i + 1 == in.size()) { uint32_t v = uint8_t(in[i]) << 16; out += a[v >> 18]; out += a[(v >> 12) & 63]; out += "=="; }
    else if (i + 2 == in.size()) { uint32_t v = (uint8_t(in[i]) << 16) | (uint8_t(in[i + 1]) << 8); out += a[v >> 18]; out += a[(v >> 12) & 63]; out += a[(v >> 6) & 63]; out += '='; }
    return out;
}
template <class T> void put(std::string& b, std::initializer_list<T> v) { for (T x : v) b.append(reinterpret_cast<const char*>(&x), sizeof x); }
inline FileReader mapReader(std::map<std::string, std::string> files) {
    return [files](const std::string& p, std::string& out) { auto it = files.find(p); if (it == files.end()) return false; out = it->second; return true; };
}
inline FileReader diskReader() {
    return [](const std::string& p, std::string& out) { std::ifstream f(p, std::ios::binary); if (!f) return false; std::stringstream ss; ss << f.rdbuf(); out = ss.str(); return true; };
}
// Minimal skinned + animated glTF with an embedded data-URI buffer.
inline std::string skinnedGltf(const char* extraRequired = "", std::string* binary = nullptr) {
    std::string bin;
    put<float>(bin, {0, 0, 0, 1, 0, 0, 0, 1, 0});                       // 0: positions (36)
    put<uint8_t>(bin, {0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});            // 36: joints (12)
    put<float>(bin, {1, 0, 0, 0, 1, 0, 0, 0, 0.5f, 0.5f, 0, 0});        // 48: weights (48)
    put<uint16_t>(bin, {0, 1, 2, 0});                                    // 96: indices (6 + pad)
    put<float>(bin, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,    // 104: inverse bind (128)
                     1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1});
    put<float>(bin, {0, 1});                                             // 232: times (8)
    const float s = std::sin(0.785398f), c = std::cos(0.785398f);        // 90 deg about Y
    put<float>(bin, {0, 0, 0, 1, 0, s, 0, c});                           // 240: rotations (32)
    put<float>(bin, {0, 0, 0, 5, 0, 0});                                 // 272: translations (24)
    if (binary) *binary = bin;
    std::string j = R"({"asset":{"version":"2.0"},"extensionsRequired":[)" + std::string(extraRequired) + R"(],
      "buffers":[{"byteLength":296,"uri":"data:application/octet-stream;base64,)" + b64(bin) + R"("}],
      "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12},
        {"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":6},
        {"buffer":0,"byteOffset":104,"byteLength":128},{"buffer":0,"byteOffset":232,"byteLength":8},
        {"buffer":0,"byteOffset":240,"byteLength":32},{"buffer":0,"byteOffset":272,"byteLength":24}],
      "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
        {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
        {"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
        {"bufferView":3,"componentType":5123,"count":3,"type":"SCALAR"},
        {"bufferView":4,"componentType":5126,"count":2,"type":"MAT4"},
        {"bufferView":5,"componentType":5126,"count":2,"type":"SCALAR"},
        {"bufferView":6,"componentType":5126,"count":2,"type":"VEC4"},
        {"bufferView":7,"componentType":5126,"count":2,"type":"VEC3"}],
      "materials":[{"name":"TeamCloth","alphaMode":"MASK","alphaCutoff":0.3,"doubleSided":true,
        "pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,1,1],"metallicFactor":0.2}}],
      "meshes":[{"name":"m","primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"indices":3,"material":0}]}],
      "nodes":[{"name":"root","children":[1]},{"name":"bone","translation":[0,1,0]},{"name":"skinned","mesh":0,"skin":0}],
      "skins":[{"joints":[0,1],"inverseBindMatrices":4}],
      "scenes":[{"nodes":[0,2]}],
      "animations":[{"name":"Spin","samplers":[{"input":5,"output":6},{"input":5,"output":7,"interpolation":"STEP"}],
        "channels":[{"sampler":0,"target":{"node":1,"path":"rotation"}},{"sampler":1,"target":{"node":0,"path":"translation"}}]}]})";
    return j;
}
} // namespace modeltest
namespace modeltest {
// Records textures so baking / uploads can be checked without a GPU.
class NullDevice final : public aiverse::gfx::Device {
public:
    struct Tex { aiverse::gfx::TextureDesc desc; std::vector<float> data; };
    std::vector<Tex> textures;
    const aiverse::gfx::DeviceInfo& info() const override { return info_; }
    aiverse::gfx::BufferHandle createBuffer(const aiverse::gfx::BufferDesc&) override { return {++next_}; }
    void updateBuffer(aiverse::gfx::BufferHandle, const void*, size_t, size_t) override {}
    void destroyBuffer(aiverse::gfx::BufferHandle) override {}
    aiverse::gfx::TextureHandle createTexture(const aiverse::gfx::TextureDesc& d) override {
        Tex t; t.desc = d;
        if (d.format == aiverse::gfx::PixelFormat::RGBA32F && d.data) {
            const float* f = static_cast<const float*>(d.data);
            t.data.assign(f, f + size_t(d.width) * size_t(d.height) * 4);
        }
        textures.push_back(std::move(t));
        return {uint32_t(textures.size())};
    }
    void updateTexture(aiverse::gfx::TextureHandle, int, int, int, int, const void*, int) override {}
    void destroyTexture(aiverse::gfx::TextureHandle) override {}
    aiverse::gfx::ShaderHandle createShader(const aiverse::gfx::ShaderDesc&) override { return {++next_}; }
    void destroyShader(aiverse::gfx::ShaderHandle) override {}
    aiverse::gfx::PipelineHandle createPipeline(const aiverse::gfx::PipelineDesc&) override { return {++next_}; }
    void destroyPipeline(aiverse::gfx::PipelineHandle) override {}
    const std::string& lastError() const override { return err_; }
    void beginFrame(int, int) override {}
    void endFrame() override {}
    void beginPass(const aiverse::gfx::PassDesc&) override {}
    void endPass() override {}
    void setViewport(const aiverse::gfx::Rect&) override {}
    void setScissor(const aiverse::gfx::Rect&) override {}
    void setPipeline(aiverse::gfx::PipelineHandle) override {}
    void setVertexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setIndexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setTexture(int, aiverse::gfx::TextureHandle) override {}
    void setUniforms(int, const void*, size_t) override {}
    void draw(uint32_t, uint32_t) override {}
    void drawIndexed(uint32_t, uint32_t, int32_t, uint32_t) override {}
private:
    aiverse::gfx::DeviceInfo info_;
    std::string err_;
    uint32_t next_ = 0;
};
// Three-joint chain along +Y: a (0,0,0) -> b (0,1,0) -> c (0,2,0).
inline std::unique_ptr<Model> chainModel() {
    auto m = std::make_unique<Model>();
    Node a; a.name = "a"; Node b; b.name = "b"; b.parent = 0; b.t = {0, 1, 0}; Node c; c.name = "c"; c.parent = 1; c.t = {0, 1, 0};
    m->nodes = {a, b, c};
    m->finalize();
    return m;
}
} // namespace modeltest
namespace mdxtest {
using namespace aiverse::render;
using modeltest::put;
inline std::string cstr(const std::string& s, size_t n) { std::string r = s; r.resize(n, '\0'); return r; }
inline std::string u32s(std::initializer_list<uint32_t> v) { std::string b; put<uint32_t>(b, v); return b; }
inline std::string f32s(std::initializer_list<float> v) { std::string b; put<float>(b, v); return b; }
inline std::string chunk(const char* tag, const std::string& data) { return std::string(tag, 4) + u32s({uint32_t(data.size())}) + data; }
inline std::string sized(const std::string& body) { return u32s({uint32_t(body.size() + 4)}) + body; }
// track: tag, interpolation, global sequence, keys (frame + comps values [+ in / out tangents])
inline std::string track(const char* tag, uint32_t interp, int32_t gseq, const std::vector<std::pair<int32_t, std::vector<float>>>& keys) {
    std::string b(tag, 4);
    b += u32s({uint32_t(interp > 1 ? keys.size() / 3 : keys.size()), interp, uint32_t(gseq)});
    for (size_t i = 0; i < keys.size(); ++i) {
        if (interp <= 1 || i % 3 == 0) put<int32_t>(b, {keys[i].first});
        for (float f : keys[i].second) put<float>(b, {f});
    }
    return b;
}
inline std::string node(const std::string& name, int32_t id, int32_t parent, uint32_t flags, const std::string& tracks) {
    std::string body = cstr(name, 80);
    put<int32_t>(body, {id, parent});
    body += u32s({flags}) + tracks;
    return sized(body);
}
// Pixels: red opaque, green transparent, red half, green opaque.
inline std::string paletted2x2() {
    std::string b = "BLP1" + u32s({1, 8, 2, 2, 4, 0});
    b += u32s({156 + 1024}) + std::string(15 * 4, '\0') + u32s({8}) + std::string(15 * 4, '\0');
    std::string pal(1024, '\0');
    pal[2] = char(255); pal[5] = char(255);   // 0 = red (B, G, R, x), 1 = green
    b += pal;
    put<uint8_t>(b, {0, 1, 0, 1, 255, 0, 128, 255});
    return b;
}
inline const float kS = 0.70710678f;
// One geoset (6 vertices, 3 triangles), bones Root (0) and Arm (1), attachment "Hand Right Ref" (2),
// sequences Stand / Walk, one global sequence, team colour under an alpha-tested texture.
inline std::string mdx() {
    std::string d = "MDLX" + chunk("VERS", u32s({800}));
    d += chunk("MODL", std::string(372, '\0'));
    std::string seqs;
    for (auto [name, s, e] : {std::tuple<const char*, uint32_t, uint32_t>{"Stand", 0, 1000}, {"Walk", 2000, 3000}})
        seqs += cstr(name, 80) + u32s({s, e}) + f32s({0}) + u32s({0}) + f32s({0}) + u32s({0}) + std::string(28, '\0');
    d += chunk("SEQS", seqs);
    d += chunk("GLBS", u32s({500}));
    std::string lays = u32s({28, 0, 0, 1}) + u32s({0xffffffffu, 0}) + f32s({1}) + u32s({28, 1, 0x10, 0}) + u32s({0xffffffffu, 0}) + f32s({1});
    const std::string mat = u32s({0, 0}) + "LAYS" + u32s({2}) + lays;
    d += chunk("MTLS", sized(mat));
    d += chunk("TEXS", u32s({0}) + cstr("Textures\\Guy.blp", 260) + u32s({3}) + u32s({1}) + cstr("", 260) + u32s({0}));
    std::string g = "VRTX" + u32s({6}) + f32s({-8, -16, 0, -8, 16, 0, -8, 0, 64, 0, -32, 64, 0, -32, 96, 32, 0, 32});
    g += "NRMS" + u32s({6}) + f32s({1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0});
    g += "PTYP" + u32s({1, 4}) + "PCNT" + u32s({1, 9}) + "PVTX" + u32s({9});
    put<uint16_t>(g, {0, 1, 2, 2, 4, 3, 0, 1, 5});
    g += "GNDX" + u32s({6});
    put<uint8_t>(g, {0, 0, 1, 2, 2, 0});
    g += "MTGC" + u32s({3, 1, 2, 1}) + "MATS" + u32s({4, 0, 0, 1, 1});
    g += u32s({0, 0, 0}) + std::string(28, '\0') + u32s({0});
    g += "UVAS" + u32s({1}) + "UVBS" + u32s({6}) + f32s({0, 0, 1, 0, 0, 1, 1, 1, 0.5f, 0.5f, 0.25f, 0.75f});
    d += chunk("GEOS", sized(g));
    const std::string rootT = track("KGTR", 1, -1, {{0, {0, 0, 0}}, {500, {0, 0, 10}}, {1000, {0, 0, 0}}});
    const std::string armR = track("KGRT", 1, -1, {{2250, {0, 0, 0, 1}}, {2750, {0, 0, kS, kS}}});
    const std::string armS = track("KGSC", 2, -1, {{0, {1, 1, 1}}, {0, {0, 0, 0}}, {0, {0, 0, 0}}, {1000, {2, 2, 2}}, {1000, {0, 0, 0}}, {1000, {0, 0, 0}}});
    std::string bones = node("Root", 0, -1, 256, rootT) + u32s({0, 0xffffffffu}) + node("Arm", 1, 0, 256, armR + armS) + u32s({0, 0xffffffffu});
    d += chunk("BONE", bones);
    const std::string handT = track("KGTR", 1, 0, {{0, {0, 0, 0}}, {500, {0, 0, 128}}});
    d += chunk("ATCH", sized(node("Hand Right Ref", 2, 1, 2048, handT) + cstr("", 260) + u32s({0})));
    d += chunk("PIVT", f32s({0, 0, 0, 0, 0, 64, 0, -32, 64}));
    d += chunk("CAMS", std::string(16, 'x'));   // unknown / unsupported chunks are skipped
    return d;
}
inline const char* kMdl = R"(// the same model as mdx() in text form
Version { FormatVersion 800, }
Model "Guy" { BlendTime 150, }
Sequences 2 {
    Anim "Stand" { Interval { 0, 1000 }, }
    Anim "Walk" { Interval { 2000, 3000 }, MoveSpeed 200, }
}
GlobalSequences 1 { Duration 500, }
Textures 2 {
    Bitmap { Image "Textures\Guy.blp", WrapWidth, WrapHeight, }
    Bitmap { Image "", ReplaceableId 1, }
}
Materials 1 {
    Material {
        Layer { FilterMode None, static TextureID 1, }
        Layer { FilterMode Transparent, TwoSided, static TextureID 0, }
    }
}
Geoset {
    Vertices 6 { { -8, -16, 0 }, { -8, 16, 0 }, { -8, 0, 64 }, { 0, -32, 64 }, { 0, -32, 96 }, { 32, 0, 32 }, }
    Normals 6 { { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, }
    TVertices 6 { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 }, { 0.5, 0.5 }, { 0.25, 0.75 }, }
    VertexGroup { 0, 0, 1, 2, 2, 0, }
    Faces 1 9 { Triangles { { 0, 1, 2, 2, 4, 3, 0, 1, 5 }, } }
    Groups 3 4 { Matrices { 0 }, Matrices { 0, 1 }, Matrices { 1 }, }
    MinimumExtent { -8, -32, 0 },
    MaterialID 0,
    SelectionGroup 0,
}
Bone "Root" {
    ObjectId 0,
    GeosetId 0,
    GeosetAnimId None,
    Translation 3 { Linear, 0: { 0, 0, 0 }, 500: { 0, 0, 10 }, 1000: { 0, 0, 0 }, }
}
Bone "Arm" {
    ObjectId 1,
    Parent 0,
    Rotation 2 { Linear, 2250: { 0, 0, 0, 1 }, 2750: { 0, 0, 0.70710678, 0.70710678 }, }
    Scaling 2 {
        Hermite,
        0: { 1, 1, 1 },
            InTan { 0, 0, 0 },
            OutTan { 0, 0, 0 },
        1000: { 2, 2, 2 },
            InTan { 0, 0, 0 },
            OutTan { 0, 0, 0 },
    }
}
Attachment "Hand Right Ref" {
    ObjectId 2,
    Parent 1,
    AttachmentID 0,
    Translation 2 { Linear, GlobalSeqId 0, 0: { 0, 0, 0 }, 500: { 0, 0, 128 }, }
}
PivotPoints 3 { { 0, 0, 0 }, { 0, 0, 64 }, { 0, -32, 64 }, }
Camera "unused" { Position { 0, 0, 0 }, }
)";
inline FileReader files() { return modeltest::mapReader({{"units/Textures/Guy.blp", paletted2x2()}}); }
inline int vertexAt(const Model& m, float3 p) {
    for (size_t i = 0; i < m.vertices.size(); ++i) if (length(m.vertices[i].pos - p) < 1e-4f) return int(i);
    return -1;
}
} // namespace mdxtest
