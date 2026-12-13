// Modeling library: model from a picture — headless view renders, picture silhouettes, silhouette comparison with hints,
// and silhouette contours / lathe profiles. See <aiverselib/modeling/ImageMatch.h> for the pipeline and GPU twin split.
//
// GPU-TWIN: exempt — shading, connected-component cleanup, boundary chaining and Douglas-Peucker simplification are
// sequential or per-request control work run once per MCP call (catalog modeling.image_contour). Rasterization
// (modeling.view_raster) and silhouette classification / comparison (modeling.silhouette_match) are twinned in
// GpuImageMatch.h.
#include <aiverselib/modeling/ImageMatch.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <numeric>
// PNG output: static stb_image_write copy (Export.cpp has its own static copy for GLB textures).
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace aiverse::modeling {
using render::float3;
namespace {
constexpr float kPi = 3.14159265358979323846f;
Json vec3(float3 v, int decimals = 4) {
    auto a = Json::array();
    for (float c : {v.x, v.y, v.z}) a.push(Json::number(double(c), decimals));
    return a;
}
Json num(double v, int decimals = 4) { return Json::number(v, decimals); }
std::string axisName(float3 v) {
    const char* names[3] = {"X", "Y", "Z"};
    const float c[3] = {v.x, v.y, v.z};
    for (int k = 0; k < 3; ++k)
        if (std::abs(c[k]) > .99f) return std::string(c[k] > 0 ? "+" : "-") + names[k];
    char b[64];
    std::snprintf(b, sizeof b, "(%.2f, %.2f, %.2f)", double(v.x), double(v.y), double(v.z));
    return b;
}
uint8_t srgb(float linear) {
    const float c = std::clamp(linear, 0.f, 1.f);
    const float s = c <= .0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - .055f;
    return uint8_t(std::lround(std::clamp(s, 0.f, 1.f) * 255));
}
} // namespace

ViewSpec viewSpec(const Json& p) {
    ViewSpec s;
    s.view = p.getStr("view", p.has("yaw") || p.has("pitch") ? "custom" : "front");
    static const char* views[] = {"front", "back", "left", "right", "top", "bottom", "iso", "custom"};
    require(std::find_if(std::begin(views), std::end(views), [&](const char* v) { return s.view == v; }) != std::end(views),
            "view must be front, back, left, right, top, bottom, iso or custom");
    s.yaw = number(p["yaw"], s.view == "iso" ? .65f : 0, "yaw");
    s.pitch = number(p["pitch"], s.view == "iso" ? .4f : 0, "pitch");
    const auto projection = p.getStr("projection", s.view == "iso" || s.view == "custom" ? "perspective" : "ortho");
    require(projection == "ortho" || projection == "perspective", "projection must be ortho or perspective");
    s.ortho = projection == "ortho";
    s.fov = number(p["fov"], 43, "fov") * kPi / 180;
    require(s.fov > .05f && s.fov < 3, "fov must be 3..170 degrees");
    s.width = int(p.getInt("width", 512));
    s.height = int(p.getInt("height", s.width));
    require(s.width >= 16 && s.width <= 2048 && s.height >= 16 && s.height <= 2048, "width/height must be 16..2048");
    s.margin = number(p["margin"], .06f, "margin");
    require(s.margin >= 0 && s.margin <= .4f, "margin must be 0..0.4");
    s.outline = p.getBool("outline", true);
    return s;
}

ViewRender renderView(const Model& model, const ViewSpec& spec) {
    ViewRender out;
    struct WorldTri {
        float3 p[3], n[3];
        int node;
        float3 color;
    };
    std::vector<WorldTri> world;
    float3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& node = model.nodes[i];
        out.nodeNames.push_back(node.name);
        if (node.mesh < 0) continue;
        const auto& m = model.bindWorld[i];
        for (const auto& primitive : model.meshes[size_t(node.mesh)].primitives) {
            float3 color{.8f, .8f, .8f};
            if (primitive.material >= 0 && size_t(primitive.material) < model.materials.size()) {
                const auto c = model.materials[size_t(primitive.material)].baseColor;
                color = {c.x, c.y, c.z};
            }
            for (uint32_t j = 0; j + 2 < primitive.indexCount; j += 3) {
                WorldTri t;
                for (int k = 0; k < 3; ++k) {
                    const auto& vx = model.vertices[model.indices[primitive.firstIndex + j + uint32_t(k)]];
                    t.p[k] = m.transformPoint(vx.pos);
                    t.n[k] = render::normalize(m.transformDir(vx.nrm));
                    lo = {std::min(lo.x, t.p[k].x), std::min(lo.y, t.p[k].y), std::min(lo.z, t.p[k].z)};
                    hi = {std::max(hi.x, t.p[k].x), std::max(hi.y, t.p[k].y), std::max(hi.z, t.p[k].z)};
                }
                t.node = int(i);
                t.color = color;
                world.push_back(t);
                require(world.size() <= 2000000, "model has more than 2 million triangles");
            }
        }
    }
    require(!world.empty(), "model has no triangles to render");
    out.low = lo;
    out.high = hi;
    // view orientation (same convention as render::Camera: yaw around Y, pitch up from horizontal, eye on +Z at 0/0)
    float yaw = spec.yaw, pitch = spec.pitch;
    if (spec.view == "front") yaw = 0, pitch = 0;
    else if (spec.view == "back") yaw = kPi, pitch = 0;
    else if (spec.view == "right") yaw = kPi * .5f, pitch = 0;
    else if (spec.view == "left") yaw = -kPi * .5f, pitch = 0;
    else if (spec.view == "top") yaw = 0, pitch = kPi * .5f;
    else if (spec.view == "bottom") yaw = 0, pitch = -kPi * .5f;
    pitch = std::clamp(pitch, -kPi * .5f, kPi * .5f);
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const float3 toEye{std::sin(yaw) * cp, sp, std::cos(yaw) * cp};
    const float3 forward = toEye * -1.f;
    const float3 worldUp = std::abs(cp) < 1e-3f ? float3{-std::sin(yaw) * (sp > 0 ? 1.f : -1.f), 0, -std::cos(yaw) * (sp > 0 ? 1.f : -1.f)}
                                                : float3{0, 1, 0};
    const float3 right = render::normalize(render::cross(forward, worldUp));
    const float3 up = render::cross(right, forward);
    out.right = right;
    out.up = up;
    out.forward = forward;
    const float3 center = (lo + hi) * .5f;
    const float radius = std::max(1e-4f, render::length(hi - lo) * .5f);
    const int W = spec.width, H = spec.height;
    const float aspect = float(W) / float(H);
    // extents of the model in view axes
    float rx0 = 1e30f, rx1 = -1e30f, ry0 = 1e30f, ry1 = -1e30f;
    for (const auto& t : world)
        for (const auto& p : t.p) {
            const float3 d = p - center;
            rx0 = std::min(rx0, render::dot(d, right));
            rx1 = std::max(rx1, render::dot(d, right));
            ry0 = std::min(ry0, render::dot(d, up));
            ry1 = std::max(ry1, render::dot(d, up));
        }
    const float fill = 1 - 2 * spec.margin;
    out.triangles.reserve(world.size());
    out.triangleNode.reserve(world.size());
    std::vector<size_t> keptWorld;
    keptWorld.reserve(world.size());
    auto addTri = [&](const float sx[3], const float sy[3], const float sz[3], size_t worldIndex) {
        keptWorld.push_back(worldIndex);
        const int node = world[worldIndex].node;

        ScreenTriangle t{};
        for (int k = 0; k < 3; ++k) t[size_t(k)] = {sx[k], sy[k], sz[k], 0};
        t[3] = {std::min({sx[0], sx[1], sx[2]}), std::min({sy[0], sy[1], sy[2]}), std::max({sx[0], sx[1], sx[2]}), std::max({sy[0], sy[1], sy[2]})};
        out.triangles.push_back(t);
        out.triangleNode.push_back(node);
    };
    auto camera = Json::object();
    if (spec.ortho) {
        const float cx = (rx0 + rx1) * .5f, cy = (ry0 + ry1) * .5f;
        const float halfH = std::max({(ry1 - ry0) * .5f, (rx1 - rx0) * .5f / aspect, radius * 1e-3f}) / fill;
        const float halfW = halfH * aspect;
        out.metresPerPixel = 2 * halfH / float(H);
        for (size_t w = 0; w < world.size(); ++w) {
            const auto& t = world[w];
            float sx[3], sy[3], sz[3];
            for (int k = 0; k < 3; ++k) {
                const float3 d = t.p[k] - center;
                sx[k] = ((render::dot(d, right) - cx) / halfW * .5f + .5f) * float(W);
                sy[k] = (.5f - (render::dot(d, up) - cy) / halfH * .5f) * float(H);
                sz[k] = (render::dot(d, forward) + radius * 1.01f) / (radius * 2.02f);
            }
            addTri(sx, sy, sz, w);
        }
        camera.set("metresPerPixel", num(out.metresPerPixel, 6));
    } else {
        const float tanHalf = std::tan(spec.fov * .5f);
        const float dist = radius * 1.04f / (std::sin(spec.fov * .5f) * fill) / std::min(1.f, aspect);
        const float3 eye = center - forward * dist;
        const float zNear = std::max(dist - radius * 1.02f, radius * 1e-3f), zFar = dist + radius * 1.02f;
        for (size_t w = 0; w < world.size(); ++w) {
            const auto& t = world[w];
            float sx[3], sy[3], sz[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const float3 d = t.p[k] - eye;
                const float zv = render::dot(d, forward);
                if (zv <= zNear * .5f) ok = false;
                const float iz = 1 / std::max(zv, 1e-9f);
                sx[k] = (render::dot(d, right) * iz / (tanHalf * aspect) * .5f + .5f) * float(W);
                sy[k] = (.5f - render::dot(d, up) * iz / tanHalf * .5f) * float(H);
                sz[k] = (1 / zNear - iz) / (1 / zNear - 1 / zFar);
            }
            if (ok) addTri(sx, sy, sz, w);
        }
        camera.set("eye", vec3(eye));
        camera.set("fov", num(double(spec.fov * 180 / kPi), 2));
    }
    out.raster = rasterizeView(out.triangles, W, H);
    // shading: flat Lambert with a key light from the upper left of the viewer, base colours, dark part edges
    const float3 light = render::normalize(forward * -.75f + up * .55f - right * .35f);
    out.rgba.assign(size_t(W) * size_t(H) * 4, 0);
    // smooth shading from interpolated vertex normals (screen-space barycentrics), facing the viewer
    auto shade = [&](size_t t, float px, float py) {
        const auto& st = out.triangles[t];
        const auto& wt = world[keptWorld[t]];
        const float x0 = st[0][0], y0 = st[0][1], x1 = st[1][0], y1 = st[1][1], x2 = st[2][0], y2 = st[2][1];
        const float e0 = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
        const float e1 = (x2 - x1) * (py - y1) - (y2 - y1) * (px - x1);
        const float e2 = (x0 - x2) * (py - y2) - (y0 - y2) * (px - x2);
        const float area = e0 + e1 + e2;
        float3 n = area != 0 ? render::normalize(wt.n[0] * (e1 / area) + wt.n[1] * (e2 / area) + wt.n[2] * (e0 / area)) : wt.n[0];
        const float3 face = render::normalize(render::cross(wt.p[1] - wt.p[0], wt.p[2] - wt.p[0]));
        if (render::length(n) < .5f) n = face;
        if (render::dot(n, forward) > 0) n = n * -1.f;
        const float k = .32f + .68f * std::max(0.f, render::dot(n, light));
        return wt.color * k;
    };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = size_t(y) * size_t(W) + size_t(x);
            uint8_t* px = &out.rgba[i * 4];
            const int t = out.raster.triangle[i];
            if (t < 0) {
                const uint8_t g = uint8_t(244 - (y * 14) / H);
                px[0] = px[1] = px[2] = g;
                px[3] = 255;
                continue;
            }
            float3 c = shade(size_t(t), float(x) + .5f, float(y) + .5f);
            if (spec.outline) {
                bool edge = false;
                const int node = out.triangleNode[size_t(t)];
                const float z = out.raster.depth[i];
                const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
                for (int k = 0; k < 4 && !edge; ++k) {
                    if (nx[k] < 0 || ny[k] < 0 || nx[k] >= W || ny[k] >= H) {
                        edge = true;
                        continue;
                    }
                    const size_t j = size_t(ny[k]) * size_t(W) + size_t(nx[k]);
                    const int u = out.raster.triangle[j];
                    if (u < 0 || out.triangleNode[size_t(u)] != node || std::abs(out.raster.depth[j] - z) > .015f) edge = true;
                }
                if (edge) c = c * .3f;
            }
            px[0] = srgb(c.x);
            px[1] = srgb(c.y);
            px[2] = srgb(c.z);
            px[3] = 255;
        }
    camera.set("view", Json::string(spec.view));
    camera.set("projection", Json::string(spec.ortho ? "ortho" : "perspective"));
    camera.set("yaw", num(double(yaw), 4));
    camera.set("pitch", num(double(pitch), 4));
    camera.set("screenRight", Json::string(axisName(right)));
    camera.set("screenUp", Json::string(axisName(up)));
    camera.set("lookDirection", Json::string(axisName(forward)));
    camera.set("width", Json::number(int64_t(W)));
    camera.set("height", Json::number(int64_t(H)));
    out.camera = camera;
    return out;
}

// ---------------------------------------------------------------- pictures
bool decodeReferenceImage(const std::string& bytes, std::vector<uint8_t>& rgba, int& width, int& height, std::string& error) {
    render::Image image;
    if (bytes.empty() || !render::decodeTextureGraphRaster(bytes, size_t(4096) * 4096, image) || image.rgba.empty()) {
        error = "picture must be a PNG or JPEG of at most 4096 x 4096 pixels";
        return false;
    }
    width = image.width;
    height = image.height;
    rgba = std::move(image.rgba);
    return rgba.size() == size_t(width) * size_t(height) * 4;
}

Silhouette extractSilhouette(const std::vector<uint8_t>& rgba, int width, int height, const Json& o) {
    require(width > 0 && height > 0 && rgba.size() == size_t(width) * size_t(height) * 4, "picture size mismatch");
    Silhouette s;
    s.width = width;
    s.height = height;
    const size_t n = size_t(width) * size_t(height);
    auto packed = [&](size_t i) {
        return uint32_t(rgba[i * 4]) | uint32_t(rgba[i * 4 + 1]) << 8 | uint32_t(rgba[i * 4 + 2]) << 16 | uint32_t(rgba[i * 4 + 3]) << 24;
    };
    std::string mode = o.getStr("mode", "auto");
    require(mode == "auto" || mode == "alpha" || mode == "color", "mode must be auto, alpha or color");
    size_t transparent = 0;
    for (size_t i = 0; i < n; ++i) transparent += rgba[i * 4 + 3] < 128;
    if (mode == "auto") mode = transparent > n / 100 ? "alpha" : "color";
    const int threshold = int(o.getInt("threshold", 48));
    require(threshold >= 1 && threshold <= 255, "threshold must be 1..255");
    s.classify.threshold2 = uint32_t(threshold * threshold);
    s.classify.alphaMode = mode == "alpha" ? 1u : 0u;
    if (mode == "color") {
        if (o["background"].isArray() && o["background"].size() >= 3) {
            uint32_t c = 0xff000000u;
            for (int k = 0; k < 3; ++k) c |= uint32_t(std::clamp(int(o["background"][size_t(k)].integer(255)), 0, 255)) << (8 * k);
            s.classify.background = c;
        } else {
            // median of the border pixels per channel
            std::array<std::vector<uint8_t>, 3> ch;
            auto take = [&](int x, int y) {
                const size_t i = size_t(y) * size_t(width) + size_t(x);
                for (int k = 0; k < 3; ++k) ch[size_t(k)].push_back(rgba[i * 4 + size_t(k)]);
            };
            for (int x = 0; x < width; ++x) take(x, 0), take(x, height - 1);
            for (int y = 1; y + 1 < height; ++y) take(0, y), take(width - 1, y);
            uint32_t c = 0xff000000u;
            for (int k = 0; k < 3; ++k) {
                auto& v = ch[size_t(k)];
                std::nth_element(v.begin(), v.begin() + ptrdiff_t(v.size() / 2), v.end());
                c |= uint32_t(v[v.size() / 2]) << (8 * k);
            }
            s.classify.background = c;
            size_t agree = 0;
            // border agreement (recomputed from the image, the channels above were reordered by nth_element)
            size_t border = 0;
            auto agreeAt = [&](int x, int y) {
                ++border;
                ClassifyParams p = s.classify;
                p.alphaMode = 0;
                agree += classifySilhouettePixel(packed(size_t(y) * size_t(width) + size_t(x)) | 0xff000000u, p) == 0;
            };
            for (int x = 0; x < width; ++x) agreeAt(x, 0), agreeAt(x, height - 1);
            for (int y = 1; y + 1 < height; ++y) agreeAt(0, y), agreeAt(width - 1, y);
            if (agree * 10 < border * 7)
                s.notes.push_back("background is not a plain colour; use a picture with a plain or transparent background, or set background");
        }
    }
    s.mask.assign(n, 0);
    for (size_t i = 0; i < n; ++i) s.mask[i] = uint8_t(classifySilhouettePixel(packed(i), s.classify));
    // connected components (4-neighbour): drop specks, optionally keep the largest
    std::vector<int32_t> label(n, -1);
    std::vector<size_t> sizes;
    std::vector<size_t> stack;
    size_t foreground = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!s.mask[i] || label[i] >= 0) continue;
        const int32_t id = int32_t(sizes.size());
        size_t count = 0;
        stack.push_back(i);
        label[i] = id;
        while (!stack.empty()) {
            const size_t k = stack.back();
            stack.pop_back();
            ++count;
            const int x = int(k % size_t(width)), y = int(k / size_t(width));
            const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
            for (int q = 0; q < 4; ++q) {
                if (nx[q] < 0 || ny[q] < 0 || nx[q] >= width || ny[q] >= height) continue;
                const size_t j = size_t(ny[q]) * size_t(width) + size_t(nx[q]);
                if (s.mask[j] && label[j] < 0) {
                    label[j] = id;
                    stack.push_back(j);
                }
            }
        }
        sizes.push_back(count);
        foreground += count;
    }
    const float minArea = number(o["minArea"], .002f, "minArea");
    require(minArea >= 0 && minArea <= .5f, "minArea must be 0..0.5");
    const size_t minimum = std::max<size_t>(16, size_t(double(foreground) * minArea));
    size_t largest = 0;
    for (size_t k = 1; k < sizes.size(); ++k)
        if (sizes[k] > sizes[largest]) largest = k;
    const bool keepLargest = o.getBool("keepLargest", false);
    size_t dropped = 0;
    for (size_t i = 0; i < n; ++i)
        if (s.mask[i]) {
            const size_t c = size_t(label[i]);
            if ((keepLargest && c != largest) || sizes[c] < minimum) {
                s.mask[i] = 0;
                ++dropped;
            }
        }
    if (dropped) s.notes.push_back("removed " + std::to_string(dropped) + " pixels of small specks" + (keepLargest ? " and smaller parts" : ""));
    if (o.getBool("fillHoles", false)) {
        std::vector<uint8_t> outside(n, 0);
        for (int x = 0; x < width; ++x)
            for (int y : {0, height - 1})
                if (!s.mask[size_t(y) * size_t(width) + size_t(x)]) stack.push_back(size_t(y) * size_t(width) + size_t(x));
        for (int y = 0; y < height; ++y)
            for (int x : {0, width - 1})
                if (!s.mask[size_t(y) * size_t(width) + size_t(x)]) stack.push_back(size_t(y) * size_t(width) + size_t(x));
        for (size_t k : stack) outside[k] = 1;
        while (!stack.empty()) {
            const size_t k = stack.back();
            stack.pop_back();
            const int x = int(k % size_t(width)), y = int(k / size_t(width));
            const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
            for (int q = 0; q < 4; ++q) {
                if (nx[q] < 0 || ny[q] < 0 || nx[q] >= width || ny[q] >= height) continue;
                const size_t j = size_t(ny[q]) * size_t(width) + size_t(nx[q]);
                if (!s.mask[j] && !outside[j]) {
                    outside[j] = 1;
                    stack.push_back(j);
                }
            }
        }
        for (size_t i = 0; i < n; ++i)
            if (!s.mask[i] && !outside[i]) s.mask[i] = 1;
    }
    s.minX = width;
    s.minY = height;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (s.mask[size_t(y) * size_t(width) + size_t(x)]) {
                ++s.pixels;
                s.minX = std::min(s.minX, x);
                s.maxX = std::max(s.maxX, x);
                s.minY = std::min(s.minY, y);
                s.maxY = std::max(s.maxY, y);
            }
    if (!s.pixels) s.notes.push_back("no foreground found: lower threshold or set background / mode");
    s.notes.insert(s.notes.begin(), std::string("mode ") + (s.classify.alphaMode ? "alpha (transparent background)" : "background colour"));
    return s;
}

namespace {
struct Box {
    int minX = 1 << 30, minY = 1 << 30, maxX = -1, maxY = -1;
    bool empty() const { return maxX < 0; }
    int w() const { return maxX - minX + 1; }
    int h() const { return maxY - minY + 1; }
};
Box maskBox(const std::vector<uint32_t>& mask, int width, int height) {
    Box b;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (mask[size_t(y) * size_t(width) + size_t(x)]) {
                b.minX = std::min(b.minX, x);
                b.maxX = std::max(b.maxX, x);
                b.minY = std::min(b.minY, y);
                b.maxY = std::max(b.maxY, y);
            }
    return b;
}
} // namespace

bool silhouetteMapping(const std::vector<uint32_t>& modelMask, int width, int height, const Silhouette& p, const std::string& fit,
                       std::vector<uint32_t>& mapX, std::vector<uint32_t>& mapY) {
    require(fit == "height" || fit == "width" || fit == "stretch", "fit must be height, width or stretch");
    const Box m = maskBox(modelMask, width, height);
    if (m.empty() || !p.pixels) return false;
    const int pw = p.maxX - p.minX + 1, ph = p.maxY - p.minY + 1;
    double sx, sy;
    if (fit == "height") sx = sy = double(ph) / m.h();
    else if (fit == "width") sx = sy = double(pw) / m.w();
    else sx = double(pw) / m.w(), sy = double(ph) / m.h();
    mapX.assign(size_t(width), 0xffffffffu);
    mapY.assign(size_t(height), 0xffffffffu);
    const double mcx = (m.minX + m.maxX + 1) * .5, pcx = (p.minX + p.maxX + 1) * .5;
    for (int x = 0; x < width; ++x) {
        const double v = fit == "stretch" ? p.minX + (x + .5 - m.minX) * sx : pcx + (x + .5 - mcx) * sx;
        const long r = long(std::floor(v));
        if (r >= 0 && r < p.width) mapX[size_t(x)] = uint32_t(r);
    }
    for (int y = 0; y < height; ++y) {   // bottoms aligned
        const double v = p.maxY + 1 + (y + .5 - (m.maxY + 1)) * sy;
        const long r = long(std::floor(v));
        if (r >= 0 && r < p.height) mapY[size_t(y)] = uint32_t(r);
    }
    return true;
}

Json matchSilhouettes(const ViewRender& render, const Silhouette& picture, const Json& o, std::vector<uint8_t>* overlay) {
    const int W = render.raster.width, H = render.raster.height;
    std::vector<uint32_t> modelMask(size_t(W) * size_t(H));
    for (size_t i = 0; i < modelMask.size(); ++i) modelMask[i] = render.raster.triangle[i] >= 0 ? 1u : 0u;
    std::vector<uint32_t> pictureMask(picture.mask.begin(), picture.mask.end());
    const std::string fit = o.getStr("fit", "height");
    std::vector<uint32_t> mapX, mapY;
    auto report = Json::object();
    if (!silhouetteMapping(modelMask, W, H, picture, fit, mapX, mapY)) {
        report.set("error", Json::string(picture.pixels ? "model is not visible in this view" : "no silhouette in the picture"));
        return report;
    }
    const auto c = compareMasks(modelMask, W, H, pictureMask, picture.width, mapX, mapY);
    const Box m = maskBox(modelMask, W, H);
    const double both = c.counts[1], mo = c.counts[2], po = c.counts[3];
    const double iou = both / std::max(1.0, both + mo + po);
    const float mpp = render.metresPerPixel;
    const int pw = picture.maxX - picture.minX + 1, ph = picture.maxY - picture.minY + 1;
    const double modelAspect = double(m.w()) / m.h(), pictureAspect = double(pw) / ph;
    report.set("iou", num(iou, 4));
    report.set("fit", Json::string(fit));
    report.set("screenRight", render.camera["screenRight"]);
    report.set("screenUp", render.camera["screenUp"]);
    auto model = Json::object();
    model.set("aspect", num(modelAspect, 4));
    if (mpp > 0) {
        auto size = Json::array();
        size.push(num(m.w() * mpp, 4));
        size.push(num(m.h() * mpp, 4));
        model.set("size", size);
    }
    report.set("model", model);
    auto pic = Json::object();
    pic.set("aspect", num(pictureAspect, 4));
    report.set("picture", pic);
    auto scale = Json::object();   // multiply the model's screen-right / screen-up size by these to match the picture
    scale.set("right", num(fit == "width" ? 1.0 : pictureAspect / modelAspect, 4));
    scale.set("up", num(fit == "width" ? modelAspect / pictureAspect : 1.0, 4));
    report.set("scale", scale);
    std::vector<std::pair<double, std::string>> hints;
    const double aspectRatio = pictureAspect / modelAspect;
    if (std::abs(aspectRatio - 1) > .05) {
        char b[256];
        std::snprintf(b, sizeof b, "proportions: the picture is %.0f%% %s relative to its height; scale the model along screen right (%s) by %.2f",
                      std::abs(aspectRatio - 1) * 100, aspectRatio > 1 ? "wider" : "narrower", render.camera.getStr("screenRight").c_str(),
                      aspectRatio);
        hints.push_back({std::abs(aspectRatio - 1) * 2, b});
    }
    // bands from the bottom of the model along screen up: mean widths and edges
    const int bands = std::clamp(int(o.getInt("bands", 10)), 2, 50);
    auto bandArray = Json::array();
    auto metres = [&](double pixels) { return mpp > 0 ? num(pixels * mpp, 4) : Json(); };
    for (int b = 0; b < bands; ++b) {
        const int yHi = m.maxY - int(std::floor(double(b) * m.h() / bands)), yLo = m.maxY - int(std::floor(double(b + 1) * m.h() / bands)) + 1;
        double mw = 0, pwid = 0, ml = 0, mr = 0, pl = 0, pr = 0;
        int mrows = 0, prows = 0;
        for (int y = std::max(0, yLo); y <= std::min(H - 1, yHi); ++y) {
            const uint32_t* r = &c.rows[size_t(y) * 4];
            if (r[1]) {
                mw += r[1] - r[0] + 1;
                ml += r[0];
                mr += r[1];
                ++mrows;
            }
            if (r[3]) {
                pwid += r[3] - r[2] + 1;
                pl += r[2];
                pr += r[3];
                ++prows;
            }
        }
        auto e = Json::object();
        const double from = double(b) / bands, to = double(b + 1) / bands;
        e.set("from", num(from, 3));
        e.set("to", num(to, 3));
        if (mpp > 0) {
            e.set("fromMetres", metres(from * m.h()));
            e.set("toMetres", metres(to * m.h()));
        }
        if (mrows) e.set("modelWidth", mpp > 0 ? metres(mw / mrows) : num(mw / mrows, 1));
        if (prows) e.set("pictureWidth", mpp > 0 ? metres(pwid / prows) : num(pwid / prows, 1));
        if (mrows && prows) {
            const double ratio = (pwid / prows) / (mw / mrows);
            e.set("ratio", num(ratio, 3));
            const double dl = (ml / mrows - pl / prows), dr = (pr / prows - mr / mrows);   // + = picture extends farther
            e.set("leftEdge", mpp > 0 ? metres(dl) : num(dl, 1));
            e.set("rightEdge", mpp > 0 ? metres(dr) : num(dr, 1));
            if (std::abs(ratio - 1) > .1) {
                char t[320];
                if (mpp > 0)
                    std::snprintf(t, sizeof t, "%.2f-%.2f m from the bottom (screen up %s): picture is %.0f%% %s (%.3f m vs model %.3f m)",
                                  from * m.h() * mpp, to * m.h() * mpp, render.camera.getStr("screenUp").c_str(), std::abs(ratio - 1) * 100,
                                  ratio > 1 ? "wider" : "narrower", pwid / prows * mpp, mw / mrows * mpp);
                else
                    std::snprintf(t, sizeof t, "%.0f-%.0f%% of the height from the bottom: picture is %.0f%% %s", from * 100, to * 100,
                                  std::abs(ratio - 1) * 100, ratio > 1 ? "wider" : "narrower");
                hints.push_back({std::abs(ratio - 1), t});
            }
        } else if (prows && !mrows) {
            char t[200];
            std::snprintf(t, sizeof t, "%.0f-%.0f%% of the height from the bottom: the picture has shape there, the model has none", from * 100, to * 100);
            hints.push_back({1.5, t});
        } else if (mrows && !prows) {
            char t[200];
            std::snprintf(t, sizeof t, "%.0f-%.0f%% of the height from the bottom: the model has parts the picture does not show", from * 100, to * 100);
            hints.push_back({1.5, t});
        }
        bandArray.push(e);
    }
    report.set("bands", bandArray);
    // columns across screen right: mean heights of the top edge
    auto columnArray = Json::array();
    for (int b = 0; b < bands; ++b) {
        const int x0 = m.minX + int(std::floor(double(b) * m.w() / bands)), x1 = m.minX + int(std::floor(double(b + 1) * m.w() / bands)) - 1;
        double mt = 0, pt = 0;
        int mc = 0, pc = 0;
        for (int x = std::max(0, x0); x <= std::min(W - 1, x1); ++x) {
            const uint32_t* r = &c.cols[size_t(x) * 4];
            if (r[1]) mt += m.maxY + 1 - double(r[0] - 1), ++mc;   // height of the top edge above the model bottom
            if (r[3]) pt += m.maxY + 1 - double(r[2] - 1), ++pc;
        }
        auto e = Json::object();
        e.set("from", num(double(b) / bands, 3));
        e.set("to", num(double(b + 1) / bands, 3));
        if (mc) e.set("modelTop", mpp > 0 ? metres(mt / mc) : num(mt / mc, 1));
        if (pc) e.set("pictureTop", mpp > 0 ? metres(pt / pc) : num(pt / pc, 1));
        if (mc && pc) {
            const double ratio = (pt / pc) / (mt / mc);
            e.set("ratio", num(ratio, 3));
            if (std::abs(ratio - 1) > .1) {
                char t[320];
                std::snprintf(t, sizeof t, "%.0f-%.0f%% across (screen right %s): the picture's top is %.0f%% %s%s", b * 100.0 / bands,
                              (b + 1) * 100.0 / bands, render.camera.getStr("screenRight").c_str(), std::abs(ratio - 1) * 100,
                              ratio > 1 ? "higher" : "lower", "");
                hints.push_back({std::abs(ratio - 1) * .9, t});
            }
        }
        columnArray.push(e);
    }
    report.set("columns", columnArray);
    std::stable_sort(hints.begin(), hints.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    auto hintArray = Json::array();
    if (iou >= .92) hintArray.push(Json::string("silhouettes match well (IoU " + std::to_string(int(std::lround(iou * 100))) + "%); refine details or check other views"));
    for (size_t k = 0; k < hints.size() && k < 8; ++k) hintArray.push(Json::string(hints[k].second));
    report.set("hints", hintArray);
    auto counts = Json::object();
    counts.set("both", Json::number(int64_t(both)));
    counts.set("modelOnly", Json::number(int64_t(mo)));
    counts.set("pictureOnly", Json::number(int64_t(po)));
    report.set("pixels", counts);
    if (overlay) {
        *overlay = render.rgba;
        for (size_t i = 0; i < c.classes.size(); ++i) {
            uint8_t* px = &(*overlay)[i * 4];
            if (c.classes[i] == 3) px[0] = 228, px[1] = 64, px[2] = 64;
            else if (c.classes[i] == 2) px[0] = uint8_t((px[0] + 50) / 2), px[1] = uint8_t((px[1] + 110) / 2), px[2] = uint8_t((px[2] + 240) / 2);
        }
    }
    return report;
}

// ---------------------------------------------------------------- contours
namespace {
using Pt = std::array<int, 2>;
void simplify(const std::vector<Pt>& in, size_t a, size_t b, float tol, std::vector<char>& keep) {
    if (b <= a + 1) return;
    const double ax = in[a][0], ay = in[a][1], bx = in[b][0], by = in[b][1];
    const double len = std::hypot(bx - ax, by - ay);
    double worst = -1;
    size_t at = a;
    for (size_t k = a + 1; k < b; ++k) {
        const double d = len > 0 ? std::abs((in[k][0] - ax) * (by - ay) - (in[k][1] - ay) * (bx - ax)) / len : std::hypot(in[k][0] - ax, in[k][1] - ay);
        if (d > worst) worst = d, at = k;
    }
    if (worst > tol) {
        keep[at] = 1;
        simplify(in, a, at, tol, keep);
        simplify(in, at, b, tol, keep);
    }
}
} // namespace

Json silhouetteContours(const Silhouette& p, float height, float tolerance) {
    require(height > 0 && height <= 1000, "height must be 0..1000 m");
    require(tolerance >= .25f && tolerance <= 20, "tolerance must be 0.25..20 pixels");
    require(p.pixels > 0, "no silhouette");
    const int W = p.width, H = p.height;
    auto fg = [&](int x, int y) { return x >= 0 && y >= 0 && x < W && y < H && p.mask[size_t(y) * size_t(W) + size_t(x)]; };
    // directed boundary edges between pixel corners (clockwise on screen around the foreground)
    const size_t stride = size_t(W) + 1;
    std::vector<std::array<uint32_t, 2>> out((size_t(W) + 1) * (size_t(H) + 1), {0xffffffffu, 0xffffffffu});
    std::vector<uint32_t> edgeFrom, edgeTo;
    auto corner = [&](int x, int y) { return uint32_t(size_t(y) * stride + size_t(x)); };
    auto add = [&](uint32_t a, uint32_t b) {
        auto& slot = out[a];
        (slot[0] == 0xffffffffu ? slot[0] : slot[1]) = uint32_t(edgeFrom.size());
        edgeFrom.push_back(a);
        edgeTo.push_back(b);
    };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (!fg(x, y)) continue;
            if (!fg(x, y - 1)) add(corner(x, y), corner(x + 1, y));
            if (!fg(x + 1, y)) add(corner(x + 1, y), corner(x + 1, y + 1));
            if (!fg(x, y + 1)) add(corner(x + 1, y + 1), corner(x, y + 1));
            if (!fg(x - 1, y)) add(corner(x, y + 1), corner(x, y));
        }
    require(edgeFrom.size() <= 4000000, "silhouette boundary too long");
    std::vector<char> used(edgeFrom.size(), 0);
    const float scale = height / float(p.maxY - p.minY + 1);
    const float cx = (p.minX + p.maxX + 1) * .5f;
    auto contours = Json::array();
    size_t points = 0;
    for (size_t e0 = 0; e0 < edgeFrom.size(); ++e0) {
        if (used[e0]) continue;
        std::vector<Pt> loop;
        size_t e = e0;
        while (!used[e]) {
            used[e] = 1;
            const uint32_t a = edgeFrom[e], b = edgeTo[e];
            loop.push_back({int(a % stride), int(a / stride)});
            // next edge from b: when two leave a corner (diagonal touch), take the one turning right (keeps loops apart)
            const auto& slot = out[b];
            size_t next = slot[0];
            if (slot[1] != 0xffffffffu) {
                const int dx = int(b % stride) - int(a % stride), dy = int(b / stride) - int(a / stride);
                for (uint32_t cand : {slot[0], slot[1]}) {
                    if (used[cand]) continue;
                    const int ex = int(edgeTo[cand] % stride) - int(b % stride), ey = int(edgeTo[cand] / stride) - int(b / stride);
                    if (dx * ey - dy * ex > 0) next = cand;   // right turn on screen (y down)
                }
                if (used[next]) next = used[slot[0]] ? slot[1] : slot[0];
            }
            if (next == 0xffffffffu) break;
            e = next;
        }
        if (loop.size() < 4) continue;
        // drop collinear corners, then Douglas-Peucker on the closed loop split at its two farthest points
        std::vector<Pt> corners;
        for (size_t k = 0; k < loop.size(); ++k) {
            const auto& pa = loop[(k + loop.size() - 1) % loop.size()];
            const auto& pb = loop[k];
            const auto& pc = loop[(k + 1) % loop.size()];
            if ((pb[0] - pa[0]) * (pc[1] - pb[1]) - (pb[1] - pa[1]) * (pc[0] - pb[0]) != 0) corners.push_back(pb);
        }
        if (corners.size() < 3) continue;
        size_t far = 0;
        double best = -1;
        for (size_t k = 0; k < corners.size(); ++k) {
            const double d = std::hypot(corners[k][0] - corners[0][0], corners[k][1] - corners[0][1]);
            if (d > best) best = d, far = k;
        }
        std::vector<Pt> closed(corners);
        closed.push_back(corners[0]);
        std::vector<char> keep(closed.size(), 0);
        keep[0] = keep[far] = keep[closed.size() - 1] = 1;
        simplify(closed, 0, far, tolerance, keep);
        simplify(closed, far, closed.size() - 1, tolerance, keep);
        auto contour = Json::array();
        for (size_t k = 0; k + 1 < closed.size(); ++k)
            if (keep[k]) {
                auto pt = Json::array();
                pt.push(num((closed[k][0] - cx) * scale, 5));
                pt.push(num((p.maxY + 1 - closed[k][1]) * scale, 5));
                contour.push(pt);
            }
        if (contour.size() >= 3) {
            points += contour.size();
            contours.push(contour);
        }
        require(contours.size() <= 4096 && points <= 200000, "silhouette has too many contours; raise minArea or tolerance");
    }
    return contours;
}

Json latheProfile(const Silhouette& p, float height, int samples) {
    require(height > 0 && height <= 1000, "height must be 0..1000 m");
    require(samples >= 4 && samples <= 256, "samples must be 4..256");
    require(p.pixels > 0, "no silhouette");
    const int hp = p.maxY - p.minY + 1;
    const float scale = height / float(hp);
    // vertical axis: mean centre of all rows weighted by width
    double axisSum = 0, weight = 0;
    for (int y = p.minY; y <= p.maxY; ++y) {
        int lo = -1, hi = -1;
        for (int x = p.minX; x <= p.maxX; ++x)
            if (p.mask[size_t(y) * size_t(p.width) + size_t(x)]) {
                if (lo < 0) lo = x;
                hi = x;
            }
        if (lo >= 0) axisSum += (lo + hi + 1) * .5 * (hi - lo + 1), weight += hi - lo + 1;
    }
    const double axis = axisSum / std::max(1.0, weight);
    auto profile = Json::array();
    auto point = [&](double r, double y) {
        auto a = Json::array();
        a.push(num(std::max(0.0, r), 5));
        a.push(num(y, 5));
        profile.push(a);
    };
    auto radius = [&](int y) {
        int lo = -1, hi = -1;
        for (int x = p.minX; x <= p.maxX; ++x)
            if (p.mask[size_t(y) * size_t(p.width) + size_t(x)]) {
                if (lo < 0) lo = x;
                hi = x;
            }
        return lo < 0 ? 0.0 : std::max(axis - lo, hi + 1 - axis) * scale;
    };
    // flat bottom and top rims, then samples at band centres
    point(0, 0);
    point(radius(p.maxY), 0);
    for (int k = 0; k < samples; ++k) {
        const double t = (k + .5) / samples;
        point(radius(p.maxY - std::min(hp - 1, int(t * hp))), t * height);
    }
    point(radius(p.minY), height);
    point(0, height);
    return profile;
}

Json silhouetteSummary(const Silhouette& p, int bands) {
    auto s = Json::object();
    s.set("width", Json::number(int64_t(p.width)));
    s.set("height", Json::number(int64_t(p.height)));
    s.set("pixels", Json::number(int64_t(p.pixels)));
    auto notes = Json::array();
    for (const auto& n : p.notes) notes.push(Json::string(n));
    s.set("notes", notes);
    if (!p.pixels) return s;
    const int w = p.maxX - p.minX + 1, h = p.maxY - p.minY + 1;
    auto box = Json::array();
    for (int v : {p.minX, p.minY, w, h}) box.push(Json::number(int64_t(v)));
    s.set("box", box);
    s.set("aspect", num(double(w) / h, 4));
    s.set("fill", num(double(p.pixels) / (double(w) * h), 3));
    // width profile from the bottom, as a fraction of the silhouette height
    auto profile = Json::array();
    for (int b = 0; b < bands; ++b) {
        const int y = p.maxY - std::min(h - 1, int((b + .5) / bands * h));
        int lo = -1, hi = -1;
        for (int x = p.minX; x <= p.maxX; ++x)
            if (p.mask[size_t(y) * size_t(p.width) + size_t(x)]) {
                if (lo < 0) lo = x;
                hi = x;
            }
        profile.push(num(lo < 0 ? 0.0 : double(hi - lo + 1) / h, 3));
    }
    s.set("widthProfile", profile);
    return s;
}

std::string encodeRgbaPng(const std::vector<uint8_t>& rgba, int width, int height) {
    std::string out;
    require(rgba.size() == size_t(width) * size_t(height) * 4, "image size mismatch");
    stbi_write_png_to_func([](void* ctx, void* data, int size) { static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), size_t(size)); },
                           &out, width, height, 4, rgba.data(), width * 4);
    return out;
}

std::vector<uint8_t> maskImage(const Silhouette& p) {
    std::vector<uint8_t> img(size_t(p.width) * size_t(p.height) * 4);
    for (size_t i = 0; i < p.mask.size(); ++i) {
        const uint8_t v = p.mask[i] ? 30 : 235;
        img[i * 4] = img[i * 4 + 1] = img[i * 4 + 2] = v;
        img[i * 4 + 3] = 255;
    }
    return img;
}

} // namespace aiverse::modeling
