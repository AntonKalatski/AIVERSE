// Modeling library 4.1.0: moving parts and joints (Joints.h, docs/modeling.md "Moving parts and joints").
//
// A joint is data on a node; build() bakes its value into the node transform and expands joint clip channels into
// ordinary rotation / translation keys, so every existing consumer (preview, picking, GLB export, AnimationGraph,
// LivePatch) works unchanged. jointPhysics() turns the same data into engine/physics World bodies and joints, and
// jointSweep() checks the range of motion against the rest of the model. Parsing, editing, clip expansion and the
// physics export are control code over a handful of joints; the sweep's per-point work is the twinned kernel
// (JointSweep.h / GpuJointSweep.h, catalog modeling.joint_sweep).
// GPU-TWIN: exempt — joint parsing, clip key expansion and physics export are control code over at most 512 nodes,
// run once per edit (catalog modeling.joints).
#include <aiverselib/modeling/Joints.h>
#include <aiverselib/modeling/JointSweep.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace aiverse::modeling {
namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.f;
Json num(float v) { return Json::number(double(v), 7); }
Json vec(float3 v) {
    auto a = Json::array();
    for (float c : {v.x, v.y, v.z}) a.push(num(c));
    return a;
}
Json quatJson(quat q) {
    auto a = Json::array();
    for (float c : {q.x, q.y, q.z, q.w}) a.push(num(c));
    return a;
}
quat readQuat(const Json& j) {
    if (j.isNull()) return {};
    require(j.isArray() && j.size() == 4, "rotation must be quaternion [x,y,z,w]");
    quat q{number(j[0], 0, "rotation"), number(j[1], 0, "rotation"), number(j[2], 0, "rotation"), number(j[3], 1, "rotation")};
    require(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w > 1e-8f, "zero quaternion");
    return qnormalize(q);
}
// Ball value: Euler degrees applied X, then Y, then Z (the Lua euler() convention).
quat eulerDegrees(float3 e) {
    return quat::axisAngle({0, 0, 1}, e.z * kDeg) * quat::axisAngle({0, 1, 0}, e.y * kDeg) * quat::axisAngle({1, 0, 0}, e.x * kDeg);
}
quat jointRotation(const JointSpec& j, float3 v) {
    if (j.type == "hinge") return quat::axisAngle(j.axis, v.x * kDeg);
    if (j.type == "ball") return eulerDegrees(v);
    return {};
}
float swingDegrees(const JointSpec& j, float3 v) {
    const float3 d = jointRotation(j, v).rotate(j.axis);
    return std::acos(std::clamp(dot(d, j.axis), -1.f, 1.f)) / kDeg;
}
bool scalarJoint(const std::string& type) { return type == "hinge" || type == "slider"; }
// New local transform of a node whose joint takes value v: joint(v) · TRS in parent space.
void posedTransform(const JointSpec& j, float3 v, float3 t, quat r, float3& outT, quat& outR) {
    if (j.type == "slider") {
        outT = t + j.axis * v.x;
        outR = r;
        return;
    }
    const quat q = jointRotation(j, v);
    outT = j.pivot + q.rotate(t - j.pivot);
    outR = qnormalize(q * r);
}
float3 jointValueOf(const JointSpec& j, const Json& v, const std::string& where) {
    if (j.type == "ball") {
        if (v.isNull()) return {};
        require(v.isArray() && v.size() == 3, where + ": ball value is [x,y,z] degrees");
        return vector3(v, {}, where);
    }
    require(!v.isArray(), where + ": " + j.type + " value is one number");
    return {number(v, 0, where), 0, 0};
}
void checkValue(const JointSpec& j, float3 v, const std::string& where) {
    if (j.limited && scalarJoint(j.type))
        require(v.x >= j.low - 1e-4f && v.x <= j.high + 1e-4f, where + ": joint value outside its limits");
    if (j.type == "ball") require(swingDegrees(j, v) <= j.cone + 1e-3f, where + ": ball value outside its cone");
    require(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z), where + ": joint value is not finite");
}
int nodeIndex(const Json& doc, const std::string& id) {
    const auto& nodes = doc["nodes"];
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].getStr("id") == id) return int(i);
    return -1;
}
// World matrices of the document's nodes (TRS only, no geometry).
std::vector<render::mat4> documentWorld(const Json& doc) {
    const auto& nodes = doc["nodes"];
    std::map<std::string, int> index;
    for (size_t i = 0; i < nodes.size(); ++i) index[nodes[i].getStr("id")] = int(i);
    std::vector<render::mat4> world(nodes.size());
    std::vector<int> state(nodes.size(), 0);
    std::function<void(int)> visit = [&](int i) {
        if (state[size_t(i)] == 2) return;
        require(state[size_t(i)] == 0, "node hierarchy cycle");
        state[size_t(i)] = 1;
        const auto& n = nodes[size_t(i)];
        const auto local = render::mat4::trs(vector3(n["translation"], {}, "translation"), readQuat(n["rotation"]),
                                             vector3(n["scale"], {1, 1, 1}, "scale"));
        const auto parent = n.getStr("parent");
        if (!parent.empty() && index.count(parent)) {
            visit(index.at(parent));
            world[size_t(i)] = world[size_t(index.at(parent))] * local;
        } else
            world[size_t(i)] = local;
        state[size_t(i)] = 2;
    };
    for (size_t i = 0; i < nodes.size(); ++i) visit(int(i));
    return world;
}
float3 linear(const render::mat4& m, float3 v) {
    return {m.at(0, 0) * v.x + m.at(0, 1) * v.y + m.at(0, 2) * v.z, m.at(1, 0) * v.x + m.at(1, 1) * v.y + m.at(1, 2) * v.z,
            m.at(2, 0) * v.x + m.at(2, 1) * v.y + m.at(2, 2) * v.z};
}
std::vector<std::string> subtree(const Json& doc, const std::string& root) {
    std::vector<std::string> out{root};
    std::set<std::string> in{root};
    bool grew = true;
    while (grew) {
        grew = false;
        for (auto& n : doc["nodes"].items()) {
            const auto id = n.getStr("id");
            if (!in.count(id) && in.count(n.getStr("parent"))) {
                in.insert(id);
                out.push_back(id);
                grew = true;
            }
        }
    }
    return out;
}
Json evaluated(const Json& document) { return evaluateDocument(expandParts(document)); }
} // namespace

std::vector<JointSpec> parseJoints(const Json& doc) {
    std::vector<JointSpec> out;
    const auto& nodes = doc["nodes"];
    if (!nodes.isArray()) return out;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        const auto& j = n["joint"];
        if (j.isNull()) continue;
        JointSpec s;
        s.node = n.getStr("id");
        s.parent = n.getStr("parent");
        s.index = int(i);
        const std::string where = "joint '" + s.node + "'";
        require(j.isObject(), where + " must be an object");
        s.type = j.getStr("type", "hinge");
        require(s.type == "hinge" || s.type == "slider" || s.type == "ball" || s.type == "fixed",
                where + ": type is hinge, slider, ball or fixed");
        const float3 axis = vector3(j["axis"], {0, 1, 0}, where + " axis");
        require(length(axis) > 1e-6f, where + ": axis is zero");
        s.axis = normalize(axis);
        s.pivot = vector3(j["pivot"], vector3(n["translation"], {}, where), where + " pivot");
        if (!j["limits"].isNull()) {
            require(scalarJoint(s.type), where + ": limits are for hinges and sliders (a ball joint has cone)");
            require(j["limits"].isArray() && j["limits"].size() == 2, where + ": limits are [min, max]");
            s.limited = true;
            s.low = number(j["limits"][0], 0, where + " limits");
            s.high = number(j["limits"][1], 0, where + " limits");
            require(s.low < s.high, where + ": limits need min < max");
            if (s.type == "hinge") require(s.low >= -360 && s.high <= 360, where + ": hinge limits are within -360..360 degrees");
        }
        if (!j["cone"].isNull()) {
            require(s.type == "ball", where + ": cone is for ball joints");
            s.cone = number(j["cone"], 180, where + " cone");
            require(s.cone >= 0 && s.cone <= 180, where + ": cone is 0..180 degrees");
        }
        s.value = jointValueOf(s, j["value"], where + " value");
        if (s.type == "fixed") s.value = {};
        checkValue(s, s.value, where);
        s.physics = j["physics"];
        require(s.physics.isNull() || s.physics.isObject(), where + ": physics must be an object");
        out.push_back(std::move(s));
    }
    return out;
}

render::mat4 jointMatrix(const JointSpec& j, float3 v) {
    if (j.type == "slider") return render::mat4::translate(j.axis * v.x);
    if (j.type == "fixed") return render::mat4::identity();
    return render::mat4::translate(j.pivot) * render::mat4::trs({}, jointRotation(j, v), {1, 1, 1}) * render::mat4::translate(j.pivot * -1.f);
}

Json applyJoints(const Json& input) {
    const auto specs = parseJoints(input);
    bool channels = false;
    for (auto& c : input["clips"].items())
        for (auto& ch : c["channels"].items())
            if (ch.getStr("path") == "joint") channels = true;
    if (specs.empty() && !channels) return input;
    Json doc = input;
    std::map<std::string, const JointSpec*> byNode;
    for (const auto& s : specs) {
        byNode[s.node] = &s;
        auto& n = doc.member("nodes").at(size_t(s.index));
        float3 t;
        quat r;
        posedTransform(s, s.value, vector3(n["translation"], {}, s.node), readQuat(n["rotation"]), t, r);
        n.set("translation", vec(t));
        n.set("rotation", quatJson(r));
    }
    if (!channels) return doc;
    // Joint channels: each key is posed from the node's own (unposed) transform; linear hinge / ball keys are subdivided
    // so consecutive keys differ by at most 5 degrees, keeping the pivot fixed to within ~0.1% of its distance.
    auto& clips = doc.member("clips");
    for (size_t c = 0; c < clips.size(); ++c) {
        auto& clip = clips.at(c);
        const Json source = clip["channels"];
        std::set<std::string> jointNodes, plainNodes;
        auto out = Json::array();
        for (auto& ch : source.items()) {
            const auto node = ch.getStr("node");
            if (ch.getStr("path") != "joint") {
                const auto path = ch.getStr("path", "rotation");
                if (path == "rotation" || path == "translation") plainNodes.insert(node);
                out.push(ch);
                continue;
            }
            const std::string where = "clip '" + clip.getStr("id") + "' joint channel '" + node + "'";
            require(byNode.count(node), where + ": node has no joint");
            const auto& s = *byNode.at(node);
            require(s.type != "fixed", where + ": a fixed joint does not move");
            require(jointNodes.insert(node).second, where + ": duplicate joint channel");
            const auto interp = ch.getStr("interpolation", "linear");
            require(interp == "linear" || interp == "step", where + ": interpolation is linear or step");
            const auto& times = ch["times"];
            const auto& values = ch["values"];
            require(times.isArray() && times.size() > 0 && values.isArray() && values.size() == times.size(),
                    where + ": times and values must have the same count");
            std::vector<float> ts;
            std::vector<float3> vs;
            for (size_t k = 0; k < times.size(); ++k) {
                ts.push_back(number(times[k], 0, where + " time"));
                require(ts.back() >= 0 && (k == 0 || ts.back() > ts[k - 1]), where + ": key times must strictly increase");
                vs.push_back(jointValueOf(s, values[k], where));
                checkValue(s, vs.back(), where);
            }
            const auto& raw = input["nodes"][size_t(s.index)];
            const float3 t0 = vector3(raw["translation"], {}, node);
            const quat r0 = readQuat(raw["rotation"]);
            auto tt = Json::array(), tv = Json::array(), rt = Json::array(), rv = Json::array();
            auto emit = [&](float time, float3 v) {
                float3 t;
                quat r;
                posedTransform(s, v, t0, r0, t, r);
                tt.push(num(time));
                tv.push(vec(t));
                rt.push(num(time));
                rv.push(quatJson(r));
            };
            for (size_t k = 0; k < ts.size(); ++k) {
                if (k > 0 && interp == "linear" && s.type != "slider") {
                    const float3 d = vs[k] - vs[k - 1];
                    const float span = std::max({std::fabs(d.x), std::fabs(d.y), std::fabs(d.z)});
                    const int parts = std::min(720, int(std::ceil(span / 5.f)));
                    for (int q = 1; q < parts; ++q) {
                        const float f = float(q) / float(parts);
                        emit(ts[k - 1] + (ts[k] - ts[k - 1]) * f, vs[k - 1] + d * f);
                    }
                }
                emit(ts[k], vs[k]);
            }
            auto translation = Json::object();
            translation.set("node", Json::string(node));
            translation.set("path", Json::string("translation"));
            translation.set("interpolation", Json::string(interp));
            translation.set("times", tt);
            translation.set("values", tv);
            out.push(translation);
            if (s.type != "slider") {
                auto rotation = Json::object();
                rotation.set("node", Json::string(node));
                rotation.set("path", Json::string("rotation"));
                rotation.set("interpolation", Json::string(interp));
                rotation.set("times", rt);
                rotation.set("values", rv);
                out.push(rotation);
            }
        }
        for (const auto& n : jointNodes)
            require(!plainNodes.count(n), "clip '" + clip.getStr("id") + "': node '" + n + "' is animated both by its joint and by rotation/translation");
        clip.set("channels", out);
    }
    return doc;
}

Json jointList(const Json& document) {
    const Json ev = evaluated(document);
    const auto specs = parseJoints(ev);
    const Json posed = applyJoints(ev);
    const auto world = documentWorld(posed);
    auto out = Json::array();
    for (const auto& s : specs) {
        auto e = Json::object();
        e.set("node", Json::string(s.node));
        e.set("parent", Json::string(s.parent));
        e.set("type", Json::string(s.type));
        e.set("axis", vec(s.axis));
        e.set("pivot", vec(s.pivot));
        const int p = s.parent.empty() ? -1 : nodeIndex(posed, s.parent);
        const auto pw = p >= 0 ? world[size_t(p)] : render::mat4::identity();
        e.set("worldPivot", vec(s.type == "slider" ? world[size_t(s.index)].transformPoint({}) : pw.transformPoint(s.pivot)));
        e.set("worldAxis", vec(normalize(linear(pw, s.axis))));
        if (s.limited) {
            auto l = Json::array();
            l.push(num(s.low));
            l.push(num(s.high));
            e.set("limits", l);
        }
        if (s.type == "ball") e.set("cone", num(s.cone));
        e.set("value", s.type == "ball" ? vec(s.value) : num(s.value.x));
        e.set("unit", Json::string(s.type == "slider" ? "m" : "deg"));
        // a value bound to a document parameter (raw document, before evaluation)
        const int raw = nodeIndex(document, s.node);
        if (raw >= 0) {
            const auto& v = document["nodes"][size_t(raw)]["joint"]["value"];
            if (v.isObject() && v.has("param")) e.set("parameter", v["param"]);
        } else
            e.set("instance", Json::fromBool(true));
        auto moving = Json::array();
        for (const auto& id : subtree(posed, s.node)) moving.push(Json::string(id));
        e.set("moving", moving);
        if (!s.physics.isNull()) e.set("physics", s.physics);
        out.push(e);
    }
    auto r = Json::object();
    r.set("joints", out);
    return r;
}

Json setJointValues(const Json& document, const Json& values, bool clamp) {
    require(values.isObject() && values.size() > 0, "values must be an object {node: value}");
    const auto specs = parseJoints(evaluated(document));
    Json doc = document;
    for (auto& [node, value] : values.members()) {
        const JointSpec* s = nullptr;
        for (const auto& x : specs)
            if (x.node == node) s = &x;
        require(s, "node '" + node + "' has no joint");
        require(s->type != "fixed", "joint '" + node + "' is fixed");
        const int raw = nodeIndex(doc, node);
        require(raw >= 0, "joint '" + node + "' comes from a part instance; set the part parameter instead");
        float3 v = jointValueOf(*s, value, "joint '" + node + "' value");
        if (clamp) {
            if (s->limited) v.x = std::clamp(v.x, s->low, s->high);
            if (s->type == "ball" && swingDegrees(*s, v) > s->cone) {
                // scale the Euler angles down until the swing fits the cone
                float lo = 0, hi = 1;
                for (int k = 0; k < 40; ++k) {
                    const float m = (lo + hi) * .5f;
                    (swingDegrees(*s, v * m) <= s->cone ? lo : hi) = m;
                }
                v = v * lo;
            }
        }
        checkValue(*s, v, "joint '" + node + "'");
        auto& joint = doc.member("nodes").at(size_t(raw)).member("joint");
        const Json current = joint["value"];
        if (current.isObject() && current.has("param") && s->type != "ball") {
            const float scale = number(current["scale"], 1, "parameter scale"), offset = number(current["offset"], 0, "parameter offset");
            require(std::fabs(scale) > 1e-9f, "joint '" + node + "': parameter scale is zero");
            doc.member("parameters").set(current.getStr("param"), num((v.x - offset) / scale));
        } else
            joint.set("value", s->type == "ball" ? vec(v) : num(v.x));
    }
    parseJoints(evaluated(doc));
    return doc;
}

Json setJoint(const Json& document, const std::string& node, const Json& spec) {
    Json doc = document;
    const int raw = nodeIndex(doc, node);
    require(raw >= 0, "unknown node '" + node + "'");
    auto& n = doc.member("nodes").at(size_t(raw));
    if (spec.isNull())
        n.erase("joint");
    else {
        require(spec.isObject(), "joint must be an object");
        Json joint = spec;
        // pivotWorld / axisWorld (for example a picked surface point and a view axis) convert into the parent's space
        if (joint.has("pivotWorld") || joint.has("axisWorld")) {
            const Json posed = applyJoints(evaluated(document));
            const auto parent = n.getStr("parent");
            const int p = parent.empty() ? -1 : nodeIndex(posed, parent);
            const auto inverse = (p >= 0 ? documentWorld(posed)[size_t(p)] : render::mat4::identity()).inverse();
            if (joint.has("pivotWorld")) joint.set("pivot", vec(inverse.transformPoint(vector3(joint["pivotWorld"], {}, "pivotWorld"))));
            if (joint.has("axisWorld")) joint.set("axis", vec(normalize(linear(inverse, vector3(joint["axisWorld"], {0, 1, 0}, "axisWorld")))));
            joint.erase("pivotWorld");
            joint.erase("axisWorld");
        }
        n.set("joint", joint);
    }
    // a joint removed while clips still drive it is an error, like any dangling reference
    applyJoints(evaluated(doc));
    return doc;
}

Json jointClip(const Json& document, const Json& request) {
    const auto id = request.getStr("clip");
    require(!id.empty(), "clip id required");
    require(request["keys"].isObject() && request["keys"].size() > 0, "keys must be {node: [[time, value], ...]}");
    const auto interp = request.getStr("interpolation", "linear");
    auto channels = Json::array();
    for (auto& [node, keys] : request["keys"].members()) {
        require(keys.isArray() && keys.size() > 0 && keys.size() <= 10000, "joint '" + node + "': 1..10000 keys");
        auto times = Json::array(), values = Json::array();
        for (auto& k : keys.items()) {
            require(k.isArray() && k.size() == 2, "joint '" + node + "': a key is [time, value]");
            times.push(k[0]);
            values.push(k[1]);
        }
        auto ch = Json::object();
        ch.set("node", Json::string(node));
        ch.set("path", Json::string("joint"));
        ch.set("interpolation", Json::string(interp));
        ch.set("times", times);
        ch.set("values", values);
        channels.push(ch);
    }
    auto clip = Json::object();
    clip.set("id", Json::string(id));
    clip.set("channels", channels);
    auto commands = Json::array();
    auto put = Json::object();
    put.set("op", Json::string("put"));
    put.set("collection", Json::string("clips"));
    put.set("id", Json::string(id));
    put.set("value", clip);
    commands.push(put);
    Json doc = edit(document, commands);
    applyJoints(evaluated(doc));
    return doc;
}

Json jointPhysics(const Model& model, const Json& document, const Json& options) {
    const Json ev = evaluated(document);
    const auto specs = parseJoints(ev);
    require(!specs.empty(), "the model has no joints");
    const auto& nodes = ev["nodes"];
    require(nodes.size() == model.nodes.size(), "model was not built from this document");
    const auto prefix = options.getStr("prefix", "model");
    const auto rootMotion = options.getStr("root", "static");
    const auto partMotion = options.getStr("motion", "dynamic");
    require(rootMotion == "static" || rootMotion == "dynamic" || rootMotion == "kinematic", "root is static, dynamic or kinematic");
    require(partMotion == "dynamic" || partMotion == "kinematic", "motion is dynamic or kinematic");
    const float3 origin = vector3(options["origin"], {}, "origin");
    const float density = number(options["density"], 1000, "density");
    require(density > 0.01f && density <= 100000, "density out of range");
    std::map<std::string, int> index;
    for (size_t i = 0; i < nodes.size(); ++i) index[nodes[i].getStr("id")] = int(i);
    std::map<int, const JointSpec*> jointAt;
    for (const auto& s : specs) jointAt[s.index] = &s;
    // rigid group of a node: the nearest jointed node at or above it, -1 for the root group
    std::vector<int> group(nodes.size(), -1);
    for (size_t i = 0; i < nodes.size(); ++i) {
        int cur = int(i);
        while (cur >= 0 && !jointAt.count(cur)) {
            const auto parent = nodes[size_t(cur)].getStr("parent");
            cur = parent.empty() ? -1 : index.at(parent);
        }
        group[i] = cur;
    }
    auto bodyId = [&](int g) { return prefix + "." + (g < 0 ? std::string("root") : nodes[size_t(g)].getStr("id")); };
    std::vector<int> groups{-1};
    for (const auto& s : specs) groups.push_back(s.index);
    auto bodies = Json::array();
    auto groupJson = Json::object();
    for (int g : groups) {
        // frame: the group's root node (rotation of its world matrix, scale removed); the model axes for the root group
        float3 ax{1, 0, 0}, ay{0, 1, 0}, az{0, 0, 1};
        float3 anchor{};
        if (g >= 0) {
            const auto& w = model.bindWorld[size_t(g)];
            ax = normalize(linear(w, {1, 0, 0}));
            ay = normalize(linear(w, {0, 1, 0}));
            az = normalize(cross(ax, ay));
            ay = cross(az, ax);
            anchor = w.transformPoint({});
        }
        float3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        auto members = Json::array();
        bool any = false;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (group[i] != g) continue;
            members.push(Json::string(nodes[i].getStr("id")));
            const auto& n = model.nodes[i];
            if (n.mesh < 0) continue;
            const auto w = n.skin >= 0 ? render::mat4::identity() : model.bindWorld[i];
            for (const auto& p : model.meshes[size_t(n.mesh)].primitives)
                for (uint32_t k = 0; k < p.vertexCount; ++k) {
                    const float3 q = w.transformPoint(model.vertices[p.firstVertex + k].pos);
                    const float3 l{dot(q, ax), dot(q, ay), dot(q, az)};
                    lo = min3(lo, l);
                    hi = max3(hi, l);
                    any = true;
                }
        }
        groupJson.set(bodyId(g), members);
        auto body = Json::object();
        body.set("id", Json::string(bodyId(g)));
        body.set("motion", Json::string(g < 0 ? rootMotion : partMotion));
        float gd = density;
        if (g >= 0 && jointAt.at(g)->physics.isObject() && jointAt.at(g)->physics.has("density"))
            gd = number(jointAt.at(g)->physics["density"], density, "density");
        body.set("density", num(gd));
        if (!any) {   // a group without visible geometry: a small sphere at its origin keeps the joint chain connected
            body.set("shape", Json::string("sphere"));
            body.set("radius", num(0.02f));
            body.set("position", vec(anchor + origin));
            bodies.push(body);
            continue;
        }
        const float3 c = (lo + hi) * .5f;
        const float3 center = ax * c.x + ay * c.y + az * c.z;
        const quat q = basisRotation(ay, az);
        const float angle = 2 * std::acos(std::clamp(q.w, -1.f, 1.f));
        const float sa = std::sqrt(std::max(0.f, 1 - q.w * q.w));
        body.set("shape", Json::string("box"));
        body.set("position", vec(center + origin));
        body.set("size", vec({std::max(hi.x - lo.x, .02f), std::max(hi.y - lo.y, .02f), std::max(hi.z - lo.z, .02f)}));
        if (angle > 1e-6f && sa > 1e-6f) {
            body.set("axis", vec({q.x / sa, q.y / sa, q.z / sa}));
            body.set("angle", num(angle));
        }
        bodies.push(body);
    }
    auto joints = Json::array();
    auto jointNodes = Json::array();
    auto warnings = Json::array();
    for (const auto& s : specs) {
        const int parentIndex = s.parent.empty() ? -1 : index.at(s.parent);
        const auto pw = parentIndex >= 0 ? model.bindWorld[size_t(parentIndex)] : render::mat4::identity();
        auto j = Json::object();
        j.set("kind", Json::string(s.type));
        j.set("a", Json::string(bodyId(parentIndex < 0 ? -1 : group[size_t(parentIndex)])));
        j.set("b", Json::string(bodyId(s.index)));
        // a slider's anchor is the node origin; hinges and balls turn about the pivot
        const float3 pivot = s.type == "slider" ? model.bindWorld[size_t(s.index)].transformPoint({}) : pw.transformPoint(s.pivot);
        j.set("pivot", vec(pivot + origin));
        if (s.type != "fixed") j.set("axis", vec(normalize(linear(pw, s.axis))));
        const float toSi = s.type == "hinge" ? kDeg : 1.f;
        if (scalarJoint(s.type)) j.set("value", num(s.value.x * toSi));
        if (s.limited) {
            float low = s.low * toSi, high = s.high * toSi;
            if (s.type == "hinge" && (low < -3.11f || high > 3.11f)) {
                warnings.push(Json::string("joint '" + s.node + "': hinge limits beyond +-178 degrees are clamped for physics"));
                low = std::max(low, -3.11f);
                high = std::min(high, 3.11f);
            }
            if (low < high) {
                auto l = Json::array();
                l.push(num(low));
                l.push(num(high));
                j.set("limits", l);
            }
        }
        if (s.type == "ball" && s.cone < 180) j.set("cone", num(s.cone * kDeg));
        if (s.physics.isObject()) {
            const auto& ph = s.physics;
            if (ph["motor"].isObject() && scalarJoint(s.type)) {
                auto m = Json::object();
                m.set("speed", num(number(ph["motor"]["speed"], 0, "motor speed") * toSi));
                if (s.type == "hinge") m.set("maxTorque", num(number(ph["motor"]["maxTorque"], 10, "maxTorque")));
                else m.set("maxForce", num(number(ph["motor"]["maxForce"], 100, "maxForce")));
                j.set("motor", m);
            }
            if (ph["spring"].isObject() && s.type != "fixed") {
                auto sp = Json::object();
                sp.set("hertz", num(number(ph["spring"]["hertz"], 1, "spring hertz")));
                sp.set("damping", num(number(ph["spring"]["damping"], .7f, "spring damping")));
                if (scalarJoint(s.type)) sp.set("target", num(number(ph["spring"]["target"], 0, "spring target") * toSi));
                j.set("spring", sp);
            }
            if (ph.getBool("collide", false)) j.set("collide", Json::fromBool(true));
        }
        joints.push(j);
        jointNodes.push(Json::string(s.node));
    }
    auto r = Json::object();
    r.set("bodies", bodies);
    r.set("joints", joints);
    r.set("jointNodes", jointNodes);
    r.set("groups", groupJson);
    r.set("warnings", warnings);
    return r;
}

Json jointSweep(const Json& document, const std::string& node, const Json& options, GeometryCache* cache) {
    const Json ev = evaluated(document);
    const auto specs = parseJoints(ev);
    const JointSpec* s = nullptr;
    for (const auto& x : specs)
        if (x.node == node) s = &x;
    require(s, "node '" + node + "' has no joint");
    require(scalarJoint(s->type), "joint sweep needs a hinge or a slider");
    const int samples = int(options.getInt("samples", 33));
    require(samples >= 2 && samples <= 256, "samples is 2..256");
    const float from = number(options["from"], s->limited ? s->low : (s->type == "hinge" ? -180.f : -1.f), "from");
    const float to = number(options["to"], s->limited ? s->high : (s->type == "hinge" ? 180.f : 1.f), "to");
    require(from < to, "sweep needs from < to");
    const float tolerance = number(options["tolerance"], .002f, "tolerance");
    require(tolerance >= 0 && tolerance <= 1, "tolerance is 0..1 m");
    auto built = build(document, nullptr, cache);
    const Model& model = *built.model;
    const Json posed = applyJoints(ev);
    std::set<std::string> moving;
    for (const auto& id : subtree(posed, node)) moving.insert(id);
    std::set<std::string> against;
    if (options["against"].isArray())
        for (auto& a : options["against"].items()) {
            require(nodeIndex(ev, a.str()) >= 0, "unknown node '" + a.str() + "' in against");
            against.insert(a.str());
        }
    JointSweepInput in;
    std::vector<std::array<float, 3>> movingPoints, otherPoints;
    std::vector<std::array<float, 4>> movingTriangles, otherTriangles;
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& n = model.nodes[i];
        if (n.mesh < 0) continue;
        const bool isMoving = moving.count(n.name) > 0;
        if (!isMoving && !against.empty() && !against.count(n.name)) continue;
        const auto w = n.skin >= 0 ? render::mat4::identity() : model.bindWorld[i];
        auto& tris = isMoving ? movingTriangles : otherTriangles;
        for (const auto& p : model.meshes[size_t(n.mesh)].primitives)
            for (uint32_t k = 0; k < p.indexCount; ++k) {
                const float3 q = w.transformPoint(model.vertices[model.indices[p.firstIndex + k]].pos);
                tris.push_back({q.x, q.y, q.z, 0});
            }
    }
    // Test points cover the surfaces on a barycentric grid no coarser than `spacing` (default 1/32 of the model's
    // diagonal), so a face that cuts through another part is found even when no mesh vertex enters it.
    const float3 extent = model.boundsMax - model.boundsMin;
    const float spacing = number(options["spacing"], std::max(length(extent) / 32.f, 1e-3f), "spacing");
    require(spacing > 1e-4f, "spacing must be positive");
    auto sample = [&](const std::vector<std::array<float, 4>>& tris, std::vector<std::array<float, 3>>& pts) {
        for (size_t t = 0; t + 2 < tris.size(); t += 3) {
            const float3 a{tris[t][0], tris[t][1], tris[t][2]}, b{tris[t + 1][0], tris[t + 1][1], tris[t + 1][2]},
                c{tris[t + 2][0], tris[t + 2][1], tris[t + 2][2]};
            const float edge = std::max({length(b - a), length(c - b), length(a - c)});
            const int steps = std::clamp(int(std::ceil(edge / spacing)), 1, 256);
            for (int u = 0; u <= steps; ++u)
                for (int v = 0; u + v <= steps; ++v) {
                    const float fu = float(u) / float(steps), fv = float(v) / float(steps);
                    const float3 q = a + (b - a) * fu + (c - a) * fv;
                    pts.push_back({q.x, q.y, q.z});
                }
            require(pts.size() <= 2000000, "sweep surface sampling too dense: raise spacing");
        }
    };
    sample(movingTriangles, movingPoints);
    sample(otherTriangles, otherPoints);
    require(!movingTriangles.empty(), "joint '" + node + "' moves no visible geometry");
    require(!otherTriangles.empty(), "nothing to sweep against");
    for (auto* v : {&movingPoints, &otherPoints}) {   // grid points repeat along shared edges
        std::sort(v->begin(), v->end());
        v->erase(std::unique(v->begin(), v->end()), v->end());
    }
    in.movingPoints = uint32_t(movingPoints.size());
    in.otherPoints = uint32_t(otherPoints.size());
    in.movingTriangles = uint32_t(movingTriangles.size() / 3);
    in.otherTriangles = uint32_t(otherTriangles.size() / 3);
    in.samples = uint32_t(samples);
    const double work = double(samples) * (double(in.movingPoints) * in.otherTriangles + double(in.otherPoints) * in.movingTriangles);
    require(work <= 4e8, "sweep too large (" + std::to_string(int64_t(work)) + " point-triangle tests, limit 4e8): fewer samples, against, or a decimated LOD");
    for (const auto& p : movingPoints) in.points.push_back({p[0], p[1], p[2], 0});
    for (const auto& p : otherPoints) in.points.push_back({p[0], p[1], p[2], 0});
    in.triangles = movingTriangles;
    in.triangles.insert(in.triangles.end(), otherTriangles.begin(), otherTriangles.end());
    const int parentIndex = s->parent.empty() ? -1 : nodeIndex(ev, s->parent);
    const auto pw = parentIndex >= 0 ? model.bindWorld[size_t(parentIndex)] : render::mat4::identity();
    const auto pwInverse = pw.inverse();
    const auto bindInverse = jointMatrix(*s, s->value).inverse();
    std::vector<float> values;
    for (int k = 0; k < samples; ++k) {
        const float v = from + (to - from) * float(k) / float(samples - 1);
        values.push_back(v);
        const auto x = pw * jointMatrix(*s, {v, 0, 0}) * bindInverse * pwInverse;
        const auto xi = x.inverse();
        for (const auto* m : {&x, &xi})
            for (int r = 0; r < 3; ++r) in.transforms.push_back({m->at(r, 0), m->at(r, 1), m->at(r, 2), m->at(r, 3)});
    }
    std::vector<float> distance;
    std::vector<uint32_t> inside;
    jointSweepAll(in, distance, inside);
    const uint32_t perSample = in.movingPoints + in.otherPoints;
    auto list = Json::array();
    std::vector<bool> hit(size_t(samples), false);
    for (int k = 0; k < samples; ++k) {
        float clearance = 3e38f, depth = 0;
        int penetrating = 0;
        for (uint32_t i = 0; i < perSample; ++i) {
            const size_t item = size_t(k) * perSample + i;
            if (inside[item] && distance[item] > tolerance) {
                ++penetrating;
                depth = std::max(depth, distance[item]);
            } else if (!inside[item])
                clearance = std::min(clearance, distance[item]);
        }
        if (penetrating) clearance = 0;
        hit[size_t(k)] = penetrating > 0;
        auto e = Json::object();
        e.set("value", num(values[size_t(k)]));
        e.set("clearance", num(std::min(clearance, 1e6f)));
        e.set("penetrating", Json::number(int64_t(penetrating)));
        e.set("depth", num(depth));
        list.push(e);
    }
    // free range: the run of non-penetrating samples around the current value
    int k0 = 0;
    for (int k = 1; k < samples; ++k)
        if (std::fabs(values[size_t(k)] - s->value.x) < std::fabs(values[size_t(k0)] - s->value.x)) k0 = k;
    auto r = Json::object();
    r.set("node", Json::string(node));
    r.set("type", Json::string(s->type));
    r.set("unit", Json::string(s->type == "slider" ? "m" : "deg"));
    r.set("value", num(s->value.x));
    r.set("samples", list);
    r.set("blocked", Json::fromBool(hit[size_t(k0)]));
    auto range = Json::array();
    if (!hit[size_t(k0)]) {
        int lo = k0, hi = k0;
        while (lo > 0 && !hit[size_t(lo - 1)]) --lo;
        while (hi + 1 < samples && !hit[size_t(hi + 1)]) ++hi;
        range.push(num(values[size_t(lo)]));
        range.push(num(values[size_t(hi)]));
        if (lo > 0) r.set("hitBelow", num(values[size_t(lo - 1)]));
        if (hi + 1 < samples) r.set("hitAbove", num(values[size_t(hi + 1)]));
    }
    r.set("freeRange", range);
    auto counts = Json::object();
    counts.set("movingPoints", Json::number(int64_t(in.movingPoints)));
    counts.set("otherPoints", Json::number(int64_t(in.otherPoints)));
    counts.set("movingTriangles", Json::number(int64_t(in.movingTriangles)));
    counts.set("otherTriangles", Json::number(int64_t(in.otherTriangles)));
    counts.set("tests", Json::number(int64_t(work)));
    counts.set("spacing", num(spacing));
    r.set("counts", counts);
    return r;
}

Json jointCatalog() {
    return Json::parse(R"({"types":["hinge","slider","ball","fixed"],
      "keys":["type","axis","pivot","limits","cone","value","physics"],
      "physics":["motor","spring","collide","density"],
      "units":{"hinge":"degrees","slider":"metres","ball":"Euler degrees X then Y then Z"},
      "clipPath":"joint"})");
}

} // namespace aiverse::modeling
