// Static glTF 2.0 scans, https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_gaussian_splatting
// GPU-TWIN: exempt — file decoding and one-time conversion to SplatCloud at load, never per frame.
#include "SplatImport.h"
#include "../GltfRead.h"
#include "engine/data/Base64.h"
#include "engine/data/Json.h"
#include "engine/spatial/OrientedBox.h"

#include <stdexcept>

namespace aiverse::render::splat {
namespace {

using Bytes = std::span<const uint8_t>;
constexpr auto kExtension = "KHR_gaussian_splatting";

[[noreturn]] void fail(const std::string& reason) { throw std::runtime_error("glTF scan: " + reason); }

size_t indexOf(const Json& value) {
    const double n = value.toDouble(-1);
    if (!value.isNumber() || !(n >= 0 && n <= UINT32_MAX && std::floor(n) == n)) fail("expected a nonnegative integer");
    return size_t(n);
}
size_t offset(const Json& value) { return value.has("byteOffset") ? indexOf(value["byteOffset"]) : 0; }

uint32_t word(Bytes b, size_t i) {
    return uint32_t(b[i]) | (uint32_t(b[i+1]) << 8) | (uint32_t(b[i+2]) << 16) | (uint32_t(b[i+3]) << 24);
}

Json document(Bytes data, Bytes& bin) {
    if (data.size() >= 4 && word(data, 0) == 0x46546c67) {
        if (data.size() < 20 || word(data, 4) != 2 || word(data, 8) != data.size()) fail("invalid GLB header");
        Bytes json;
        for (size_t i = 12; i < data.size();) {
            if (data.size() - i < 8) fail("truncated GLB header");
            const size_t size = word(data, i);
            const uint32_t type = word(data, i+4);
            i += 8;
            if ((size & 3) || size > data.size() - i) fail("bad GLB chunk length");
            if (type == 0x4e4f534a && i == 20) json = data.subspan(i, size);
            else if (type == 0x004e4942 && bin.empty()) bin = data.subspan(i, size);
            else if (type == 0x4e4f534a || type == 0x004e4942) fail("misplaced GLB chunk");
            i += size;
        }
        data = json;
    }
    if (data.empty()) fail("missing JSON");
    Json doc;
    try { doc = Json::parse(std::string(reinterpret_cast<const char*>(data.data()), data.size())); }
    catch (const JsonError&) { fail("invalid JSON"); }
    if (doc["asset"].getStr("version") != "2.0") fail("expected asset.version 2.0");
    for (const auto& ext : doc["extensionsRequired"].items())
        if (ext.str() != kExtension && ext.str() != "KHR_mesh_quantization") fail("unsupported required extension");
    return doc;
}

std::string sidecarName(std::string_view uri) {
    std::string path;
    for (size_t i = 0; i < uri.size(); ++i) {
        char c = uri[i];
        if (c == '%') {
            auto hex = [](char h) {
                if (h >= '0' && h <= '9') return h - '0';
                if (h >= 'a' && h <= 'f') return h - 'a' + 10;
                if (h >= 'A' && h <= 'F') return h - 'A' + 10;
                fail("bad URI escape");
            };
            if (i + 2 >= uri.size()) fail("short URI escape");
            c = char(16 * hex(uri[i+1]) + hex(uri[i+2]));
            i += 2;
        }
        if (uint8_t(c) < 32 || c == ':' || c == '\\' || c == '?' || c == '#') fail("invalid relative buffer URI");
        path += c;
    }
    if (path.empty() || path.front() == '/' || ("/" + path + "/").find("/../") != std::string::npos)
        fail("buffer URI must stay in the scan folder");
    return path;
}

struct Buffers {
    const Json& doc;
    const SplatImportOptions& options;
    Bytes bin;
    struct Buffer { std::vector<uint8_t> decoded; std::string external; Bytes bytes; };
    std::vector<Buffer> cache;

    // Load only buffers referenced by scan attributes. Other primitives can use unrelated resources.
    Bytes buffer(size_t n) {
        if (n >= cache.size()) fail("buffer index out of range");
        auto& b = cache[n];
        if (!b.bytes.empty()) return b.bytes;
        const auto& item = doc["buffers"][n];
        const size_t len = indexOf(item["byteLength"]);
        if (item.has("uri") && !item["uri"].isString()) fail("invalid buffer URI");
        const auto uri = item.getStr("uri");
        if (!item.has("uri")) {
            if (n != 0 || bin.empty() || len > bin.size() || bin.size() - len > 3) fail("missing or invalid GLB binary chunk");
            b.bytes = bin;
        } else if (uri.starts_with("data:")) {
            const size_t comma = uri.find(',');
            if (comma == std::string::npos || !std::string_view(uri).substr(0, comma).ends_with(";base64"))
                fail("expected a base64 buffer");
            auto bytes = data::base64DecodeStrict(std::string_view(uri).substr(comma+1));
            if (!bytes) fail("invalid base64 buffer");
            b.decoded = std::move(*bytes);
            b.bytes = b.decoded;
        } else {
            const auto rel = sidecarName(uri);
            if (!options.readBuffer || !options.readBuffer(rel, b.external)) fail("cannot read external buffer");
            b.bytes = {reinterpret_cast<const uint8_t*>(b.external.data()), b.external.size()};
        }
        if (!len || len > b.bytes.size()) fail("short buffer");
        return b.bytes = b.bytes.first(len);
    }

    struct Stream {
        const uint8_t* start = nullptr;
        size_t stride = 0;
        const uint8_t* row(size_t i) const { return start + stride*i; }
    };
    Stream stream(const Json& ref, size_t count, size_t width, bool allowStride) {
        const auto& v = doc["bufferViews"][indexOf(ref["bufferView"])];
        if (!v.isObject()) fail("bufferView index out of range");
        if (v["extensions"].has("EXT_meshopt_compression") || v["extensions"].has("KHR_meshopt_compression"))
            fail("compressed bufferView is unsupported");
        const auto data = buffer(indexOf(v["buffer"]));
        const size_t base = offset(v), len = indexOf(v["byteLength"]), off = offset(ref);
        const size_t stride = v.has("byteStride") ? indexOf(v["byteStride"]) : width;
        if (v.has("byteStride") && (!allowStride || stride % 4 || stride > 252 || stride < width))
            fail("bad byteStride");
        if (base > data.size() || len > data.size() - base || off > len || width > len - off ||
            count - 1 > (len - off - width) / stride) fail("accessor outside bufferView");
        return {data.data() + base + off, stride};
    }
};

enum class Kind { Position, Scale, Rotation, Opacity, Sh, Index };
struct Field {
    Buffers::Stream dense, indices, values;
    int type = 0, indexType = 0;
    bool normalized = false;
    size_t count = 0, changes = 0;

    Field() = default;
    Field(Buffers& b, const Json& ref, Kind kind, size_t limit) {
        const auto& a = b.doc["accessors"][indexOf(ref)];
        if (!a.isObject()) fail("accessor index out of range");
        count = indexOf(a["count"]);
        if (!count || count > limit) fail("invalid or excessive splat count");
        const int channels = kind == Kind::Index || kind == Kind::Opacity ? 1 : kind == Kind::Rotation ? 4 : 3;
        if (a.getStr("type") != (channels == 1 ? "SCALAR" : channels == 4 ? "VEC4" : "VEC3"))
            fail("wrong attribute shape");
        type = int(indexOf(a["componentType"]));
        if (a.has("normalized") && a["normalized"].type() != Json::Type::Bool) fail("invalid normalized flag");
        normalized = a.getBool("normalized");
        const bool u = type == 5121 || type == 5123, s = type == 5120 || type == 5122;
        bool valid = type == 5126 && !normalized;
        if (kind == Kind::Index) valid = (u || type == 5125) && !normalized;
        if (kind == Kind::Opacity) valid |= u && normalized;
        if (kind == Kind::Scale) valid |= u;
        if (kind == Kind::Rotation) valid |= s && normalized;
        if (kind == Kind::Position && (u || s))
            for (const auto& ext : b.doc["extensionsUsed"].items()) valid |= ext.str() == "KHR_mesh_quantization";
        if (!valid) fail("unsupported attribute component type or normalization");
        const size_t width = size_t(gltf::compSize(type) * channels);
        if (a.has("bufferView")) dense = b.stream(a, count, width, kind != Kind::Index);
        if (a.has("sparse")) {
            const auto& sp = a["sparse"];
            changes = indexOf(sp["count"]);
            if (!changes || changes > count) fail("invalid sparse count");
            indexType = int(indexOf(sp["indices"]["componentType"]));
            if (indexType != 5121 && indexType != 5123 && indexType != 5125) fail("invalid sparse index type");
            indices = b.stream(sp["indices"], changes, size_t(gltf::compSize(indexType)), false);
            values = b.stream(sp["values"], changes, width, false);
            for (size_t i = 0; i < changes; ++i)
                if (target(i) >= count || (i && target(i) <= target(i-1))) fail("bad sparse indices");
        }
        if (!dense.start && !changes) fail("attribute has no backing data");
    }
    size_t target(size_t i) const { return size_t(gltf::readComp(indices.row(i), indexType, false)); }
    const uint8_t* row(size_t i) const {
        if (changes) {
            size_t lo = 0, hi = changes;
            while (lo < hi) {
                const size_t m = (lo + hi) / 2;
                if (target(m) < i) lo = m + 1;
                else hi = m;
            }
            if (lo < changes && target(lo) == i) return values.row(lo);
        }
        return dense.start ? dense.row(i) : nullptr;
    }
    void read(size_t i, float* out, int channels) const {
        const auto* p = row(i);
        for (int c = 0; c < channels; ++c) {
            out[c] = p ? float(gltf::readComp(p + c*gltf::compSize(type), type, normalized)) : 0.0f;
            if (!std::isfinite(out[c])) fail("non-finite attribute");
        }
    }
};

mat4 nodeTransform(const Json& node) {
    auto read = [&](const char* key, float* dst, size_t count) {
        if (!node.has(key)) return;
        const auto& a = node[key];
        if (!a.isArray() || a.size() != count) fail("invalid node transform");
        for (size_t i = 0; i < count; ++i) {
            dst[i] = float(a[i].toDouble());
            if (!a[i].isNumber() || !std::isfinite(dst[i])) fail("invalid node transform component");
        }
    };
    if (node.has("matrix")) {
        if (node.has("rotation") || node.has("translation") || node.has("scale")) fail("both node matrix and TRS");
        mat4 m;
        read("matrix", m.m, 16);
        if (m.m[3] || m.m[7] || m.m[11] || m.m[15] != 1) fail("node matrix must be affine");
        return m;
    }
    float t[3]{}, s[3]{1,1,1}, q[4]{0,0,0,1};
    read("translation", t, 3);
    read("scale", s, 3);
    read("rotation", q, 4);
    const quat r{q[0], q[1], q[2], q[3]};
    if (std::abs(dot(r,r) - 1) > 0.001f) fail("invalid node quaternion");
    return mat4::trs({t[0],t[1],t[2]}, qnormalize(r), {s[0],s[1],s[2]});
}

// Rotate each real SH band by projecting its rotated basis back onto the original one.
// Four Gauss-Legendre heights and eight azimuths integrate products through degree 6.
// The small block matrices are built once per primitive, not per point.
using Bands = std::array<std::array<float, 15>, 15>;
Bands rotateBands(quat rotation, int degree) {
    Bands result{};
    const quat inverse{-rotation.x, -rotation.y, -rotation.z, rotation.w};
    for (float z : {-0.86113631f, -0.33998104f, 0.33998104f, 0.86113631f}) {
        const float weight = (std::abs(z) > 0.5f ? 0.34785485f : 0.65214515f) * 0.7853981634f;
        const float radius = std::sqrt(1 - z*z);
        for (int j = 0; j < 8; ++j) {
            const float a = float(j) * 0.7853981634f;
            const float3 d{radius*std::cos(a), radius*std::sin(a), z}, local = inverse.rotate(d);
            const auto dst = splatShBasis({d.x,d.y,d.z}, degree);
            const auto src = splatShBasis({local.x,local.y,local.z}, degree);
            for (int l = 1; l <= degree; ++l)
                for (int row = shRestCount(l-1); row < shRestCount(l); ++row)
                    for (int col = shRestCount(l-1); col < shRestCount(l); ++col)
                        result[row][col] += weight * dst[row] * src[col];
        }
    }
    return result;
}

// A node with nonuniform scale and a rotated ellipsoid cannot be baked by scaling its
// radii componentwise. Factor A A^T using the engine's symmetric 3x3 eigensolver.
void bakeCovariance(const mat4& world, quat& rotation, float* radii) {
    const auto axes = world * mat4::trs({}, rotation, {radii[0],radii[1],radii[2]});
    spatial::ObbAxes<double> covariance{}, vectors{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                covariance[i][j] += double(axes.at(i,k))*axes.at(j,k);
    spatial::ObbVec<double> values{};
    spatial::obb_detail::jacobiEigen(covariance, values, vectors);
    mat4 basis;
    for (int i = 0; i < 3; ++i) {
        radii[i] = float(std::sqrt(std::max(0.0, values[i])));
        for (int j = 0; j < 3; ++j) basis.at(j,i) = float(vectors[i][j]);
    }
    float3 t, s;
    gltf::decompose(basis, t, rotation, s);
}

struct Primitive {
    mat4 world;
    quat rotation;
    float3 scale;
    Field position, orientation, spread, opacity, indices;
    std::array<Field,16> coefficients;
    int degree = 0;
    size_t count() const { return indices.count ? indices.count : position.count; }

    Primitive(Buffers& b, const Json& primitive, mat4 matrix, size_t limit) : world(matrix) {
        float3 t;
        gltf::decompose(world, t, rotation, scale);
        const auto expected = mat4::trs(t, rotation, scale);
        if (!(scale.x > 0 && scale.y > 0 && scale.z > 0)) fail("singular or mirrored node");
        for (int i = 0; i < 16; ++i)
            if (!std::isfinite(world.m[i]) || !std::isfinite(expected.m[i]) ||
                std::abs(world.m[i]-expected.m[i]) > 0.0001f * std::max(1.0f,std::abs(world.m[i])))
                fail("non-decomposable node matrix");
        if (!primitive.has("mode") || indexOf(primitive["mode"]) != 0) fail("expected POINTS mode");
        if (primitive.has("targets")) fail("morph targets on splats are unsupported");
        const auto& attr = primitive["attributes"];
        if (!attr.has("POSITION")) fail("missing POSITION");
        position = Field(b, attr["POSITION"], Kind::Position, limit);
        auto attribute = [&](const std::string& semantic, Kind kind) {
            if (!attr.has(semantic)) fail("missing " + semantic);
            Field f(b, attr[semantic], kind, position.count);
            if (f.count != position.count) fail("attribute count mismatch");
            return f;
        };
        orientation = attribute("KHR_gaussian_splatting:ROTATION",Kind::Rotation);
        spread = attribute("KHR_gaussian_splatting:SCALE",Kind::Scale);
        opacity = attribute("KHR_gaussian_splatting:OPACITY",Kind::Opacity);
        size_t used = 0;
        for (const auto& pair : attr.members()) if (pair.first.starts_with("KHR_gaussian_splatting:SH_")) ++used;
        if (used != 1 && used != 4 && used != 9 && used != 16) fail("incomplete or unsupported SH degree");
        degree = shDegreeForRestCount(int(used) - 1);
        for (int l = 0; l <= degree; ++l)
            for (int i = 0; i <= 2*l; ++i)
                coefficients[l*l+i] = attribute("KHR_gaussian_splatting:SH_DEGREE_" + std::to_string(l) +
                                                "_COEF_" + std::to_string(i), Kind::Sh);
        if (primitive.has("indices")) indices = Field(b, primitive["indices"], Kind::Index, limit);
    }

    void append(SplatCloud& dst, size_t first) const {
        const int keep = std::min<int>(degree, dst.shDegree);
        const bool rotate = keep && (rotation.x || rotation.y || rotation.z);
        const Bands bands = rotate ? rotateBands(rotation, keep) : Bands{};
        for (size_t i = 0; i < count(); ++i) {
            size_t src = i;
            if (indices.count) {
                const auto* p = indices.row(i);
                src = p ? size_t(gltf::readComp(p, indices.type, false)) : 0;
                if (src >= position.count) fail("vertex index out of range");
            }
            const size_t j = first + i;
            float* pos = &dst.position[3*j], *s = &dst.scale[3*j], *q = &dst.rotation[4*j];
            position.read(src, pos, 3);
            orientation.read(src, q, 4);
            spread.read(src, s, 3);
            opacity.read(src, &dst.opacity[j], 1);
            if (dst.opacity[j] < 0 || dst.opacity[j] > 1 || s[0] < 0 || s[1] < 0 || s[2] < 0)
                fail("opacity or scale out of range");
            const auto point = world.transformPoint({pos[0], pos[1], pos[2]});
            pos[0] = point.x; pos[1] = point.y; pos[2] = point.z;
            quat r{q[0],q[1],q[2],q[3]};
            if (std::abs(dot(r,r) - 1) > 0.02f) fail("invalid splat quaternion");
            r = qnormalize(r);
            if (std::abs(scale.x - scale.y) < scale.x*1e-5f && std::abs(scale.x - scale.z) < scale.x*1e-5f) {
                r = rotation*r;
                for (int k = 0; k < 3; ++k) s[k] *= scale.x;
            } else bakeCovariance(world, r, s);
            for (int k = 0; k < 3; ++k)
                if (!std::isfinite(pos[k]) || !std::isfinite(s[k])) fail("node transform overflow");
            q[0] = r.x; q[1] = r.y; q[2] = r.z; q[3] = r.w;
            coefficients[0].read(src, &dst.shDc[3*j], 3);
            for (int l = 1; l <= keep; ++l) {
                const int start = shRestCount(l-1), end = shRestCount(l);
                float* out = &dst.shRest[dst.restPerSplat()*j];
                float band[7][3];
                for (int k = start; k < end; ++k)
                    coefficients[k+1].read(src, rotate ? band[k-start] : out+3*k, 3);
                if (rotate)
                    for (int row = start; row < end; ++row)
                        for (int k = start; k < end; ++k)
                            for (int c = 0; c < 3; ++c) out[3*row+c] += bands[row][k] * band[k-start][c];
            }
        }
    }
};

} // namespace

SplatImportResult decodeSplatGltf(std::span<const uint8_t> bytes, const SplatImportOptions& options) {
    SplatImportResult result;
    result.format = SplatFormat::Gltf;
    try {
        Bytes bin;
        const Json doc = document(bytes, bin);
        Buffers b{doc, options, bin, {}};
        b.cache.resize(doc["buffers"].size());
        const size_t limit = std::min(options.maxSplats, kMaxSplatsPerCloud);
        struct Scan { const Json* primitive; mat4 matrix; };
        std::vector<Scan> scans;
        std::string space;
        auto mesh = [&](const Json& m, const mat4& matrix, bool skinned) {
            if (!m.isObject()) fail("mesh index out of range");
            for (const auto& p : m["primitives"].items()) {
                const auto& ext = p["extensions"][kExtension];
                if (!p["extensions"].has(kExtension)) continue;
                if (skinned) fail("skinned scans are unsupported");
                if (ext.getStr("kernel") != "ellipse" || (ext.has("projection") && ext.getStr("projection") != "perspective") ||
                    (ext.has("sortingMethod") && ext.getStr("sortingMethod") != "cameraDistance")) fail("unsupported splat profile");
                const auto cs = ext.getStr("colorSpace");
                if (cs != "srgb_rec709_display" && cs != "lin_rec709_display") fail("unsupported color space");
                if (!space.empty() && space != cs) fail("mixed scan color spaces");
                space = cs;
                const Primitive source(b, p, matrix, limit);
                if (source.count() > limit-result.declaredCount) fail("combined splat count exceeds limit");
                result.declaredCount += uint32_t(source.count());
                result.sourceShDegree = std::max(result.sourceShDegree, source.degree);
                scans.push_back({&p, matrix});
            }
        };
        const auto& nodes = doc["nodes"].items();
        std::vector<bool> visited(nodes.size());
        auto visit = [&](auto&& self, size_t i, const mat4& parent, int depth) -> void {
            if (i >= nodes.size() || visited[i] || depth > 256) fail("invalid node hierarchy");
            visited[i] = true;
            const auto& node = nodes[i];
            const mat4 world = parent * nodeTransform(node);
            if (node.has("mesh")) mesh(doc["meshes"][indexOf(node["mesh"])], world, node.has("skin"));
            for (const auto& child : node["children"].items()) self(self, indexOf(child), world, depth+1);
        };
        if (doc.has("scenes")) {
            const auto& scene = doc["scenes"][doc.has("scene") ? indexOf(doc["scene"]) : 0];
            if (!scene.isObject()) fail("invalid scene index");
            for (const auto& root : scene["nodes"].items()) visit(visit, indexOf(root), {}, 0);
        } else if (!nodes.empty()) {
            std::vector<bool> child(nodes.size());
            for (const auto& node : nodes)
                for (const auto& id : node["children"].items()) {
                    if (indexOf(id) >= nodes.size()) fail("invalid child node");
                    child[indexOf(id)] = true;
                }
            for (size_t i = 0; i < nodes.size(); ++i) if (!child[i]) visit(visit, i, {}, 0);
            if (std::find(visited.begin(), visited.end(), false) != visited.end()) fail("cyclic node graph");
        } else {
            for (const auto& m : doc["meshes"].items()) mesh(m, {}, false);
        }
        if (scans.empty()) fail("no KHR_gaussian_splatting primitives in scene");
        if (space == "srgb_rec709_display")
            result.warnings.emplace_back("Preserving display sRGB SH coefficients. The scan renderer assumes linear colour.");
        if (doc.has("animations")) result.warnings.emplace_back("Using the static node pose only.");
        const int keep = std::clamp(options.maxShDegree, 0, result.sourceShDegree);
        result.cloud.resize(result.declaredCount, uint8_t(keep));
        size_t first = 0;
        for (const auto& scan : scans) {
            const Primitive source(b, *scan.primitive, scan.matrix, limit);
            source.append(result.cloud, first);
            first += source.count();
        }
        result.ok = true;
    } catch (const std::bad_alloc&) {
        result.error = "glTF scan: out of memory";
        result.cloud = {};
    } catch (const std::runtime_error& error) {
        result.error = error.what();
        result.cloud = {};
    }
    return result;
}

} // namespace aiverse::render::splat
