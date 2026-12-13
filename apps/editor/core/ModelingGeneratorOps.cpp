// MCP / Studio operations for the modeling generators (libraries/modeling/Generators.cpp, docs/modeling.md
// "Generators"): catalogue, one generated document, seeded variants with their sizes. Saving goes through the
// existing versioned modeling_create / modeling_edit transactions, so revisions and undo behave as everywhere else.
#include "ModelingOps.h"
#include <aiverselib/modeling/Generators.h>
#include <aiverselib/modeling/Modeling.h>
#include <cmath>

namespace aiverse::editor {
namespace {
using modeling::require;

uint64_t seedParam(const Json& p) {
    const Json& s = p["seed"];
    if (s.isNull()) return 1;
    require(s.isNumber() && s.toDouble() >= 0 && s.toDouble() <= 2147483647.0 && std::floor(s.toDouble()) == s.toDouble(),
            "seed must be an integer in [0, 2147483647]");
    return uint64_t(s.toDouble());
}
Json options(const Json& p) {
    auto o = p["options"].isObject() ? p["options"] : Json::object();
    if (p["path"].isArray() || p["path"].isObject()) o.set("path", p["path"]);   // points or a curve
    if (p.has("vary")) o.set("vary", p["vary"]);
    if (p.has("expanded")) o.set("expanded", p["expanded"]);
    return o;
}
// Size, triangle count and warnings of a generated document (what an agent compares variants by).
Json summary(const Json& doc) {
    auto built = modeling::build(doc);
    auto d = modeling::describeModel(*built.model);
    auto s = Json::object();
    s.set("size", d["size"]);
    s.set("triangles", built.report["triangles"]);
    s.set("nodes", Json::number(int64_t(doc["nodes"].size())));
    if (d["warnings"].size()) s.set("warnings", d["warnings"]);
    return s;
}
Json throwIfError(Json r) {
    require(!r.has("error"), r.getStr("error"));
    return r;
}
} // namespace

void registerModelingGeneratorOps(Workspace& ws) {
    auto schema = Json::parse(R"({"type":"object","properties":{
        "kind":{"type":"string","enum":["building","room","stairs","fence","tree","bush","rock"]},
        "parameters":{"type":"object"},"seed":{"type":"integer","minimum":0,"maximum":2147483647},
        "count":{"type":"integer","minimum":1,"maximum":64},"vary":{"type":"boolean"},"expanded":{"type":"boolean"},
        "path":{"type":["array","object"]},"options":{"type":"object"},
        "name":{"type":"string"},"expectedRevision":{"type":"integer"},"summary":{"type":"boolean"}}})");
    auto add = [&](const char* name, const char* description, Workspace::OpFn fn) { ws.registerOp({name, description, schema, std::move(fn)}); };

    add("modeling_generators",
        "List parametric generators (building, room, stairs, fence, tree, bush, rock): styles, parameters with defaults, "
        "limits and the variation range drawn by the seed when a parameter is not given.",
        [](const Json&) { return modeling::generatorCatalog(); });

    add("modeling_generate",
        "Generate a model document from kind + parameters + seed (same inputs = same model). Unspecified parameters vary "
        "with the seed unless vary=false; expanded=false returns one compact generator node. With name, save it as a "
        "model source (expectedRevision when the model exists).",
        [&ws](const Json& p) {
            const auto seed = seedParam(p);
            auto doc = modeling::generateDocument(p.getStr("kind"), p["parameters"].isObject() ? p["parameters"] : Json::object(), seed, options(p));
            auto r = Json::object();
            r.set("seed", Json::number(int64_t(seed)));
            r.set("parameters", doc["generated"]["parameters"]);
            r.set("summary", summary(doc));
            if (p.getStr("name").empty()) {
                r.set("document", doc);
                return r;
            }
            auto params = Json::object();
            params.set("name", p["name"]);
            const auto existing = ws.call("modeling_get", params);
            Json saved;
            if (existing.has("error")) {
                params.set("document", doc);
                saved = throwIfError(ws.call("modeling_create", params));
            } else {
                require(p["expectedRevision"].isNumber(), "model exists: pass expectedRevision to replace it");
                params.set("expectedRevision", p["expectedRevision"]);
                auto cmd = Json::object();
                cmd.set("op", Json::string("replace"));
                cmd.set("document", doc);
                auto cmds = Json::array();
                cmds.push(cmd);
                params.set("commands", cmds);
                saved = throwIfError(ws.call("modeling_edit", params));
            }
            r.set("name", p["name"]);
            r.set("revision", saved["revision"]);
            return r;
        });

    add("modeling_variants",
        "Generate count (1..64) seeded variants of one generator description and report each seed, its drawn "
        "parameters and its size / triangles; summary=false skips the builds, documents are included only when "
        "expanded=false (compact) to keep replies small.",
        [](const Json& p) {
            const int count = int(p.getInt("count", 6));
            auto opts = options(p);
            const bool compact = !opts["expanded"].boolean(true);
            auto list = modeling::generatorVariants(p.getStr("kind"), p["parameters"].isObject() ? p["parameters"] : Json::object(), seedParam(p),
                                                    count, opts);
            auto out = Json::array();
            for (auto& v : list.items()) {
                auto e = Json::object();
                e.set("seed", v["seed"]);
                e.set("parameters", v["parameters"]);
                if (p["summary"].boolean(true)) e.set("summary", summary(v["document"]));
                if (compact) e.set("document", v["document"]);
                out.push(e);
            }
            auto r = Json::object();
            r.set("kind", Json::string(p.getStr("kind")));
            r.set("variants", out);
            return r;
        });
}

} // namespace aiverse::editor
