// LivePatch Stage 49: fx-entities payload parsing, adapter routing and the presenter's quiet live reconfigure
// (attachments restart with the new table, no "spawned" one-shots for entities that were already on screen,
// live particles fade instead of being killed). GPU-free: every name is a GPU asset, cues are inspected.
#include "engine/livepatch/EntityEffectsPatch.h"
#include "engine/livepatch/EffectPatch.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

using namespace aiverse;
using namespace aiverse::livepatch;
using namespace aiverse::fx;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL [livepatch fx-entities] %s\n", what); ++failures; }
}
std::span<const uint8_t> bytes(const std::string& s) {
    return {reinterpret_cast<const uint8_t*>(s.data()), s.size()};
}
struct Done final : PreparedPatch {
    Mutation publish() noexcept override { return Mutation::Done; }
    Mutation rollback() noexcept override { return Mutation::Done; }
};
} // namespace

int main() {
    // ---- payload
    {
        const std::string ok = R"({"version":"3","spectraFx":{"entities":{"type:hut":{"attach":["embers"]}}}})";
        const auto c = parseEntityEffectsCandidate(bytes(ok));
        check(c && c->version == 3 && c->block.isObject(), "valid payload parses");
        const auto cleared = parseEntityEffectsCandidate(bytes(R"({"version":"0","spectraFx":null})"));
        check(cleared && cleared->block.isNull(), "null clears the layer");
        std::string why;
        check(!parseEntityEffectsCandidate(bytes(R"({"version":3,"spectraFx":null})"), &why), "numeric version refused");
        check(!parseEntityEffectsCandidate(bytes(R"({"version":"03","spectraFx":null})")), "leading zero refused");
        check(!parseEntityEffectsCandidate(bytes(R"({"version":"1","spectraFx":null,"x":1})")), "extra field refused");
        check(!parseEntityEffectsCandidate(bytes(R"({"version":"1","spectraFx":[]})")), "array block refused");
        check(!parseEntityEffectsCandidate(bytes(R"({"version":"1","spectraFx":{"entitys":{}}})"), &why) &&
              why.find("entitys") != std::string::npos, "unknown spectraFx field refused with reason");
        check(!parseEntityEffectsCandidate(
                  bytes(R"({"version":"1","spectraFx":{"entities":{"unit":{"attach":[{"effect":"a","when":"sometimes"}]}}}})"),
                  &why) && why.find("when") != std::string::npos, "bad attach condition refused");
        check(!parseEntityEffectsCandidate(bytes("not json")), "non-JSON refused");
        check(!parseEntityEffectsCandidate(bytes(std::string(MaxEntityEffectsPayload + 1, ' '))), "oversized refused");
    }
    // ---- adapter routing next to the per-effect adapter
    {
        int begun = 0;
        auto adapter = std::make_unique<EntityEffectsAdapter>([&](const EntityEffectsCandidate&) {
            ++begun; return std::unique_ptr<PreparedPatch>(std::make_unique<Done>());
        });
        check(adapter->supports(Kind::Effect, "fx-entities"), "fx-entities supported");
        check(!adapter->supports(Kind::Effect, "fx-entities:1"), "suffix refused");
        check(!adapter->supports(Kind::Material, "fx-entities"), "other kind refused");
        check(!adapter->supports(Kind::Effect, "effect:0"), "per-effect target left to EffectAdapter");
        EitherAdapter either(std::move(adapter),
                             std::make_unique<EffectAdapter>([](int, const EffectCandidate&) { return std::unique_ptr<PreparedPatch>(); }));
        check(either.supports(Kind::Effect, "fx-entities") && either.supports(Kind::Effect, "effect:4"), "both owners reachable");
        Envelope e{};
        e.kind = Kind::Effect;
        e.target = "fx-entities";
        check(either.prepare(e, bytes(R"({"version":"0","spectraFx":null})")) != nullptr && begun == 1, "prepare reaches host");
        check(either.prepare(e, bytes(R"({"version":"0"})")) == nullptr && begun == 1, "bad payload never reaches host");
    }
    // ---- presenter: live layer replaces a selector's attachments quietly
    {
        const Json base = Json::parse(R"({"entities":{"unit":{"attach":["smoke"],"on":{"spawned":"flash"}}}})");
        const Json layer = Json::parse(R"({"entities":{"unit":{"attach":["embers","sparks"]},"type:hut":{"attach":[]}}})");
        // Route ids restart at every configure(); resolve each cue's asset when it is flushed.
        std::vector<SpectraFxCue> cues;
        std::vector<std::string> cueAssets;
        std::map<uint32_t, std::string> routes;
        ParticleSystem cpu;
        auto backend = [&] {
            SpectraFxEntityEffects::Backend b;
            b.cpu = &cpu;
            b.isGpuAsset = [](const std::string&) { return true; };
            b.routeGpu = [&](uint32_t id, const std::string& asset, float) { routes[id] = asset; };
            return b;
        };
        auto record = [&](const SpectraFxCue& c) { cues.push_back(c); cueAssets.push_back(routes[c.id]); };
        auto plays = [&](const std::string& asset) {
            size_t n = 0;
            for (size_t i = 0; i < cues.size(); ++i) n += cues[i].action == SpectraFxCue::Action::Play && cueAssets[i] == asset;
            return n;
        };
        SpectraFxEntityEffects fx;
        SpectraFxEntityTable t0;
        check(t0.read(base), "base table");
        fx.configure(std::move(t0), backend());
        const std::vector<std::string> selectors{"*", "unit", "type:tank"};
        auto frame = [&](float dt) {
            fx.beginFrame(dt);
            fx.entity(7, fx.rule(selectors), {{1, 0, 2}, {0, 0, 1}});
            fx.entity(8, fx.rule(selectors), {{4, 0, 2}, {0, 0, 1}});
            fx.endFrame();
            fx.flushGpu(record);
        };
        frame(0.016f);
        check(plays("flash") == 2 && plays("smoke") == 2, "base: two spawn flashes, two smoke attachments");
        const auto killsBefore = std::count_if(cues.begin(), cues.end(), [](const SpectraFxCue& c) {
            return c.action == SpectraFxCue::Action::Kill; });
        // Paused live edit: rules + layer, quiet re-adopt.
        SpectraFxEntityTable t1;
        check(t1.read(base) && t1.read(layer), "layer merges after base");
        fx.configure(std::move(t1), backend(), true);
        frame(0.0f);
        check(plays("flash") == 2, "no new spawn flash after the live edit");
        check(plays("embers") == 2 && plays("sparks") == 2, "layer attachments started for both entities");
        check(plays("smoke") == 2, "replaced attachment not restarted");
        const auto kills = std::count_if(cues.begin(), cues.end(), [](const SpectraFxCue& c) {
            return c.action == SpectraFxCue::Action::Kill; });
        check(kills == killsBefore, "live edit fades old particles instead of killing them");
        // A later normal frame: a brand-new entity still gets its spawn flash.
        fx.beginFrame(0.016f);
        fx.entity(9, fx.rule(selectors), {{0, 0, 0}, {0, 0, 1}});
        fx.endFrame();
        fx.flushGpu(record);
        check(plays("flash") == 3, "new entity after the edit plays spawned");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("livepatch fx-entities: PASS");
    return 0;
}
