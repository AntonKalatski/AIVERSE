// Modeling library: 3D text and logos (docs/modeling.md "3D text and logos").
//
// Closed 2D outlines come from a font (TTF / OTF through stb_truetype: TrueType quadratic and CFF cubic outlines),
// from SVG (path / rect / circle / ellipse / polygon / polyline with transforms and the viewBox), or from explicit
// point lists (geometry kind "outline", also produced by modeling_reference from a picture's silhouette). They are
// flattened, sorted into solid regions and holes by nesting depth (even-odd), triangulated, and extruded along Z with
// an optional chamfer or round bevel. The geometry kinds "text", "svg" and "outline" (Geometry.cpp) call outlineGeometry.
//
// GPU twin: the bevel ring vertices (outlineRingVertex: positions and profile normals, one per contour vertex and
// profile ring) run in GpuOutline.h (catalog modeling.outline_extrude, Tolerance). Glyph decoding, SVG parsing,
// curve flattening, nesting and ear clipping are sequential per contour (catalog modeling.outline_triangulate,
// GPU-TWIN: exempt — sequential parsing and polygon ear clipping of a few hundred points per region, run once per
// authoring edit).
//
// Units are metres. Authoring geometry is presentation data, not simulation state, so it is float (no Fixed/Real).
#pragma once
#include "Modeling.h"
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::modeling {

using Contour = std::vector<render::float2>;

struct Outlines {
    std::vector<Contour> contours;   // closed, no repeated last point; any orientation (fixed by nesting)
    std::vector<std::string> warnings;
};

struct TextOptions {
    std::string text;                // UTF-8; "\n" starts a new line
    float size = .2f;                // cap height (height of "H") in metres
    float letterSpacing = 0;         // extra advance, fraction of size
    float lineSpacing = 1;           // multiple of the font's line height
    std::string align = "center";    // left | center | right (per line, around x = 0)
    float tolerance = .004f;         // curve flattening, fraction of size
};
// Font bytes (TTF / OTF / TTC first face). Missing glyphs are skipped with a warning; kerning from the kern table.
Outlines textOutlines(const std::string& font, const TextOptions& options);

struct SvgOptions {
    float width = 0, height = 0;     // fit the drawing to this width or height in metres (height wins); both 0 = 1 m high
    float tolerance = .002f;         // curve flattening, fraction of the larger fitted extent
};
// Filled shapes of an SVG document (fill="none" and <use>/<text>/<image> are skipped with a warning). Y points up.
Outlines svgOutlines(const std::string& svg, const SvgOptions& options);

struct ExtrudeOptions {
    float depth = .05f;              // total thickness along Z, centred on z = 0
    float bevel = 0;                 // bevel width and height (clamped to depth / 2, reduced when strokes are thinner)
    int bevelSegments = 3;           // round bevel segments (chamfer always 1)
    bool round = false;              // false = chamfer, true = quarter-circle round
    float smoothAngle = .61f;        // contour corners sharper than this (radians) get split normals
    bool front = true, back = true;  // caps
};
struct ExtrudeResult {
    Mesh mesh;
    float bevel = 0;                 // applied bevel
    int regions = 0, holes = 0, points = 0;
    std::vector<std::string> warnings;
};
struct OutlineRingInputs;
// inputs (optional): the twinned ring kernel's inputs, all regions' contour vertices concatenated (GPU parity tests).
ExtrudeResult extrudeOutlines(const Outlines& outlines, const ExtrudeOptions& options, const std::atomic<bool>* cancel = nullptr,
                              OutlineRingInputs* inputs = nullptr);

// Geometry kinds "text" | "svg" | "outline" (docs/modeling.md). info: size, regions, holes, points, bevel, warnings.
Mesh outlineGeometry(const Json& specification, const std::atomic<bool>* cancel = nullptr, Json* info = nullptr);
Json outlineInfo(const Json& specification);
// Built-in fonts (embedded in the library): [{name, family, style}].
Json builtinFonts();
// Directory that resolves project-relative "font" and "file" paths (models' project). Empty clears it. Paths must be
// relative, without "..", and stay inside this directory.
void setModelingProjectRoot(const std::string& directory);

// ---- Bevel ring vertices (CPU reference of the GPU twin, GpuOutline.h) ----
// One contour vertex: point, target (the point inset by the full bevel: along the inward miter, or the shared point of a
// run of edges that the bevel collapses), outward unit normals of the incoming and outgoing edge, smooth = 1 when both
// sides share one averaged normal.
struct OutlineVertex {
    render::float2 point, target, normalIn, normalOut;
    uint32_t smooth = 0;
};
// One profile ring: inset as a fraction t of the bevel (position = point (1 - t) + target t, exact at t = 0 and 1), z,
// and the profile normal as (outward weight a, z weight b), a^2 + b^2 = 1.
struct OutlineRing {
    float inset = 0, z = 0, a = 1, b = 0;
};
struct OutlineRingInputs {
    std::vector<OutlineVertex> vertices;
    std::vector<OutlineRing> rings;
};
struct OutlineRingOut {
    render::float3 position, normalIn, normalOut;
};
inline OutlineRingOut outlineRingVertex(const OutlineVertex& v, const OutlineRing& r) {
    OutlineRingOut o;
    const float keep = 1 - r.inset;
    o.position = {v.point.x * keep + v.target.x * r.inset, v.point.y * keep + v.target.y * r.inset, r.z};
    render::float2 ni = v.normalIn, no = v.normalOut;
    if (v.smooth) {
        const float sx = ni.x + no.x, sy = ni.y + no.y;
        const float len = std::sqrt(sx * sx + sy * sy);
        const float inv = len > 1e-12f ? 1.f / len : 0.f;
        ni = no = {sx * inv, sy * inv};
    }
    o.normalIn = {ni.x * r.a, ni.y * r.a, r.b};
    o.normalOut = {no.x * r.a, no.y * r.a, r.b};
    return o;
}

} // namespace aiverse::modeling
