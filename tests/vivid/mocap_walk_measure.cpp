// MotionWeave walk-cycle measurement: captured BVH walks retargeted to the VIVID reference figure.
//
//   aiverse_vivid_mocap_walk_measure <dir-with-bvh-files> [--check] [--dump DIR] [clip.bvh ...]
//
// For every clip (default: the museum's CMU walks 16_15, 35_01, 35_03, 35_05 that exist in <dir>) the
// VIVID figure (HumanDNA preset "warm") receives vivid::humanMocapWalk; render::measureWalkLoop reports
// the loop seam (pose gap, velocity jump and its ratio to the step-to-step variation inside the loop)
// and per-foot stance slip (planted ankle speed / drift, ground skating of heel and toe). One JSON line
// per clip and configuration (stance lock on = shipped; off = retarget alone) in metres and m/s.
// --check exits non-zero when a shipped clip exceeds the acceptance limits printed with the results.
// The clips are third-party data (CMU mocap licence): never committed, the directory comes from the caller.
#include "engine/character/vivid/HumanPreview.h"
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/render/WalkLoopQuality.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <array>
#include <filesystem>
#include <utility>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace aiverse;

namespace {
struct Limits {
    float seamRatio = 2.0f;           // seam velocity jump <= 2x the largest natural step-to-step change
    float seamGapMeters = 0.001f;     // C0 at the loop point
    float plantedSpeed = 0.02f;       // mean planted-ankle speed, m/s
    float plantedDrift = 0.015f;      // ankle drift within one plant, m
    float skatePerLoop = 0.06f;       // grounded heel/toe travel per loop and foot, m
    float penetration = 0.01f;        // heel/toe below the foot-flat floor level, m
};

std::string nodeName(const render::Model& m, int n) { return n >= 0 && size_t(n) < m.nodes.size() ? m.nodes[size_t(n)].name : std::string("-"); }

using ToePoints = std::pair<std::array<int, 2>, std::array<render::float3, 2>>;
std::filesystem::path dumpDir;   // --dump DIR: per-key CSV (ankle, toe, stance weights) per clip and configuration

void dumpKeys(const char* clipName, const char* config, const render::Model& model, const vivid::HumanMocapWalk& walk,
              const ToePoints& toe, float unitsPerMeter) {
    if (dumpDir.empty()) return;
    std::filesystem::create_directories(dumpDir);
    std::ofstream out(dumpDir / (std::string(clipName) + "." + config + ".csv"));
    out << "k,t,leg,ax,ay,az,tx,ty,tz,wa,wt\n";
    render::Pose bind; render::bindPose(model, bind);
    const int N = int(std::lround(walk.clip.duration / walk.keyTime));
    std::vector<render::mat4> w;
    for (int k = 0; k <= N; ++k) {
        const float t = k == N ? walk.clip.duration : float(k) * walk.keyTime;
        render::Pose p = bind; render::sampleClip(walk.clip, t, p); render::worldMatrices(model, p, w);
        for (int s = 0; s < 2; ++s) {
            const auto a = w[size_t(walk.legs[size_t(s)].ankle)].transformPoint({}) * (1.f / unitsPerMeter);
            const int tn = toe.first[size_t(s)];
            const auto q = tn >= 0 ? w[size_t(tn)].transformPoint(toe.second[size_t(s)]) * (1.f / unitsPerMeter) : render::float3{};
            const auto& sa = walk.stance[size_t(s)];
            const auto& st = walk.toeStance[size_t(s)];
            out << k << ',' << t << ',' << s << ',' << a.x << ',' << a.y << ',' << a.z << ',' << q.x << ',' << q.y << ',' << q.z << ','
                << (size_t(k) < sa.size() ? sa[size_t(k)] : 0.f) << ',' << (size_t(k) < st.size() ? st[size_t(k)] : 0.f) << '\n';
        }
    }
}
bool report(const char* clipName, const char* config, const render::Model& model, const vivid::HumanMocapWalk& walk,
            const ToePoints& toe, float unitsPerMeter, const Limits& limits, bool shipped) {
    render::WalkLoopQualityOptions qo;
    qo.toeNode = toe.first; qo.toeLocal = toe.second;   // the same toe point for every configuration
    const auto q = render::measureWalkLoop(model, walk.clip, walk.legs, walk.stance, walk.keyTime, qo);
    dumpKeys(clipName, config, model, walk, toe, unitsPerMeter);
    const float m = 1.f / unitsPerMeter;
    std::printf("{\"clip\":\"%s\",\"config\":\"%s\",\"frames\":[%d,%d],\"cycles\":%d,\"duration\":%.4f,\"stride_m\":%.4f,"
                "\"speed_mps\":%.3f,\"loopMismatch\":%.3f,\"maxStanceSlide_m\":%.4f,"
                "\"seam\":{\"gap_m\":%.5f,\"jump_mps\":%.3f,\"jumpNode\":\"%s\",\"ratio\":%.2f,\"ratioNode\":\"%s\","
                "\"angularJump_rps\":%.2f,\"angularRatio\":%.2f,\"angularNode\":\"%s\"},\"legs\":[",
                clipName, config, walk.firstFrame, walk.lastFrame, walk.cycles, double(walk.clip.duration),
                double(walk.strideLength * m), double(walk.speed * m), double(walk.loopMismatch), double(walk.maxStanceSlide * m),
                double(q.seamGap * m), double(q.seamJump * m), nodeName(model, q.seamJumpNode).c_str(), double(q.seamRatio),
                nodeName(model, q.seamRatioNode).c_str(), double(q.seamAngularJump), double(q.seamAngularRatio),
                nodeName(model, q.seamAngularNode).c_str());
    bool ok = q.seamRatio <= limits.seamRatio && q.seamGap * m <= limits.seamGapMeters;
    for (int s = 0; s < 2; ++s) {
        const auto& l = q.legs[size_t(s)];
        std::printf("%s{\"leg\":\"%s\",\"plants\":%d,\"planted\":%.2f,\"plantedSpeedMean_mps\":%.4f,\"plantedSpeedMax_mps\":%.4f,"
                    "\"plantedDrift_m\":%.4f,\"skatePerLoop_m\":%.4f,\"skateHeel_m\":%.4f,\"skateToe_m\":%.4f,\"skateSpeedMax_mps\":%.3f,"
                    "\"penetration_m\":%.4f,\"penetrationHeel_m\":%.4f,\"penetrationToe_m\":%.4f,\"swingClearance_m\":%.4f}",
                    s ? "," : "", s ? "right" : "left", l.plants, double(l.plantedFraction), double(l.plantedSpeedMean * m),
                    double(l.plantedSpeedMax * m), double(l.plantedDrift * m), double(l.skateDistance * m), double(l.skateHeel * m), double(l.skateToe * m),
                    double(l.skateSpeedMax * m), double(l.penetration * m), double(l.penetrationHeel * m),
                    double(l.penetrationToe * m), double(l.swingClearance * m));
        ok = ok && l.plantedSpeedMean * m <= limits.plantedSpeed && l.plantedDrift * m <= limits.plantedDrift &&
             l.skateDistance * m <= limits.skatePerLoop && l.penetration * m <= limits.penetration;
    }
    std::printf("],\"withinLimits\":%s}\n", ok ? "true" : "false");
    return ok || !shipped;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: %s <bvh-dir> [--check] [clip.bvh ...]\n", argv[0]); return 2; }
    const std::filesystem::path dir = argv[1];
    bool check = false;
    std::vector<std::string> clips;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--check")) check = true;
        else if (!std::strcmp(argv[i], "--dump") && i + 1 < argc) dumpDir = argv[++i];
        else clips.push_back(argv[i]);
    }
    if (clips.empty()) clips = {"16_15.bvh", "35_01.bvh", "35_03.bvh", "35_05.bvh"};

    const auto dna = vivid::HumanDNA::preset("warm");
    auto asset = vivid::generateHumanFigure(dna, vivid::GroomQuality::Low, vivid::HumanMaterialQuality::Low);
    const render::Model& model = *asset.head;
    const float stature = model.boundsMax.y - model.boundsMin.y;
    const float unitsPerMeter = stature / dna.anatomy.heightMeters;
    const Limits limits;
    std::printf("{\"figure\":\"vivid warm\",\"nodes\":%zu,\"stature_units\":%.3f,\"unitsPerMeter\":%.4f,\"limits\":{\"seamRatio\":%.2f,"
                "\"seamGap_m\":%.4f,\"plantedSpeedMean_mps\":%.3f,\"plantedDrift_m\":%.3f,\"skatePerLoop_m\":%.3f,\"penetration_m\":%.3f}}\n",
                model.nodes.size(), double(stature), double(unitsPerMeter), double(limits.seamRatio), double(limits.seamGapMeters),
                double(limits.plantedSpeed), double(limits.plantedDrift), double(limits.skatePerLoop), double(limits.penetration));
    int measured = 0; bool ok = true;
    for (const auto& name : clips) {
        std::ifstream in(dir / name, std::ios::binary);
        if (!in) { std::printf("{\"clip\":\"%s\",\"error\":\"missing\"}\n", name.c_str()); ok = false; continue; }
        try {
            const auto motion = render::parseBvhMotion(std::string(std::istreambuf_iterator<char>(in), {}));
            render::BvhWalkCycleOptions options; options.name = "mocap:" + name;
            const auto shipped = vivid::humanMocapWalk(model, motion, options);
            const ToePoints toe{shipped.toeNode, shipped.toeLocal};
            ok = report(name.c_str(), "shipped", model, shipped, toe, unitsPerMeter, limits, true) && ok;
            {
                render::BvhWalkCycleOptions o = options; o.groundHeels = false;
                (void)report(name.c_str(), "no-heel-ground", model, vivid::humanMocapWalk(model, motion, o), toe, unitsPerMeter, limits, false);
            }
            {
                render::BvhWalkCycleOptions o = options; o.loopBlendSeconds = 0;
                (void)report(name.c_str(), "no-seam-blend", model, vivid::humanMocapWalk(model, motion, o), toe, unitsPerMeter, limits, false);
            }
            // The 2026-11-30 behaviour: ankle lock only, lock strength = stance weight, linear loop closure.
            options.lockToes = false; options.lockFullAt = 1.f; options.loopBlendSeconds = 0; options.groundHeels = false;
            (void)report(name.c_str(), "previous", model, vivid::humanMocapWalk(model, motion, options), toe, unitsPerMeter, limits, false);
            options.lockStanceFeet = false;
            (void)report(name.c_str(), "no-stance-lock", model, vivid::humanMocapWalk(model, motion, options), toe, unitsPerMeter, limits, false);
            ++measured;
        } catch (const std::exception& ex) {
            std::printf("{\"clip\":\"%s\",\"error\":\"%s\"}\n", name.c_str(), ex.what());
            ok = false;
        }
    }
    std::printf("{\"measured\":%d,\"withinLimits\":%s}\n", measured, ok ? "true" : "false");
    return check && (!ok || measured == 0) ? 1 : 0;
}
