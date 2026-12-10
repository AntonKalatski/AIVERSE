#pragma once
// aiverse_tests helpers: effect definition parsing, particle runs.
#include "UnitTests.h"
#include "engine/fx/ParticleSystem.h"
namespace {
inline fx::EffectDef fxParse(const char* text, std::vector<std::string>* errs = nullptr) {
    fx::EffectDef d;
    std::vector<std::string> e;
    fx::parseEffect(Json::parse(text), "t.json", d, e);
    if (errs) *errs = e;
    return d;
}
} // namespace
namespace {
struct FxRun {
    fx::ParticleSystem ps;
    std::vector<fx::FxParticleInfo> parts;
    int id = -1;
    explicit FxRun(const char* json, fx::FxQuality q = fx::FxQuality::High) {
        ps.setQuality(q);
        ps.init(nullptr);
        std::vector<std::string> errs;
        fx::EffectDef d;
        fx::parseEffect(Json::parse(json), "t.json", d, errs);
        for (auto& e : errs) std::printf("    %s\n", e.c_str());
        id = ps.define("t", d);
    }
    void step(float seconds, float dt = 1 / 30.0f) { for (float t = 0; t < seconds - 1e-4f; t += dt) ps.update(dt); ps.snapshot(parts); }
};
} // namespace
