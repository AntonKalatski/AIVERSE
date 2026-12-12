// JSON view of a host's ComputeRuntime for Studio (Compute Profiler panel), MCP and tests: where each catalogued
// algorithm runs now (CPU reference or GPU twin), why it switched, what it costs, and how the frame is loaded.
// Also applies the panel's actions (mode per algorithm, bounded capture). Host thread only, like ComputeRuntime.
#pragma once
#include "ComputeRuntime.h"
#include "engine/data/Json.h"
#include <stdexcept>
#include <string>

namespace aiverse::compute {

inline const char* computePathName(ComputePath p) { return p == ComputePath::Gpu ? "gpu" : "cpu"; }

inline Json computeTwinStatsJson(const TwinFrameStats& s) {
    Json o = Json::object();
    o.set("cpuCalls", Json::number(int64_t(s.cpuCalls)));
    o.set("gpuCalls", Json::number(int64_t(s.gpuCalls)));
    o.set("cpuMs", Json::number(double(s.cpuNs) / 1e6, 4));
    o.set("gpuHostMs", Json::number(double(s.gpuHostNs) / 1e6, 4));
    o.set("gpuMs", Json::number(double(s.gpuNs) / 1e6, 4));
    o.set("gpuTimed", Json::number(int64_t(s.gpuTimed)));
    o.set("uploadBytes", Json::number(int64_t(s.uploadBytes)));
    o.set("readbackBytes", Json::number(int64_t(s.readbackBytes)));
    return o;
}

// Applies one action: "status" (none), "mode" {twin: id or "*", mode: auto|cpu|gpu}, "capture" {frames 1..600},
// "stop". Throws std::runtime_error on invalid input.
inline void applyComputeAction(ComputeRuntime& rt, const std::string& action, const std::string& twin,
                               const std::string& mode, uint32_t frames) {
    if (action == "status") return;
    if (action == "mode") {
        if (mode != "auto" && mode != "cpu" && mode != "gpu") throw std::runtime_error("Invalid compute mode");
        const ComputeMode m = parseComputeMode(mode);
        if (twin == "*") { rt.policy().setAllModes(m); return; }
        const int i = computeTwinIndex(twin);
        if (i < 0) throw std::runtime_error("Unknown compute algorithm '" + twin + "'");
        rt.policy().setMode(i, m);
        return;
    }
    if (action == "capture") {
        if (frames < 1 || frames > kMaxComputeCaptureFrames) throw std::runtime_error("Invalid compute capture size");
        rt.profiler().start(frames);
        return;
    }
    if (action == "stop") { rt.profiler().stop(); return; }
    throw std::runtime_error("Invalid compute profiler action");
}

// The full report. `rt` may be null (no match yet): then only the catalogue is listed.
inline Json computeReportJson(ComputeRuntime* rt) {
    Json out = Json::object();
    out.set("available", Json::fromBool(rt != nullptr));
    Json twins = Json::array();
    const auto catalog = computeTwins();
    std::array<TwinFrameStats, kComputeTwinCount> captured{};
    size_t capturedFrames = 0;
    if (rt) {
        captured = rt->profiler().totals();
        capturedFrames = rt->profiler().frames().size();
        gfx::Device* d = rt->deviceCreated() ? rt->device() : nullptr;
        out.set("device", d ? Json::string(d->info().name) : Json());
        out.set("frames", Json::number(int64_t(rt->frames())));
        const ComputeFrame& last = rt->profiler().lastFrame();
        Json load = Json::object();
        load.set("cpuFrameMs", Json::number(last.cpuFrameMs, 3));
        load.set("gpuFrameMs", Json::number(last.gpuFrameMs, 3));
        out.set("load", std::move(load));
        Json history = Json::array();
        for (const auto& h : rt->history()) {
            Json f = Json::array();
            f.push(Json::number(double(h.cpuFrameMs), 3));
            f.push(Json::number(double(h.gpuFrameMs), 3));
            f.push(Json::number(double(h.computeCpuMs), 4));
            f.push(Json::number(double(h.computeGpuMs), 4));
            history.push(std::move(f));
        }
        out.set("history", std::move(history));   // [cpuFrameMs, gpuFrameMs, computeCpuMs, computeGpuMs] per frame
        Json capture = Json::object();
        capture.set("active", Json::fromBool(rt->profiler().capturing()));
        capture.set("target", Json::number(int64_t(rt->profiler().target())));
        capture.set("frames", Json::number(int64_t(capturedFrames)));
        capture.set("droppedGpuScopes", Json::number(int64_t(rt->profiler().droppedGpuScopes())));
        out.set("capture", std::move(capture));
        Json log = Json::array();
        for (const auto& s : rt->policy().switches()) {
            Json e = Json::object();
            e.set("frame", Json::number(int64_t(s.frame)));
            e.set("twin", Json::string(std::string(catalog[s.twin].id)));
            e.set("from", Json::string(computePathName(s.from)));
            e.set("to", Json::string(computePathName(s.to)));
            e.set("reason", Json::string(std::string(switchReasonName(s.reason))));
            e.set("cpuMs", Json::number(double(s.cpuMs), 4));
            e.set("gpuMs", Json::number(double(s.gpuMs), 4));
            log.push(std::move(e));
        }
        out.set("switches", std::move(log));
    }
    for (size_t i = 0; i < catalog.size(); ++i) {
        const TwinInfo& t = catalog[i];
        Json row = Json::object();
        row.set("id", Json::string(std::string(t.id)));
        row.set("area", Json::string(std::string(t.area)));
        row.set("check", Json::string(std::string(twinCheckName(t.check))));
        row.set("cpu", Json::string(std::string(t.cpu)));
        row.set("gpu", Json::string(std::string(t.gpu)));
        row.set("switchableLive", Json::fromBool(t.switchableLive()));
        if (rt) {
            const int k = int(i);
            const ComputePolicy& p = rt->policy();
            row.set("live", Json::fromBool(rt->seen(k)));
            row.set("mode", Json::string(std::string(computeModeName(p.mode(k)))));
            row.set("path", Json::string(computePathName(p.running(k))));
            row.set("gpuAvailable", Json::fromBool(p.gpuAvailable(k)));
            row.set("elements", Json::number(int64_t(p.lastElements(k))));
            row.set("cpuMsPerElement", Json::number(p.cpuCostPerElement(k), 9));
            row.set("gpuMsPerElement", Json::number(p.gpuCostPerElement(k), 9));
            row.set("avgCpuMs", Json::number(rt->averageCpuMs(k), 4));
            row.set("avgGpuMs", Json::number(rt->averageGpuMs(k), 4));
            row.set("last", computeTwinStatsJson(rt->profiler().lastFrame().twins[i]));
            if (capturedFrames) row.set("captured", computeTwinStatsJson(captured[i]));
        }
        twins.push(std::move(row));
    }
    out.set("twins", std::move(twins));
    return out;
}

}  // namespace aiverse::compute
