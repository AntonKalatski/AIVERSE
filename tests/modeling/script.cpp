// Modeling library M5: Lua model scripts (sandbox, budgets, parameters, parts) and LivePatch model packets that
// the engine's device-side parser accepts and the engine importer loads.
#include <aiverselib/modeling/Modeling.h>
#include "engine/livepatch/AssetPatch.h"
#include <cmath>
#include <functional>
#include <iostream>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
static int checks = 0;
static void check(bool b, const std::string &s) {
    ++checks;
    if (!b) throw std::runtime_error(s);
}
static std::string failure(const std::function<void()> &f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
int main() {
    try {
        // A loop places a ring of bolts and a fence of posts; parameter() drives the count.
        const std::string fence = R"(
local n = parameter("posts", 5)
local h = parameter("height", 1.2)
material{id = "wood", preset = "wood"}
for i = 0, n - 1 do
  node{id = "post" .. i, material = "wood", translation = {i * 0.5, h / 2, 0},
       geometry = {kind = "box", size = {0.1, {param = "height"}, 0.1}}}
end
node{id = "rail", material = "wood", translation = {(n - 1) * 0.25, h * 0.8, 0},
     geometry = {kind = "box", size = {(n - 1) * 0.5 + 0.1, 0.06, 0.04}}}
instance("ring", "bolt", {length = 0.08}, {translation = {0, 0, 0.3},
         instance = {pattern = {kind = "radial", count = 6, radius = 0.2, axis = "y"}}})
print("posts", n)
)";
        Json log;
        const auto doc = runModelingScript(fence, Json(), &log);
        check(doc["nodes"].size() == 7, "5 posts + rail + ring instance: " + std::to_string(doc["nodes"].size()));
        check(doc["parameters"]["posts"].integer() == 5 && std::abs(doc["parameters"]["height"].toDouble() - 1.2) < 1e-9,
              "parameter defaults recorded in the document");
        check(log.size() == 1 && log[0].str() == "posts\t5", "print goes to the log");
        const auto built = build(doc);
        check(built.model->findNode("post4") >= 0 && built.model->findNode("ring.5") >= 0, "script document builds");
        // Caller parameters override defaults; the same script makes 9 posts.
        auto overrides = Json::object();
        overrides.set("posts", Json::number(int64_t(9)));
        check(runModelingScript(fence, overrides)["nodes"].size() == 11, "parameter override changes the loop");
        // Key order does not depend on Lua's hash order: two runs give identical text.
        check(runModelingScript(fence).dump(-1) == doc.dump(-1), "deterministic document text");
        // Returning a table merges document keys; document parts can be declared and instanced.
        const auto returned = runModelingScript(R"(
part{id = "leg", parameters = {l = 0.4}, nodes = {{id = "s", geometry = {kind = "cylinder", radius = 0.02, height = {param = "l"}}}}}
for k = 0, 3 do instance("leg" .. k, "leg", {l = 0.5}, {translation = {(k % 2) * 0.6, 0.25, (k // 2) * 0.4}}) end
return {lod = {levels = {{ratio = 0.5, maxPixels = 64}}}}
)");
        check(returned["parts"].size() == 1 && returned["lod"].isObject(), "returned keys merged, document part kept");
        check(build(returned).model->findNode("leg3.s") >= 0, "document part instanced from Lua");
        // Built-in part library is visible read-only.
        check(runModelingScript("assert(#parts >= 6) node{geometry={kind='sphere',radius=0.1}}")["nodes"][0].getStr("id") ==
                  "node1",
              "auto ids and parts view");
        // Sandbox: no load/os/io/require, string.dump gone.
        for (const char *bad : {"load('return 1')()", "os.exit()", "io.write('x')", "require('x')", "string.dump(print)",
                                "dofile('x')"})
            check(!failure([&] { runModelingScript(bad); }).empty(), std::string("sandbox blocks: ") + bad);
        // Budgets: endless loop and memory hog stop with a clear error.
        check(failure([] { runModelingScript("while true do end"); }).find("instruction budget") != std::string::npos,
              "instruction budget");
        check(failure([] { runModelingScript("local t = {} for i = 1, 1e9 do t[i] = string.rep('x', 1024) .. i end"); })
                      .find("memory") != std::string::npos,
              "memory budget");
        // Validation errors surface (unknown part, duplicate ids, bad keys, non-finite numbers).
        check(!failure([] { runModelingScript("instance('a', 'nope')"); }).empty(), "unknown part rejected");
        check(failure([] { runModelingScript("node{id='a'} node{id='a'}"); }).find("duplicate") != std::string::npos,
              "duplicate id rejected");
        check(!failure([] { runModelingScript("node{id='a', [1.5]=2}"); }).empty(), "non-string key rejected");
        check(!failure([] { runModelingScript("node{id='a', translation={0/0, 0, 0}}"); }).empty(), "NaN rejected");
        check(!failure([] { runModelingScript("set('nodes', {})"); }).empty(), "set cannot replace collections");
        check(!failure([] { runModelingScript("this is not lua"); }).empty(), "syntax error reported");

        // LivePatch: packet round-trips through the device-side parser and the engine importer reads the GLB.
        const auto glb = exportGlb(*built.model);
        const auto packet = livePatchModelPacket(glb);
        const auto candidate = livepatch::parseModelPacket(
            {reinterpret_cast<const uint8_t *>(packet.data()), packet.size()});
        check(candidate && candidate->format == "glb" && *candidate->bytes == glb, "device parser accepts the packet");
        std::vector<std::string> warnings;
        const auto reloaded = render::loadModel(
            "live.glb",
            [&](const std::string &, std::string &bytes) {
                bytes = *candidate->bytes;
                return true;
            },
            &warnings);
        check(reloaded && reloaded->findNode("post4") >= 0 && reloaded->indices.size() == built.model->indices.size(),
              "engine importer loads the live GLB");
        check(liveModelTarget("model:crate") && liveModelTarget("model:crate:2") && !liveModelTarget("crate") &&
                  !liveModelTarget("model:") && !liveModelTarget("model:x:01"),
              "live targets");
        check(!failure([] { livePatchModelPacket("not a glb"); }).empty(), "non-GLB body rejected");
        // Stage M9: curve() samples exactly like sweep / loft / lathe.
        Json clog;
        const auto cdoc = runModelingScript(R"(
            local pts, len = curve({type = "circle", radius = 1, samples = 8}, 2)
            print(#pts, string.format("%.4f", len), #pts[1])
            local p3 = curve({{0, 0, 0}, {0, 2, 0}})
            print(#p3, #p3[1])
            node{id = "a", geometry = {kind = "sweep", profile = {type = "circle", radius = 0.1}, path = p3}})", Json(), &clog);
        check(clog.size() == 2 && clog[0].str() == "8\t6.1229\t2" && clog[1].str() == "2\t3", "curve() points and length: " + clog.dump(-1));
        check(!failure([] { runModelingScript("curve({type = 'spiral'})"); }).empty(), "curve() reports bad curves");
        std::cout << "modeling script: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
