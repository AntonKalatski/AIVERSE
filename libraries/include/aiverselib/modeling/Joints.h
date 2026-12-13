// Modeling library (4.1.0): moving parts and joints (docs/modeling.md, "Moving parts and joints"; Joints.cpp).
//
// A node with a "joint" key moves relative to its parent:
//   "joint": {"type": "hinge" | "slider" | "ball" | "fixed",
//             "axis":   [x, y, z]     parent-space axis (hinge: turn axis, slider: travel, ball: rest direction; default +Y),
//             "pivot":  [x, y, z]     parent-space point the part turns about (default: the node's translation),
//             "limits": [min, max]    hinge degrees, slider metres; ball: "cone" degrees around the axis,
//             "value":  number        current value (hinge degrees, slider metres; ball [x, y, z] degrees, X then Y then Z),
//             "physics": {"motor": {"speed", "maxTorque" | "maxForce"}, "spring": {"hertz", "damping", "target"},
//                         "collide": false, "density": 1000}}
// Every number may be a document parameter reference, so one slider can open a door. build() bakes the value into the
// node transform (joint(value) · TRS in parent space), so previews, picking, export and runtime see the posed part.
// A clip channel {"node", "path": "joint", "times", "values", "interpolation": linear | step} animates the value; build
// turns it into ordinary rotation / translation channels (hinge and ball keys are subdivided to at most 5 degrees per key
// so the pivot stays put under linear interpolation).
#pragma once
#include "Modeling.h"
#include <string>
#include <vector>

namespace aiverse::modeling {

struct JointSpec {
    std::string node, parent, type;   // type: hinge, slider, ball, fixed
    int index = -1;                   // node index in the document
    float3 axis{0, 1, 0}, pivot{};    // parent space, axis normalized
    bool limited = false;
    float low = 0, high = 0;          // hinge degrees / slider metres
    float cone = 180;                 // ball swing limit, degrees
    float3 value{};                   // x: hinge degrees / slider metres; ball: Euler degrees
    Json physics;
};

// Joints of an evaluated document (parameters resolved, parts expanded), validated (limits, value inside limits).
std::vector<JointSpec> parseJoints(const Json& evaluated);
// Parent-space joint transform for a value (hinge degrees, slider metres, ball Euler degrees).
render::mat4 jointMatrix(const JointSpec& joint, float3 value);
// Bake joint values into node transforms and expand "joint" clip channels. Run by build() after parameters resolve.
Json applyJoints(const Json& evaluated);

// Joints of a document for tools: node, parent, type, axis / pivot in parent and world space, limits, value, the nodes
// that move with it (its subtree) and the physics block.
Json jointList(const Json& document);
// Set joint values {node: value} (clamped to the limits unless clamp is false, then out-of-range values are refused).
// Values bound to a parameter set the parameter instead. Returns the edited document.
Json setJointValues(const Json& document, const Json& values, bool clamp = true);
// Add or replace a joint on a node (spec null removes it). spec may give pivotWorld / axisWorld (model space) instead
// of pivot / axis; they are converted into the parent's space. Returns the edited document.
Json setJoint(const Json& document, const std::string& node, const Json& spec);
// Write a clip of joint keys: request {clip, keys: {node: [[time, value], ...]}, interpolation?}. Returns the document.
Json jointClip(const Json& document, const Json& request);

// Physics scene for engine/physics World: one body per rigid group (the root parts and each jointed subtree, a box in
// the group's frame), one joint per jointed node (hinge / slider / ball / fixed with world pivot and axis, value,
// limits in radians or metres, motor and spring). options {root: static | dynamic | kinematic (default static),
// motion: dynamic | kinematic (jointed groups), prefix, origin, density}. Returns {bodies, joints, groups}; groups map
// body ids to node ids and joints[i] to its node, so a game reads World::jointValue(i) back into the node's joint.
Json jointPhysics(const Model& model, const Json& document, const Json& options = Json());

// Sweep one hinge or slider through its range and report where the moving subtree hits the rest of the model:
// options {samples 2..256 (default 33), from, to (default the limits, else -180..180 / -1..1), tolerance (depth that
// counts as penetration, default 0.002 m), spacing (test point grid on the surfaces, default 1/32 of the model
// diagonal), against: [node ids] (default every other visible node)}. Returns
// {node, samples: [{value, clearance, penetrating, depth}], freeRange: [low, high] around the current value, blocked}.
// The per-point work is JointSweep.h (CPU reference) with its GPU twin GpuJointSweep.h.
Json jointSweep(const Json& document, const std::string& node, const Json& options = Json(), GeometryCache* cache = nullptr);

Json jointCatalog();

} // namespace aiverse::modeling
