// Modeling library: sculpting in model documents (docs/modeling.md, "Sculpting"; libraries/modeling/Sculpt.cpp).
// Strokes live in a node's geometry as the modifier {"kind":"sculpt","strokes":[...],"showMask":false}; every build
// replays them on the welded mesh (Sculpt.h), so a stroke is one document revision and undo/redo is model history.
#pragma once
#include "Modeling.h"
#include "Sculpt.h"

namespace aiverse::modeling {
// Stroke JSON: {"brush":"push|pull|smooth|flatten|mask|unmask|maskInvert|maskClear", "radius":0.1 (node-local
// metres), "strength":0.5 (0..1), "spacing":0.25 (of the radius), "symmetry":"" | "x" | "xz" ..., "points":
// [[x,y,z, nx,ny,nz, pressure], ...]} (normal and pressure optional; at most 4096 points).
SculptStroke sculptStroke(const Json &stroke);
Json sculptStrokeJson(const SculptStroke &stroke);
// The "sculpt" modifier (called from modifier()); false for other kinds.
bool sculptOperation(Mesh &mesh, const Json &operation);
// Appends a stroke to `node`: to its last modifier when that is a sculpt modifier, otherwise as a new sculpt modifier
// at the end of the chain. Instance nodes are refused (sculpt the part's nodes or convert the instance first).
Json sculptDocument(const Json &document, const std::string &node, const Json &stroke);
// Turns a stroke drawn on the preview (points [[x, y, pressure?], ...] in 0..1 of the view, y down; yaw/pitch as
// modeling_preview) into a node-local stroke by ray-picking each point on the bind pose. Points that miss, or hit
// another node than the first hit (or request.node), are dropped. radiusView (fraction of the view height at the
// target) converts to node-local metres; radius is used as is. Returns {node, stroke, used, dropped}.
Json sculptScreenStroke(const Json &document, const Json &request);
} // namespace aiverse::modeling
