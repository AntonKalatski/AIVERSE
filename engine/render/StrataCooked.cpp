#include "StrataCooked.h"
#include "engine/core/HashPrimitives.h"
#include <cstdio>
#include <algorithm>
#include <array>
#include <stdexcept>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <type_traits>

namespace aiverse::render::strata {
namespace {

constexpr char kMagic[8] = {'S', 'T', 'R', 'A', 'T', 'A', 'C', 'K'};
constexpr uint32_t kVersion = 3; // v2 diagnostics plus ready-to-upload mesh groups
// Bumped whenever the builder's output for the same input may change.
constexpr uint64_t kBuilderEpoch = 0x5354524154410006ull; // 6: + coarse tail down to ~256 triangles

struct Hasher {
    uint64_t h = 0x9e3779b97f4a7c15ull;
    void u64(uint64_t v) {
        v *= 0xbf58476d1ce4e5b9ull; v ^= v >> 31; v *= 0x94d049bb133111ebull;
        h = (h ^ v) * 0x100000001b3ull; h ^= h >> 29;
    }
    void f(float x) { uint32_t b = 0; std::memcpy(&b, &x, 4); u64(b); }
    void words(const void* data, size_t bytes) {
        const auto* p = static_cast<const unsigned char*>(data);
        size_t i = 0;
        for (; i + 8 <= bytes; i += 8) { uint64_t w; std::memcpy(&w, p + i, 8); u64(w); }
        uint64_t tail = 0; std::memcpy(&tail, p + i, bytes - i); u64(tail ^ (uint64_t(bytes) << 56));
    }
};

class Writer {
public:
    std::string out;
    template <class T> void pod(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        out.append(reinterpret_cast<const char*>(&v), sizeof(T));
    }
    template <class T> void vec(const std::vector<T>& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        pod(uint64_t(v.size()));
        if (!v.empty()) out.append(reinterpret_cast<const char*>(v.data()), v.size() * sizeof(T));
    }
    void str(const std::string& s) { pod(uint64_t(s.size())); out += s; }
};

class Reader {
public:
    const std::string& in;
    size_t at = 0;
    bool ok = true;
    explicit Reader(const std::string& s) : in(s) {}
    template <class T> bool pod(T& v) {
        if (!ok || in.size() - at < sizeof(T)) return ok = false;
        std::memcpy(&v, in.data() + at, sizeof(T)); at += sizeof(T); return true;
    }
    template <class T> bool vec(std::vector<T>& v, uint64_t limit) {
        uint64_t n = 0;
        if (!pod(n) || n > limit || (in.size() - at) / sizeof(T) < n) return ok = false;
        v.resize(size_t(n));
        if (n) std::memcpy(v.data(), in.data() + at, size_t(n) * sizeof(T));
        at += size_t(n) * sizeof(T);
        return true;
    }
    bool str(std::string& s) {
        uint64_t n = 0;
        if (!pod(n) || n > 4096 || in.size() - at < n) return ok = false;
        s.assign(in.data() + at, size_t(n)); at += size_t(n); return true;
    }
};

// ClusterNode carries a bool; store it field by field (no padding bytes).
struct PackedNode {
    uint32_t firstChild, childCount, firstIndex, indexCount, materialGroup;
    float geometricError;
    uint32_t resident;
};
static_assert(sizeof(PackedNode) == 28);
static_assert(std::is_trivially_copyable_v<ClusterBounds> && sizeof(ClusterBounds) == 24);
static_assert(std::is_trivially_copyable_v<Meshlet> && sizeof(Meshlet) == 20);

bool fail(std::string* e, const char* why) { if (e) *e = why; return false; }

} // namespace

CookKey cookKey(const Model& model, const BuildOptions& o,
                bool allowPreparedRootLods, bool tolerate) {
    // `all` is the version-1 signature (same order, same words), so files
    // cooked before format 2 still load. The component hashers see the same
    // words split by input class. No path, pointer or environment enters.
    Hasher all, builder, options, layout, materials, indices, vertices;
    auto both = [&](Hasher& part, uint64_t v) { all.u64(v); part.u64(v); };
    both(builder, kBuilderEpoch);
    both(options, o.maxVertices); both(options, o.maxTriangles); both(options, o.childrenPerNode); both(options, o.maxLevels);
    all.f(o.targetRatio); options.f(o.targetRatio); all.f(o.relativeError); options.f(o.relativeError);
    both(options, allowPreparedRootLods); both(options, tolerate);
    both(layout, model.vertices.size()); both(layout, model.indices.size());
    both(layout, model.meshes.size()); both(layout, model.nodes.size());
    for (const auto& n : model.nodes) both(layout, uint64_t(int64_t(n.mesh)));
    for (const auto& m : model.meshes) {
        both(layout, m.primitives.size());
        for (const auto& p : m.primitives) {
            both(layout, p.firstIndex); both(layout, p.indexCount); both(layout, p.firstVertex); both(layout, p.vertexCount);
            both(layout, uint64_t(int64_t(p.material))); both(layout, uint64_t(p.morphTargets)); both(layout, p.jointPalette.size());
        }
    }
    for (const auto& mat : model.materials) both(materials, uint64_t(mat.alpha));
    if (!model.indices.empty()) {
        all.words(model.indices.data(), model.indices.size() * sizeof(uint32_t));
        indices.words(model.indices.data(), model.indices.size() * sizeof(uint32_t));
    }
    // Imported positions/normals/uvs only: generated tangents may differ in
    // the last bit between compilers and must not invalidate a cook.
    std::vector<float> block;
    block.reserve(8 * 4096);
    for (size_t i = 0; i < model.vertices.size(); ++i) {
        const auto& v = model.vertices[i];
        block.insert(block.end(), {v.pos.x, v.pos.y, v.pos.z, v.nrm.x, v.nrm.y, v.nrm.z, v.uv.x, v.uv.y});
        if (block.size() >= 8 * 4096 || i + 1 == model.vertices.size()) {
            all.words(block.data(), block.size() * sizeof(float));
            vertices.words(block.data(), block.size() * sizeof(float));
            block.clear();
        }
    }
    CookKey k;
    k.signature = all.h; k.builder = builder.h; k.options = options.h; k.layout = layout.h;
    k.materials = materials.h; k.indices = indices.h; k.vertices = vertices.h;
    k.vertexCount = model.vertices.size(); k.indexCount = model.indices.size();
    return k;
}

std::string cookKeyDifference(const CookKey& a, const CookKey& b) {
    std::string out;
    auto add = [&](bool differs, const char* name) { if (differs) { if (!out.empty()) out += ", "; out += name; } };
    add(a.builder != b.builder, "builder version");
    add(a.options != b.options, "build options/staging flags");
    add(a.vertexCount != b.vertexCount || a.indexCount != b.indexCount || a.layout != b.layout, "primitive layout/counts");
    add(a.materials != b.materials, "material alpha modes");
    add(a.indices != b.indices, "indices");
    add(a.vertices != b.vertices, "vertices (position/normal/uv)");
    if (out.empty() && a.signature != b.signature) out = "signature";
    if (a.vertexCount != b.vertexCount || a.indexCount != b.indexCount)
        out += " (vertices " + std::to_string(b.vertexCount) + " -> " + std::to_string(a.vertexCount) +
               ", indices " + std::to_string(b.indexCount) + " -> " + std::to_string(a.indexCount) + ")";
    return out;
}

const char* cookRejectName(CookReject r) {
    switch (r) {
    case CookReject::None: return "ok";
    case CookReject::Format: return "not a cooked file";
    case CookReject::Version: return "unsupported format version";
    case CookReject::Stale: return "stale";
    case CookReject::Corrupt: return "corrupt";
    }
    return "?";
}

std::string cookedFilename(const std::string& sourceKey) {
    const uint64_t h = fnv1a64(sourceKey);
    std::ostringstream r;
    r << "strata-" << std::hex << std::setw(16) << std::setfill('0') << h << ".stratack";
    return r.str();
}

namespace {
// Build only during export. Parent clusters also need remaps, since the
// original leaf tables cannot represent a simplified LOD. Keep triangle order
// and winding identical to indexed raster, even for degenerate triangles.
// Match PortableSource traversal so the full leaf cut is one dispatch,
// even for nonuniform trees. Node IDs remain stable in the span directory.
std::vector<uint32_t> meshOrder(const Asset& g) {
    std::vector<uint32_t> stack(g.roots.rbegin(),g.roots.rend()), order, parents;
    order.reserve(g.nodes.size());
    while (!stack.empty()) {
        const auto id=stack.back();
        stack.pop_back();
        const auto& node=g.nodes.at(id);
        (node.childCount ? parents : order).push_back(id);
        for (uint32_t k=node.childCount;k;--k) stack.push_back(node.firstChild+k-1);
    }
    order.insert(order.end(),parents.begin(),parents.end());
    return order;
}
void writeMeshGroups(Writer& w,const Asset& g) {
    if (!validate(g.nodes,g.roots)) throw std::invalid_argument("invalid STRATA tree");
    std::vector<ModelPrimitiveAsset::Span> spans(g.nodes.size());
    std::vector<uint32_t> headers, payload;
    std::array<uint32_t,64> vertices{};
    std::array<uint32_t,124> triangles{};
    for (auto nodeId:meshOrder(g)) {
        const auto& n=g.nodes[nodeId];
        if (n.indexCount%3 || uint64_t(n.firstIndex)+n.indexCount>g.indices.size())
            throw std::invalid_argument("invalid STRATA export range");
        const auto first=uint32_t(headers.size()/4);
        uint32_t nv=0,nt=0;
        auto flush=[&] {
            if (!nt) return;
            const auto offset=uint32_t(payload.size());
            headers.insert(headers.end(),{offset,offset+nv,nv,nt});
            payload.insert(payload.end(),vertices.begin(),vertices.begin()+nv);
            payload.insert(payload.end(),triangles.begin(),triangles.begin()+nt);
            nv=nt=0;
        };
        for (size_t j=0;j<n.indexCount;j+=3) {
            if (nt==124) flush();
            uint32_t packed=0,previous=nv;
            for (unsigned k=0;k<3;) {
                const uint32_t id=g.indices[size_t(n.firstIndex)+j+k];
                auto index=uint32_t(std::find(vertices.begin(),vertices.begin()+nv,id)-vertices.begin());
                if (index==nv) {
                    if (nv==64) {
                        nv=previous;
                        flush();
                        previous=0;
                        packed=0;
                        k=0; // restart this triangle in the new group
                        continue;
                    }
                    vertices[nv++]=id;
                }
                packed|=index<<(8*k);
                ++k;
            }
            triangles[nt++]=packed;
        }
        flush();
        spans[nodeId]={first,uint32_t(headers.size()/4)-first};
    }
    if (headers.size()+payload.size()>UINT32_MAX) throw std::length_error("STRATA mesh table too large");
    for (size_t i=0;i<headers.size();i+=4) {
        headers[i]+=uint32_t(headers.size());
        headers[i+1]+=uint32_t(headers.size());
    }
    w.vec(spans);
    w.pod(uint64_t(headers.size()+payload.size()));
    for (const auto* data:{&headers,&payload})
        if (!data->empty()) w.out.append(reinterpret_cast<const char*>(data->data()),data->size()*4);
}

// Check address bounds AND exact reconstruction before exposing any data to
// a shader. No remapping, splitting, simplification or repair during play.
bool validMeshGroups(const ModelPrimitiveAsset& p,uint64_t vertexCount) {
    const auto& words=p.meshWords;
    const auto& g=p.geometry;
    if (p.meshGroups.size()!=g.nodes.size()) return false;
    size_t groups=0;
    const auto order=meshOrder(g);
    for (auto id:order) {
        const auto span=p.meshGroups[id];
        if (span.first!=groups || span.count>words.size()/4-groups) return false;
        groups+=span.count;
    }
    size_t cursor=groups*4;
    for (auto i:order) {
        const auto& node=g.nodes[i];
        const auto span=p.meshGroups[i];
        size_t index=node.firstIndex,end=index+size_t(node.indexCount);
        if (end>g.indices.size() || end<index) return false;
        for (size_t j=0;j<span.count;++j) {
            const auto* h=words.data()+4*(size_t(span.first)+j);
            if (!h[2] || h[2]>64 || !h[3] || h[3]>124 || h[0]!=cursor ||
                h[1]!=cursor+h[2] || words.size()-cursor<h[2]+h[3]) return false;
            cursor+=h[2]+h[3];
            for (unsigned v=0;v<h[2];++v) if (words[h[0]+v]>=vertexCount) return false;
            for (unsigned t=0;t<h[3];++t) {
                const uint32_t packed=words[h[1]+t];
                for (unsigned k=0;k<3;++k) {
                    const auto local=(packed>>(8*k))&255u;
                    if (local>=h[2] || index>=end || words[h[0]+local]!=g.indices[index++]) return false;
                }
            }
        }
        if (index!=end) return false;
    }
    return cursor==words.size();
}
}

std::string encodeCookedAsset(const ModelAsset& asset, const CookKey& key, float buildMs) {
    Writer w;
    w.out.append(kMagic, 8);
    w.pod(kVersion);
    w.pod(key.signature);
    // Version 2 header: key components (diagnostics), build time, triangles.
    for (uint64_t v : {key.builder, key.options, key.layout, key.materials, key.indices,
                       key.vertices, key.vertexCount, key.indexCount}) w.pod(v);
    w.pod(buildMs);
    w.pod(uint64_t(key.indexCount / 3));
    w.pod(uint32_t(asset.sourceSeamsCertified));
    w.pod(asset.sharedGeometricBoundarySegments);
    w.pod(uint64_t(asset.skipped.size()));
    for (const auto& s : asset.skipped) { w.pod(s.mesh); w.pod(s.primitive); w.str(s.reason); }
    w.pod(uint64_t(asset.primitives.size()));
    std::vector<PackedNode> nodes;
    for (const auto& p : asset.primitives) {
        w.pod(p.mesh); w.pod(p.primitive); w.pod(p.material);
        const auto& g = p.geometry;
        nodes.clear();
        for (const auto& n : g.nodes)
            nodes.push_back({n.firstChild, n.childCount, n.firstIndex, n.indexCount,
                             n.materialGroup, n.geometricError, uint32_t(n.resident)});
        w.vec(nodes); w.vec(g.bounds); w.vec(g.roots);
        w.pod(uint32_t(g.seamCertified)); w.pod(g.seamRejectedParents);
        w.vec(g.indices); w.pod(g.archivedIndexCount);
        w.vec(g.meshlets); w.vec(g.meshletVertices); w.vec(g.meshletTriangles);
    }
    const auto tableStart=w.out.size();
    for (const auto& p:asset.primitives) writeMeshGroups(w,p.geometry);
    w.pod(uint64_t(w.out.size()-tableStart));
    w.out.append(kMagic, 8); // trailer: detects truncation
    return std::move(w.out);
}

namespace {
bool readHeader(Reader& r, const std::string& bytes, CookFileInfo& info, std::string* error, CookReject* reject) {
    auto no = [&](CookReject why, const char* text) { if (reject) *reject = why; return fail(error, text); };
    if (bytes.size() < 32 || std::memcmp(bytes.data(), kMagic, 8) != 0)
        return no(CookReject::Format, "not a STRATA cooked asset");
    if (std::memcmp(bytes.data() + bytes.size() - 8, kMagic, 8) != 0)
        return no(CookReject::Corrupt, "STRATA cooked asset is truncated");
    r.at = 8;
    if (!r.pod(info.version)) return no(CookReject::Corrupt, "corrupt STRATA cooked header");
    if (info.version < 1 || info.version > kVersion) {
        if (error) *error = "unsupported STRATA cooked format version " + std::to_string(info.version) +
                            " (this build reads 1.." + std::to_string(kVersion) + ")";
        if (reject) *reject = CookReject::Version;
        return false;
    }
    if (!r.pod(info.key.signature)) return no(CookReject::Corrupt, "corrupt STRATA cooked header");
    if (info.version >= 2) {
        auto& k = info.key;
        for (uint64_t* v : {&k.builder, &k.options, &k.layout, &k.materials, &k.indices,
                            &k.vertices, &k.vertexCount, &k.indexCount}) r.pod(*v);
        r.pod(info.buildMs); r.pod(info.triangles);
        if (!r.ok) return no(CookReject::Corrupt, "corrupt STRATA cooked header");
        info.hasKey = true;
    }
    return true;
}
} // namespace

bool peekCookedAsset(const std::string& bytes, CookFileInfo& info, std::string* error) {
    Reader r(bytes);
    info = {};
    return readHeader(r, bytes, info, error, nullptr);
}

bool decodeCookedAsset(const std::string& bytes, const CookKey& key,
                       ModelAsset& out, std::string* error, CookReject* reject,
                       CookFileInfo* infoOut) {
    if (reject) *reject = CookReject::None;
    Reader r(bytes);
    CookFileInfo info;
    const bool header = readHeader(r, bytes, info, error, reject);
    if (infoOut) *infoOut = info;
    if (!header) return false;
    if (info.key.signature != key.signature) {
        if (reject) *reject = CookReject::Stale;
        if (error) {
            *error = info.hasKey ? "changed " + cookKeyDifference(key, info.key)
                                 : std::string("key differs (format 1 file records no key fields)");
        }
        return false;
    }
    uint32_t certified = 0;
    uint64_t count = 0;
    auto corrupt = [&](const char* text) { if (reject) *reject = CookReject::Corrupt; return fail(error, text); };
    ModelAsset next;
    r.pod(certified); next.sourceSeamsCertified = certified != 0;
    r.pod(next.sharedGeometricBoundarySegments);
    if (!r.pod(count) || count > 65536) return corrupt("corrupt STRATA cooked skip list");
    for (uint64_t i = 0; i < count && r.ok; ++i) {
        ModelPrimitiveSkip s; r.pod(s.mesh); r.pod(s.primitive); r.str(s.reason);
        next.skipped.push_back(std::move(s));
    }
    if (!r.pod(count) || count > 65536) return corrupt("corrupt STRATA cooked primitive list");
    constexpr uint64_t kBig = 1ull << 31;
    std::vector<PackedNode> nodes;
    for (uint64_t i = 0; i < count && r.ok; ++i) {
        ModelPrimitiveAsset p;
        r.pod(p.mesh); r.pod(p.primitive); r.pod(p.material);
        auto& g = p.geometry;
        r.vec(nodes, kBig);
        g.nodes.resize(nodes.size());
        for (size_t k = 0; k < nodes.size(); ++k) {
            const auto& n = nodes[k];
            auto& d = g.nodes[k];
            d.firstChild = n.firstChild; d.childCount = n.childCount; d.firstIndex = n.firstIndex;
            d.indexCount = n.indexCount; d.materialGroup = n.materialGroup;
            d.geometricError = n.geometricError; d.resident = n.resident != 0;
        }
        r.vec(g.bounds, kBig); r.vec(g.roots, kBig);
        uint32_t seam = 0; r.pod(seam); g.seamCertified = seam != 0; r.pod(g.seamRejectedParents);
        r.vec(g.indices, kBig); r.pod(g.archivedIndexCount);
        r.vec(g.meshlets, kBig); r.vec(g.meshletVertices, kBig); r.vec(g.meshletTriangles, kBig);
        if (r.ok && (g.bounds.size() != g.nodes.size() || !validate(g.nodes, g.roots)))
            return corrupt("STRATA cooked hierarchy is invalid");
        next.primitives.push_back(std::move(p));
    }
    if (info.version>=3) {
        const auto start=r.at;
        for (auto& p:next.primitives) {
            r.vec(p.meshGroups,p.geometry.nodes.size());
            r.vec(p.meshWords,kBig);
            if (!r.ok || !validMeshGroups(p,key.vertexCount))
                return corrupt("invalid STRATA mesh table");
        }
        const auto length=r.at-start;
        uint64_t expected=0;
        if (!r.pod(expected) || expected!=length) return corrupt("invalid STRATA mesh table length");
    }
    if (!r.ok || r.at + 8 != bytes.size()) return corrupt("corrupt STRATA cooked asset");
    out = std::move(next);
    return true;
}

bool writeCookedAsset(const std::string& path, const ModelAsset& asset,
                      const CookKey& key, float buildMs, std::string* error) {
    const std::string bytes = encodeCookedAsset(asset, key, buildMs);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const std::string temp = path + ".tmp";
    FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) return fail(error, "cannot create STRATA cooked file");
    const bool wrote = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (std::fclose(f) != 0 || !wrote) { std::filesystem::remove(temp, ec); return fail(error, "cannot write STRATA cooked file"); }
    std::filesystem::rename(temp, path, ec);
    if (ec) { std::filesystem::remove(temp, ec); return fail(error, "cannot publish STRATA cooked file"); }
    return true;
}

} // namespace aiverse::render::strata
