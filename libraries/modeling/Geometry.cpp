#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/Generators.h>
#include <aiverselib/modeling/Outline.h>
#include <aiverselib/modeling/SculptDocument.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <array>
#include <numeric>
namespace aiverse::modeling {
namespace {
constexpr float pi = 3.14159265358979323846f;
void budget(const Mesh &m) {
    require(m.vertices.size() <= 500000 && m.indices.size() <= 1500000, "geometry budget exceeded");
}
void finiteMesh(const Mesh &m) {
    for (const auto &v : m.vertices)
        for (float f : {v.pos.x, v.pos.y, v.pos.z, v.nrm.x, v.nrm.y, v.nrm.z, v.uv.x, v.uv.y})
            require(std::isfinite(f) && std::abs(f) <= 1e9f, "geometry contains nonfinite or out-of-range coordinates");
}
void triangle(Mesh &m, float3 a, float3 b, float3 c, float2 ua = {0, 0}, float2 ub = {1, 0}, float2 uc = {0, 1}) {
    auto n = cross(b - a, c - a);
    if (length(n) < 1e-8f)
        return;
    n = normalize(n);
    for (auto pair : {std::pair{a, ua}, std::pair{b, ub}, std::pair{c, uc}}) {
        ModelVertex v{};
        v.pos = pair.first;
        v.nrm = n;
        v.uv = pair.second;
        m.indices.push_back(uint32_t(m.vertices.size()));
        m.vertices.push_back(v);
    }
    budget(m);
}
void quad(Mesh &m, float3 a, float3 b, float3 c, float3 d) {
    triangle(m, a, b, c, {0, 0}, {1, 0}, {1, 1});
    triangle(m, a, c, d, {0, 0}, {1, 1}, {0, 1});
}
} // namespace
Mesh geometry(const Json &s, const std::atomic<bool> *cancel) {
    require(s.isObject(), "geometry must be an object");
    if (cancel && cancel->load())
        throw std::runtime_error("build cancelled");
    Mesh m;
    auto kind = s.getStr("kind", "box");
    auto count = [&](const char *k, int d, int lo, int hi) {
        auto n = s.getInt(k, d);
        require(n >= lo && n <= hi, std::string(k) + " outside limits");
        return int(n);
    };
    int seg = kind == "cable" ? 24 : count("segments", 24, 3, 128);
    float r = number(s["radius"], .5f, "radius"), h = number(s["height"], 1, "height");
    require(r > 0 && h > 0, "radius and height must be positive");
    if (generatorGeometry(s, m)) {   // boxes / skeleton / foliage (Generators.h)
    } else if (kind == "volumeCsg") {
        m = volumeCsgGeometry(s, cancel);
    } else if (kind == "cable") {
        m = cableGeometry(s, cancel);
    } else if (kind == "box" || kind == "bevelBox") {
        auto size = vector3(s["size"], {1, 1, 1}, "size");
        require(size.x > 0 && size.y > 0 && size.z > 0, "size must be positive");
        float bevel = kind == "bevelBox" ? number(s["bevel"], .1f, "bevel") : 0;
        require(bevel >= 0 && bevel < std::min({size.x, size.y, size.z}) * .5f, "bevel exceeds half size");
        int steps = bevel > 0 ? count("steps", 4, 2, 16) : 1;
        for (auto n : {float3{1, 0, 0}, float3{-1, 0, 0}, float3{0, 1, 0}, float3{0, -1, 0}, float3{0, 0, 1},
                       float3{0, 0, -1}}) {
            auto u = normalize(cross(std::abs(n.y) > .5f ? float3{0, 0, 1} : float3{0, 1, 0}, n));
            auto v = cross(n, u);
            auto point = [&](int x, int y) {
                float3 p =
                    mul(n + u * (float(x) / float(steps) * 2 - 1) + v * (float(y) / float(steps) * 2 - 1), size * .5f);
                if (bevel > 0) {
                    float3 inner = size * .5f - float3{bevel, bevel, bevel};
                    float3 q{std::clamp(p.x, -inner.x, inner.x), std::clamp(p.y, -inner.y, inner.y),
                             std::clamp(p.z, -inner.z, inner.z)};
                    p = q + normalize(p - q) * bevel;
                }
                return p;
            };
            for (int y = 0; y < steps; ++y)
                for (int x = 0; x < steps; ++x)
                    quad(m, point(x, y), point(x + 1, y), point(x + 1, y + 1), point(x, y + 1));
        }
    } else if (kind == "sphere" || kind == "cylinder" || kind == "cone") {
        std::vector<float2> p;
        if (kind == "sphere") {
            int rings = count("rings", 12, 3, 128);
            for (int j = 0; j <= rings; ++j) {
                float a = pi * float(j) / float(rings);
                p.push_back({r * std::sin(a), -r * std::cos(a)});
            }
        } else {
            float top = kind == "cone" ? 0 : number(s["topRadius"], r, "topRadius");
            require(top >= 0, "negative top radius");
            p = {{0, -h * .5f}, {r, -h * .5f}, {top, h * .5f}, {0, h * .5f}};
        }
        auto point = [&](float2 q, int k) {
            float a = 2 * pi * float(k) / float(seg);
            return float3{q.x * std::cos(a), q.y, -q.x * std::sin(a)};
        };
        for (size_t j = 0; j + 1 < p.size(); ++j)
            for (int k = 0; k < seg; ++k) {
                auto a = point(p[j], k), b = point(p[j], k + 1), c = point(p[j + 1], k + 1), d = point(p[j + 1], k);
                quad(m, a, b, c, d);
            }
    } else if (kind == "lathe") {
        m = latheGeometry(s);
    } else if (kind == "loft") {
        m = loftGeometry(s);
    } else if (kind == "sweep") {
        m = sweepGeometry(s);
    } else if (kind == "extrude") {
        const std::vector<float3> path{{0, 0, -h * .5f}, {0, 0, h * .5f}};
        m = sweepGeometry(s, &path);
    } else if (kind == "mesh" && s.has("q16")) {
        // Indexed local coordinates in [-1,1]. Little-endian xyz then triangle indices.
        auto data=s["q16"].str();
        auto n=s.getInt("vertexCount");
        require(n>0 && n<=65535 && data.size()>size_t(n)*12 && data.size()<=12*size_t(n+500000)
                && data.size()%12==0,"invalid quantized mesh size");
        size_t cursor=0;
        auto nibble=[&]() -> unsigned {
            char c=data[cursor++];
            if (c>='0' && c<='9') return unsigned(c-'0');
            require(c>='a' && c<='f',"invalid quantized mesh digit");
            return unsigned(c-'a'+10);
        };
        auto word=[&](){
            unsigned a=nibble(),b=nibble(),c=nibble(),d=nibble();
            return (a<<4)|b|(c<<12)|(d<<8);
        };
        auto axis=[&](){return float(word())*(2.f/65535.f)-1.f;};
        m.vertices.resize(size_t(n));
        for (auto& v:m.vertices) v.pos={axis(),axis(),axis()};
        while (cursor<data.size()) {
            auto i=word();
            require(i<unsigned(n),"quantized mesh index out of bounds");
            m.indices.push_back(i);
        }
        modifier(m, Json::parse(R"({"kind":"normals"})"));
    } else if (kind == "mesh") {
        require(s["vertices"].isArray() && s["vertices"].size() <= 500000, "mesh vertices missing or oversized");
        for (auto &p : s["vertices"].items()) {
            ModelVertex v{};
            v.pos = vector3(p, {}, "vertices");
            m.vertices.push_back(v);
        }
        require(s["indices"].isArray() && s["indices"].size() % 3 == 0 && s["indices"].size() <= 1500000,
                "invalid triangle indices");
        for (auto &v : s["indices"].items()) {
            auto i = v.integer(-1);
            require(i >= 0 && size_t(i) < m.vertices.size(), "vertex index out of range");
            m.indices.push_back(uint32_t(i));
        }
        // Preserve attributes across UV cuts of an authored mesh. All
        // arrays use the position index, including any seam duplicates.
        for (const char* name : {"normals", "uvs", "colors"})
            if (s.has(name))
                require(s[name].isArray() && s[name].size() == m.vertices.size(),
                        std::string(name) + " must have one item per vertex");
        if (!s.has("normals")) modifier(m, Json::parse(R"({"kind":"normals"})"));
        for (size_t i = 0; i < m.vertices.size(); ++i) {
            auto& v = m.vertices[i];
            if (s.has("normals")) {
                const auto n = vector3(s["normals"][i], {}, "mesh normal");
                require(length(n) > 1e-6f && std::isfinite(length(n)), "invalid mesh normal");
                v.nrm = normalize(n);
            }
            if (s.has("uvs")) {
                const auto& uv = s["uvs"][i];
                require(uv.isArray() && uv.size() == 2 && uv[0].isNumber() && uv[1].isNumber(),
                        "mesh uv must be [u,v]");
                v.uv = {number(uv[0],0,"mesh u"), number(uv[1],0,"mesh v")};
            }
            if (s.has("colors")) {
                const auto& rgb = s["colors"][i];
                require(rgb.isArray() && rgb.size() == 3, "mesh color must be linear RGB");
                v.color = 0xff000000u;
                for (int c = 0; c < 3; ++c) {
                    const float value = number(rgb[c], -1, "mesh color");
                    require(value >= 0 && value <= 1, "mesh color must be in [0,1]");
                    v.color |= uint32_t(value*255+.5f) << (8*c);
                }
            }
        }
    } else if (kind == "text" || kind == "svg" || kind == "outline") {
        m = outlineGeometry(s, cancel); // 3D text and logos (Outline.cpp)
    } else
        throw std::runtime_error("unknown geometry kind '" + kind + "'");
    require(!m.indices.empty(), "geometry is empty");
    for (auto &op : s["modifiers"].items()) {
        if (cancel && cancel->load())
            throw std::runtime_error("build cancelled");
        modifier(m, op);
    }
    budget(m);
    finiteMesh(m);
    return m;
}
void modifier(Mesh &m, const Json &op) {
    auto kind = op.getStr("kind");
    if (kind == "bevel") {
        bevelConvex(m, number(op["amount"], .05f, "bevel amount"));
    } else if (kind == "bevelEdges" || kind == "fillet") {
        Json o = op;
        if (kind == "fillet" && !o.has("segments")) o.set("segments", Json::number(int64_t(4)));
        bevelEdges(m, o);
    } else if (kind == "symmetrize") {
        symmetrize(m, op);
    } else if (kind == "reflect") {
        reflect(m, op);
    } else if (kind == "smoothSubdivision") {
        smoothSubdivision(m, int(op.getInt("levels", 1)));
    } else if (kind == "transform") {
        auto t = vector3(op["translation"], {}, "geometry translation"),
             s = vector3(op["scale"], {1, 1, 1}, "geometry scale"),
             r = vector3(op["rotation"], {}, "geometry Euler rotation");
        require(s.x > 0 && s.y > 0 && s.z > 0, "geometry scale must be positive");
        auto q = quat::axisAngle({0, 0, 1}, r.z) * quat::axisAngle({0, 1, 0}, r.y) * quat::axisAngle({1, 0, 0}, r.x);
        for (auto &v : m.vertices) {
            v.pos = q.rotate(mul(v.pos, s)) + t;
            v.nrm = normalize(q.rotate({v.nrm.x / s.x, v.nrm.y / s.y, v.nrm.z / s.z}));
        }
    } else if (kind == "mirror" || kind == "array") {
        Mesh src = m;
        int copies = kind == "mirror" ? 1 : int(op.getInt("count", 2)) - 1;
        require(copies >= 0 && copies <= 63, "array count must be 1..64");
        require(src.vertices.size() * size_t(copies + 1) <= 500000, "array exceeds vertex budget");
        auto offset = vector3(op["offset"], {1, 0, 0}, "offset");
        auto axis = op.getStr("axis", "x");
        require(axis == "x" || axis == "y" || axis == "z", "mirror axis must be x/y/z");
        for (int c = 1; c <= copies; ++c) {
            uint32_t base = uint32_t(m.vertices.size());
            for (auto v : src.vertices) {
                if (kind == "array")
                    v.pos = v.pos + offset * float(c);
                else {
                    if (axis == "x") {
                        v.pos.x = -v.pos.x;
                        v.nrm.x = -v.nrm.x;
                    }
                    if (axis == "y") {
                        v.pos.y = -v.pos.y;
                        v.nrm.y = -v.nrm.y;
                    }
                    if (axis == "z") {
                        v.pos.z = -v.pos.z;
                        v.nrm.z = -v.nrm.z;
                    }
                    v.tangent.w = -v.tangent.w;
                }
                m.vertices.push_back(v);
            }
            for (size_t i = 0; i < src.indices.size(); i += 3) {
                m.indices.push_back(base + src.indices[i]);
                m.indices.push_back(base + src.indices[i + (kind == "mirror" ? 2 : 1)]);
                m.indices.push_back(base + src.indices[i + (kind == "mirror" ? 1 : 2)]);
            }
        }
    } else if (kind == "subdivide") {
        int levels = int(op.getInt("levels", 1));
        require(levels >= 1 && levels <= 4, "subdivide levels must be 1..4");
        for (int l = 0; l < levels; ++l) {
            require(m.indices.size() * 4 <= 1500000, "subdivision budget exceeded");
            Mesh out;
            for (size_t i = 0; i < m.indices.size(); i += 3) {
                auto a = m.vertices[m.indices[i]], b = m.vertices[m.indices[i + 1]], c = m.vertices[m.indices[i + 2]];
                auto ab = (a.pos + b.pos) * .5f, bc = (b.pos + c.pos) * .5f, ca = (c.pos + a.pos) * .5f;
                triangle(out, a.pos, ab, ca);
                triangle(out, ab, b.pos, bc);
                triangle(out, ca, bc, c.pos);
                triangle(out, ab, bc, ca);
            }
            m = std::move(out);
        }
    } else if (kind == "simplify") {
        float cell = number(op["cell"], .05f, "cell");
        require(cell >= 1e-5f, "simplification cell must be at least 0.00001");
        std::map<std::array<int64_t, 3>, uint32_t> cells;
        Mesh out;
        std::vector<uint32_t> remap;
        for (auto v : m.vertices) {
            std::array<int64_t, 3> key{int64_t(std::floor(v.pos.x / cell)), int64_t(std::floor(v.pos.y / cell)),
                                       int64_t(std::floor(v.pos.z / cell))};
            auto [it, inserted] = cells.emplace(key, uint32_t(out.vertices.size()));
            if (inserted)
                out.vertices.push_back(v);
            remap.push_back(it->second);
        }
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            auto a = remap[m.indices[i]], b = remap[m.indices[i + 1]], c = remap[m.indices[i + 2]];
            if (a != b && a != c && b != c) {
                out.indices.insert(out.indices.end(), {a, b, c});
            }
        }
        require(!out.indices.empty(), "simplification removed all faces");
        m = std::move(out);
        modifier(m, Json::parse(R"({"kind":"normals"})"));
    } else if (kind == "normals") {
        for (auto &v : m.vertices)
            v.nrm = {};
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            auto &a = m.vertices[m.indices[i]];
            auto &b = m.vertices[m.indices[i + 1]];
            auto &c = m.vertices[m.indices[i + 2]];
            auto n = cross(b.pos - a.pos, c.pos - a.pos);
            a.nrm = a.nrm + n;
            b.nrm = b.nrm + n;
            c.nrm = c.nrm + n;
        }
        for (auto &v : m.vertices)
            v.nrm = length(v.nrm) > 1e-8f ? normalize(v.nrm) : float3{0, 1, 0};
    } else if (kind == "uvAtlas") {
        // One chart per triangle. This deliberately favors predictable non-overlap over seam minimization.
        Mesh out;
        size_t triangles = m.indices.size() / 3;
        int grid = int(std::ceil(std::sqrt(double(triangles))));
        float gap = number(op["padding"], .04f, "atlas padding");
        require(gap >= 0 && gap < .25f, "padding must be 0..0.25");
        for (size_t i = 0; i < triangles; ++i) {
            float x = float(i % size_t(grid)), y = float(i / size_t(grid));
            float2 uv[3] = {{gap, gap}, {1 - gap, gap}, {gap, 1 - gap}};
            for (int k = 0; k < 3; ++k) {
                auto v = m.vertices[m.indices[i * 3 + size_t(k)]];
                v.uv = {(x + uv[k].x) / float(grid), (y + uv[k].y) / float(grid)};
                out.indices.push_back(uint32_t(out.vertices.size()));
                out.vertices.push_back(v);
            }
        }
        m = std::move(out);
    } else if (kind == "uv") {
        auto mode = op.getStr("mode", "box");
        require(mode == "box" || mode == "planar" || mode == "cylindrical", "unknown UV projection");
        float scale = number(op["scale"], 1, "uv scale");
        for (auto &v : m.vertices) {
            auto p = v.pos;
            if (mode == "cylindrical")
                v.uv = {std::atan2(p.z, p.x) / (2 * pi) + .5f, p.y};
            else if (mode == "planar")
                v.uv = {p.x, p.z};
            else if (std::abs(v.nrm.x) > std::abs(v.nrm.y) && std::abs(v.nrm.x) > std::abs(v.nrm.z))
                v.uv = {p.z, p.y};
            else if (std::abs(v.nrm.y) > std::abs(v.nrm.z))
                v.uv = {p.x, p.z};
            else
                v.uv = {p.x, p.y};
            v.uv = {v.uv.x * scale, v.uv.y * scale};
        }
    } else if (!meshOperation(m, op) && !sculptOperation(m, op))
        throw std::runtime_error("unknown modifier '" + kind + "'");
    budget(m);
    finiteMesh(m);
}
} // namespace aiverse::modeling
