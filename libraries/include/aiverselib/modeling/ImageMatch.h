// Modeling library: model from a picture or a sketch (docs/modeling.md "Model from a picture").
//
// renderView draws a built model from a named view (front, back, left, right, top, bottom, iso) or yaw/pitch, usually
// orthographic, into a shaded image plus per-pixel depth and triangle/node ids. It needs no graphics device, so MCP and
// the CLI can show an agent the model from the same angle as its reference picture. extractSilhouette turns a picture
// (PNG/JPEG; transparent background or a plain background colour) into a cleaned foreground mask; matchSilhouettes
// aligns the picture's silhouette to the model's (by height, width or stretched) and reports IoU, aspect ratios and
// per-band width/height differences in metres with plain-language hints; silhouetteContours / latheProfile turn the
// picture's silhouette into ready "outline" (extrude) contours or a "lathe" profile.
//
// GPU twins (catalog): modeling.view_raster (rasterizeView, Tolerance: float edge functions may differ by contraction
// on edge pixels), modeling.silhouette_match (classifySilhouette + compareMasks, BitExact: integer only). Shading,
// mask cleanup (connected components), contour tracing and simplification are sequential or per-request control work
// (modeling.image_contour, GPU-TWIN: exempt — flood fill and boundary chaining are sequential, run once per request).
// Images are presentation data, not simulation state: float, no Fixed/Real.
#pragma once
#include "Modeling.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aiverse::modeling {

struct ViewSpec {
    std::string view = "front";   // front | back | left | right | top | bottom | iso | custom (yaw/pitch)
    float yaw = 0, pitch = 0;     // radians, used for "custom" (and "iso" defaults .65 / .4 like modeling_preview)
    bool ortho = true;
    float fov = .75f;             // perspective vertical field of view, radians
    int width = 512, height = 512;
    float margin = .06f;          // empty border, fraction of the frame
    bool outline = true;          // dark lines on silhouette and part edges
};
// Parses {view, yaw, pitch, projection: "ortho"|"perspective", fov (degrees), width, height, margin, outline}.
ViewSpec viewSpec(const Json& params);

// ---- Rasterization (CPU reference of the GPU twin GpuImageMatch.h) ----
// Screen-space triangle: 4 x vec4 = v0 (x, y, z, 0), v1, v2, bounds (minX, minY, maxX, maxY); pixels have centres at
// +0.5, y down, z in 0..1 (smaller is nearer). A pixel is covered when all three edge functions share the triangle's
// orientation (both windings are drawn); the nearest z wins, ties keep the lower triangle index.
using ScreenTriangle = std::array<std::array<float, 4>, 4>;
inline bool viewCoverage(const ScreenTriangle& t, float px, float py, float& z) {
    const float x0 = t[0][0], y0 = t[0][1], x1 = t[1][0], y1 = t[1][1], x2 = t[2][0], y2 = t[2][1];
    const float e0 = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
    const float e1 = (x2 - x1) * (py - y1) - (y2 - y1) * (px - x1);
    const float e2 = (x0 - x2) * (py - y2) - (y0 - y2) * (px - x2);
    const float area = e0 + e1 + e2;
    if (area > 0) {
        if (e0 < 0 || e1 < 0 || e2 < 0) return false;
    } else if (area < 0) {
        if (e0 > 0 || e1 > 0 || e2 > 0) return false;
    } else {
        return false;
    }
    z = (e1 * t[0][2] + e2 * t[1][2] + e0 * t[2][2]) / area;
    return z >= 0 && z <= 1;
}
struct ViewRaster {
    int width = 0, height = 0;
    std::vector<float> depth;          // +inf where empty
    std::vector<int32_t> triangle;     // -1 where empty
};
inline ViewRaster rasterizeView(const std::vector<ScreenTriangle>& triangles, int width, int height) {
    ViewRaster r;
    r.width = width;
    r.height = height;
    r.depth.assign(size_t(width) * size_t(height), std::numeric_limits<float>::infinity());
    r.triangle.assign(size_t(width) * size_t(height), -1);
    for (size_t t = 0; t < triangles.size(); ++t) {
        const auto& tri = triangles[t];
        // pixel centres inside the bounds: the same set the GPU kernel tests
        const int x0 = std::max(0, int(std::ceil(tri[3][0] - .5f))), x1 = std::min(width - 1, int(std::floor(tri[3][2] - .5f)));
        const int y0 = std::max(0, int(std::ceil(tri[3][1] - .5f))), y1 = std::min(height - 1, int(std::floor(tri[3][3] - .5f)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float px = float(x) + .5f, py = float(y) + .5f;
                if (px < tri[3][0] || px > tri[3][2] || py < tri[3][1] || py > tri[3][3]) continue;
                float z;
                if (!viewCoverage(tri, px, py, z)) continue;
                const size_t i = size_t(y) * size_t(width) + size_t(x);
                if (z < r.depth[i]) {
                    r.depth[i] = z;
                    r.triangle[i] = int32_t(t);
                }
            }
    }
    return r;
}


struct ViewRender {
    ViewRaster raster;
    std::vector<uint8_t> rgba;          // shaded image (sRGB)
    std::vector<int32_t> triangleNode;  // node index per triangle
    std::vector<std::string> nodeNames;
    std::vector<ScreenTriangle> triangles;
    float metresPerPixel = 0;           // orthographic only (0 for perspective)
    render::float3 right{}, up{}, forward{};   // world directions of screen right, screen up and the view direction
    render::float3 low{}, high{};       // world bounds of the model (bind pose)
    Json camera;
};
ViewRender renderView(const Model& model, const ViewSpec& spec);

// ---- Reference silhouettes ----
// Classification of one RGBA8 pixel (r | g << 8 | b << 16 | a << 24), integer only (BitExact twin):
// alpha mode: foreground when a >= alphaThreshold; colour mode: when the squared RGB distance to the background
// colour exceeds threshold^2 and a >= alphaThreshold.
struct ClassifyParams {
    uint32_t alphaMode = 0;
    uint32_t background = 0xffffffffu;  // packed RGBA
    uint32_t threshold2 = 48 * 48;
    uint32_t alphaThreshold = 128;
};
inline uint32_t classifySilhouettePixel(uint32_t rgba, const ClassifyParams& p) {
    const uint32_t a = rgba >> 24;
    if (a < p.alphaThreshold) return 0;
    if (p.alphaMode) return 1;
    const int dr = int(rgba & 255u) - int(p.background & 255u);
    const int dg = int((rgba >> 8) & 255u) - int((p.background >> 8) & 255u);
    const int db = int((rgba >> 16) & 255u) - int((p.background >> 16) & 255u);
    return uint32_t(dr * dr + dg * dg + db * db) > p.threshold2 ? 1u : 0u;
}
struct Silhouette {
    int width = 0, height = 0;
    std::vector<uint8_t> mask;          // 0 / 1
    int minX = 0, minY = 0, maxX = -1, maxY = -1;   // bounding box of the mask (inclusive), y down
    int pixels = 0;
    ClassifyParams classify;
    std::vector<std::string> notes;
};
// rgba: width * height RGBA8. options: {mode: auto|alpha|color, background: [r,g,b] 0..255, threshold: 1..255,
// minArea: fraction of the foreground below which components are dropped (default 0.002), keepLargest, fillHoles}.
Silhouette extractSilhouette(const std::vector<uint8_t>& rgba, int width, int height, const Json& options = Json());
// Decodes PNG / JPEG (at most 4096 x 4096) into RGBA8.
bool decodeReferenceImage(const std::string& bytes, std::vector<uint8_t>& rgba, int& width, int& height, std::string& error);

// ---- Comparison (CPU reference of the GPU twin) ----
// mapX / mapY: reference column / row for each model-frame column / row (0xffffffff = outside). classes per model
// pixel: 0 empty, 1 both, 2 model only, 3 picture only. counts[4] per class. rows: per model row (minModel + 1,
// maxModel + 1, minPicture + 1, maxPicture + 1) with min initialised to 0xffffffff and max to 0; cols likewise.
struct MaskCompare {
    std::vector<uint32_t> classes, rows, cols;
    std::array<uint32_t, 4> counts{};
};
inline MaskCompare compareMasks(const std::vector<uint32_t>& modelMask, int width, int height, const std::vector<uint32_t>& pictureMask,
                         int pictureWidth, const std::vector<uint32_t>& mapX, const std::vector<uint32_t>& mapY) {
    MaskCompare c;
    c.classes.assign(size_t(width) * size_t(height), 0);
    c.rows.assign(size_t(height) * 4, 0);
    c.cols.assign(size_t(width) * 4, 0);
    for (int y = 0; y < height; ++y) c.rows[size_t(y) * 4] = c.rows[size_t(y) * 4 + 2] = 0xffffffffu;
    for (int x = 0; x < width; ++x) c.cols[size_t(x) * 4] = c.cols[size_t(x) * 4 + 2] = 0xffffffffu;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const size_t i = size_t(y) * size_t(width) + size_t(x);
            const bool m = modelMask[i] != 0;
            const uint32_t rx = mapX[size_t(x)], ry = mapY[size_t(y)];
            const bool r = rx != 0xffffffffu && ry != 0xffffffffu && pictureMask[size_t(ry) * size_t(pictureWidth) + rx] != 0;
            const uint32_t cls = m && r ? 1u : m ? 2u : r ? 3u : 0u;
            c.classes[i] = cls;
            ++c.counts[cls];
            const uint32_t ux = uint32_t(x) + 1, uy = uint32_t(y) + 1;
            if (m) {
                c.rows[size_t(y) * 4] = std::min(c.rows[size_t(y) * 4], ux);
                c.rows[size_t(y) * 4 + 1] = std::max(c.rows[size_t(y) * 4 + 1], ux);
                c.cols[size_t(x) * 4] = std::min(c.cols[size_t(x) * 4], uy);
                c.cols[size_t(x) * 4 + 1] = std::max(c.cols[size_t(x) * 4 + 1], uy);
            }
            if (r) {
                c.rows[size_t(y) * 4 + 2] = std::min(c.rows[size_t(y) * 4 + 2], ux);
                c.rows[size_t(y) * 4 + 3] = std::max(c.rows[size_t(y) * 4 + 3], ux);
                c.cols[size_t(x) * 4 + 2] = std::min(c.cols[size_t(x) * 4 + 2], uy);
                c.cols[size_t(x) * 4 + 3] = std::max(c.cols[size_t(x) * 4 + 3], uy);
            }
        }
    return c;
}

// Builds mapX/mapY for fit "height" (default), "width" or "stretch" between the model mask's and the picture
// silhouette's bounding boxes; returns false when either is empty.
bool silhouetteMapping(const std::vector<uint32_t>& modelMask, int width, int height, const Silhouette& picture, const std::string& fit,
                       std::vector<uint32_t>& mapX, std::vector<uint32_t>& mapY);
// Full report: {iou, fit, model: {size, aspect}, picture: {aspect}, scale: {x, y}, bands, columns, hints[]}; overlay
// (optional) receives an RGBA image of the render with picture-only pixels red and model-only pixels blue.
Json matchSilhouettes(const ViewRender& render, const Silhouette& picture, const Json& options, std::vector<uint8_t>* overlay = nullptr);

// Picture silhouette as closed contours in metres (scaled so the silhouette is `height` high, centred on x = 0,
// bottom at y = 0), simplified to `tolerance` pixels; and as a lathe profile [[radius, y], ...] from the mean
// half-width around the silhouette's vertical axis (`samples` rows, 4..256).
Json silhouetteContours(const Silhouette& picture, float height, float tolerance = 1.f);
Json latheProfile(const Silhouette& picture, float height, int samples = 32);
Json silhouetteSummary(const Silhouette& picture, int bands = 10);

// PNG encoding of an RGBA8 image (stb_image_write).
std::string encodeRgbaPng(const std::vector<uint8_t>& rgba, int width, int height);
std::vector<uint8_t> maskImage(const Silhouette& picture);

} // namespace aiverse::modeling
