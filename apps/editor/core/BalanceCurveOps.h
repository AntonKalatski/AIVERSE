#pragma once
#include "PackageTool.h"
#include "engine/core/HashPrimitives.h"
#include "BalanceProfileOps.h"
#include "Workspace.h"
#include <filesystem>
#include <fstream>
#include <random>

namespace aiverse::editor {
namespace difficulty {
// GPU-TWIN: exempt — bounded editor document I/O and offline solver invocation.
// Keep user data out of shell arguments, including 1024-level specifications.
struct Request {
    std::filesystem::path dir;
    Request() {
        std::random_device random;
        dir = std::filesystem::temp_directory_path() /
              ("aiverse-curve-" + std::to_string(random()) + "-" + std::to_string(random()));
        if (!std::filesystem::create_directory(dir)) throw std::runtime_error("Cannot create curve request");
    }
    ~Request() {
        std::error_code ec;
        std::filesystem::remove(dir / "spec.json", ec);
        std::filesystem::remove(dir, ec);
    }
};
inline Json invokeCurve(Workspace& ws, const Json& measured, bool study=false) {
    Request request;
    auto path = request.dir / "spec.json";
    std::ofstream file(path, std::ios::binary);
    file << measured.dump();
    file.close();
    if (!file) throw std::runtime_error("Cannot write curve request");
    std::vector<std::string> args{path.string()};
    if (study) args.push_back("--study");
    return runPythonJsonTool(ws.engineDir, "tools/balance/studio_curve.py", args);
}
inline Json preview(Workspace& ws, const Json& spec) {
    if (ws.project.dir.empty()) throw std::runtime_error("Open a project first");
    auto data = spec.dump();
    if (!spec.isObject() || data.size() > 131072) throw std::runtime_error("Expected a curve specification up to 128 KiB");
    Json measured=spec;
    measured.erase("policy");
    Json settings;
    if (spec.has("tuning")) {
        settings=candidates(spec["tuning"]);
        if (spec["presets"].size()!=settings.size()) throw std::runtime_error("Incomplete tuning measurements");
        size_t index=0;
        for (const auto& [id,params]:settings.members())
            if (spec["presets"][index++].getStr("id")!=id)
                throw std::runtime_error("Tuning results must match catalog order");
        measured.erase("tuning");
    }
    auto report=invokeCurve(ws,measured);
    policy(spec,int(report["levels"].size()));
    if (settings.isObject()) {
        report.set("settings",std::move(settings));
        report.set("tuning",spec["tuning"]);
    }
    for (auto key:{"profile","heroLevel"}) if (spec.has(key)) report.set(key,spec[key]);
    return report;
}
inline Json document(Workspace& ws) {
    if (ws.project.dir.empty()) throw std::runtime_error("Open a project first");
    const auto& saved = ws.project.manifest["difficultyCurve"];
    Json result = Json::object();
    result.set("version", Json::string(saved.dump()));
    result.set("spec", saved["spec"]);
    result.set("presets", saved["presets"]);
    if (saved.has("experiment")) result.set("experiment",saved["experiment"]);
    if (saved.has("previous")) result.set("canRollback",Json::fromBool(true));
    if (saved.has("settings")) result.set("settings",saved["settings"]);
    return result;
}
inline void checkVersion(Workspace& ws, const Json& args) {
    if (ws.project.manifestDirty) throw std::runtime_error("Save pending project edits first");
    if (!args["expectedVersion"].isString() || args.getStr("expectedVersion") != document(ws).getStr("version"))
        throw std::runtime_error("Difficulty changed. Reload before saving.");
}

inline Json plan(Workspace& ws, const Json& spec) {
    auto fit = preview(ws, spec);
    Json ids = Json::array();
    if (!fit.getBool("targetsOnly")) {
        for (const auto& row : fit["levels"].items()) {
            if (!row["preset"].isString()) throw std::runtime_error("Identical loss rates cannot distinguish presets");
            ids.push(row["preset"]);
        }
        if (!ids.size()) throw std::runtime_error("Missing difficulty levels");
    }
    Json block = Json::object();
    block.set("spec", spec);
    block.set("presets", std::move(ids));
    if (fit.has("settings")) block.set("settings",fit["settings"]);
    return block;
}

inline Json save(Workspace& ws, Json block) {
    auto& project = ws.project;
    auto previous = project.manifest;
    project.manifest.set("difficultyCurve", std::move(block));
    std::string err;
    if (!project.saveManifest(&err, "Edit difficulty curve")) {
        project.manifest = std::move(previous);
        throw std::runtime_error(err);
    }
    ws.note({Change::Project, 0, 0, -1, -1, -1, "difficulty curve"});
    return document(ws);
}

inline Json experiment(Workspace& ws, const Json& p) {
    checkVersion(ws,p);
    Json saved=ws.project.manifest["difficultyCurve"];
    const auto action=p.getStr("action");
    if (action=="start") {
        fields(p,{"action","expectedVersion","id","percentB","spec"});
        const auto id=p.getStr("id");
        if (id.empty() || id.size()>64 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
            throw std::runtime_error("Use a unique experiment ID (letters, digits, _ or -)");
        if (saved.has("experiment") || saved.has("previous"))
            throw std::runtime_error("Finish the previous experiment first");
        if (!saved["presets"].size()) throw std::runtime_error("Save a measured baseline first");
        auto variant=plan(ws,p["spec"]);
        if (variant["presets"].size()!=saved["presets"].size() || saved["spec"].dump()==p["spec"].dump())
            throw std::runtime_error("Use a different measured plan with the same level count");
        Json test=Json::object();
        test.set("id",p["id"]);
        test.set("percentB",Json::number(int64_t(integer(p["percentB"],1,99))));
        test.set("variant",std::move(variant));
        saved.set("experiment",std::move(test));
    } else {
        fields(p,{"action","expectedVersion"});
        if (action=="rollback" && saved.has("experiment")) saved.erase("experiment");
        else if (action=="promote" && saved.has("experiment")) {
            Json next=saved["experiment"]["variant"];
            saved.erase("experiment");
            next.set("previous",std::move(saved));
            saved=std::move(next);
        } else if (action=="rollback" && saved.has("previous")) {
            Json previous=saved["previous"];
            saved=std::move(previous);
        } else if (action=="finish" && saved.has("previous")) saved.erase("previous");
        else throw std::runtime_error("Invalid experiment transition");
    }
    return save(ws,std::move(saved));
}

inline Json study(Workspace& ws, const Json& p) {
    fields(p,{"spec","forecast","source","rows","experimentId","expectedVersion","server"});
    const bool server=flag(p,"server");
    if (server) {
        checkVersion(ws,p);
        if (p.has("rows") || p.has("spec") || p.has("experimentId"))
            throw std::runtime_error("Server reports require the saved plan and no manual input");
    }
    const auto& saved=ws.project.manifest["difficultyCurve"];
    const auto id=saved["experiment"].getStr("id");
    if (p.has("rows") || p.has("experimentId")) {
        checkVersion(ws,p);
        if (p.has("spec") || !p["rows"].isArray() || p["rows"].size()>2048 ||
            !p["experimentId"].isString() || p.getStr("experimentId")!=id)
            throw std::runtime_error("Use saved targets and the current experiment ID");
        for (const auto& row:p["rows"].items()) {
            fields(row,{"level","arm","players","firstLosses"});
            integer(row["level"],1,1024);
            integer(row["firstLosses"],0,integer(row["players"],1,INT32_MAX));
            if (row.getStr("arm")!="A" && row.getStr("arm")!="B") throw std::runtime_error("Invalid arm");
        }
    }
    const auto& spec=p.has("spec")?p["spec"]:saved["spec"];
    auto report=preview(ws,spec);
    Json request=Json::object();
    request.set("levels",report["levels"]);
    if (server) {
        const auto game=ws.project.manifest.getStr("id");
        if (game.empty()) throw std::runtime_error("Missing project ID");
        request.set("gameId",Json::string(game));
        request.set("plan",Json::string(std::to_string(fnv1a64(saved.dump(-1)))));
        request.set("experimentId",Json::string(id));
    }
    for (auto key:{"rows","source","experimentId","forecast"}) if (p.has(key)) request.set(key,p[key]);
    if (!p.has("forecast") && spec.has("forecast")) request.set("forecast",spec["forecast"]);
    if (request.dump().size()>2097152) throw std::runtime_error("Oversized study request");
    return invokeCurve(ws,request,true);
}
}

inline void registerBalanceCurveOps(Workspace& ws) {
    ws.registerOp({"balance_curve_catalog", "Bilingual curves (loss percentages at campaign tenths), virtual players and opponent IDs.",
        Json::parse(R"({"properties":{"tuning":{"type":"object","description":"Optional lists of hpPercent, thinkTicks, waveCountPercent, waveIntervalPercent or rewardPercent. 2 to 32 combinations."}}})"),
        [](const Json& p) {
            Json catalog=difficulty::catalog();
            if (p.has("tuning")) catalog.set("settings",difficulty::candidates(p["tuning"]));
            return catalog;
        }});
    ws.registerOp({"balance_curve_evaluate", "Evaluate a saved or draft curve at a checkpoint. Pass observation plus optional prior state. Returns per-mille targets and suggestions only.",
        Json::parse(R"({"properties":{"spec":{"type":"object"},"level":{"type":"integer"},"arm":{"type":"string","enum":["A","B"]},"observation":{"type":"object"},"state":{"type":"object"},"checkpoint":{"type":"integer"}},"required":["level","observation"]})"),
        [&ws](const Json& p) {
            const auto& saved=ws.project.manifest["difficultyCurve"];
            if (p.has("arm") && (p.has("spec") || !saved.has("experiment") ||
                (p.getStr("arm")!="A" && p.getStr("arm")!="B"))) throw std::runtime_error("Expected active experiment arm");
            const auto& assigned=p.getStr("arm")=="B" && !p["observation"].getBool("ranked") ?
                saved["experiment"]["variant"]:saved;
            const auto& spec=p.has("spec")?p["spec"]:assigned["spec"];
            return difficulty::evaluate(spec,difficulty::preview(ws,spec),p);
        }});
    ws.registerOp({"balance_curve_get", "Read the saved difficulty specification, per-level preset IDs and edit version.",
        Json::parse("{}"), [&ws](const Json&) { return difficulty::document(ws); }});
    ws.registerOp({"balance_curve_preview",
        "Fit measured presets [{id,losses,matches}] to curve [[level,lossRate]] starting at 1 or rules [[min,max]]. "
        "Rates are fractions. Optional maxStep bounds adjacent preset index changes. No project writes.",
        Json::parse(R"({"properties":{"spec":{"type":"object"}},"required":["spec"]})"),
        [&ws](const Json& p) { return difficulty::preview(ws, p["spec"]); }});
    ws.registerOp({"balance_curve_set",
        "Recalculate and save a reviewed balance_curve_preview specification to game.json with project history. "
        "Pass expectedVersion from balance_curve_get. No live simulation changes.",
        Json::parse(R"({"properties":{"spec":{"type":"object"},"expectedVersion":{"type":"string"}},"required":["spec","expectedVersion"]})"),
        [&ws](const Json& p) {
            difficulty::checkVersion(ws,p);
            const auto& saved=ws.project.manifest["difficultyCurve"];
            if (saved.has("experiment") || saved.has("previous")) throw std::runtime_error("Finish the experiment before saving");
            return difficulty::save(ws,difficulty::plan(ws,p["spec"]));
        }});
    ws.registerOp({"balance_curve_study","Forecast a draft or saved campaign. Source target, measured, A or B. Use server=true with expectedVersion for the operator-selected server snapshot or supply aggregate rows with level, arm, players and firstLosses only, expectedVersion and experimentId (empty for baseline).",
        Json::parse(R"({"properties":{"spec":{"type":"object"},"source":{"type":"string"},"forecast":{"type":"object"},"server":{"type":"boolean"},"rows":{"type":"array","items":{"type":"object"}},"expectedVersion":{"type":"string"},"experimentId":{"type":"string"}}})"),
        [&ws](const Json& p) { return difficulty::study(ws,p); }});
    ws.registerOp({"balance_curve_experiment","Start with a measured variant spec, unique id and percentB. Promote, rollback or finish (release rollback snapshot). Always pass expectedVersion.",
        Json::parse(R"({"properties":{"action":{"type":"string","enum":["start","promote","rollback","finish"]},"spec":{"type":"object"},"id":{"type":"string"},"percentB":{"type":"integer"},"expectedVersion":{"type":"string"}},"required":["action","expectedVersion"]})"),
        [&ws](const Json& p) { return difficulty::experiment(ws,p); }});
}
} // namespace aiverse::editor
