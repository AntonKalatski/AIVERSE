#include "apps/client/ClientPulse.h"
#include "tests/AlwaysCheck.h"
#include <fstream>
#include <vector>
#include <utility>

namespace {
struct Device {
    aiverse::gfx::GpuTimingRouter router;
    std::vector<uint64_t> issued;
    double milliseconds = 2.;
    auto& gpuTimingRouter() { return router; }
    uint64_t frameSerial() const { return 0; }
    bool timeGpuFrame(uint64_t tag) { issued.push_back(tag); return true; }
    auto takeGpuTimings() {
        std::vector<aiverse::gfx::GpuTimingRouter::Sample> results;
        for (auto tag : issued) results.push_back({tag, milliseconds, true});
        issued.clear();
        return results;
    }
};
}
int main() {
    using namespace aiverse;
    using namespace std::chrono_literals;
    namespace fs = std::filesystem;
    using Clock = std::chrono::steady_clock;
    const auto root = std::string("pulse-recovery-") + std::to_string(Clock::now().time_since_epoch().count());
    AIVERSE_TEST_CHECK(pulse::identity("hello") == "a430d84680aabd0b");
    // A one-frame capture has no later offer to replace a lost first one.
    // Immediate shutdown must drain that snapshot, without any retry or sleep.
    {
        pulse::Recorder source;
        AIVERSE_TEST_CHECK(source.start({.preFrames=1, .postFrames=0, .thresholdMs=0}));
        AIVERSE_TEST_CHECK(source.record(pulse::Frame{}));
        const auto once = root + "-single";
        {
            client::ClientPulseRecovery writer(once.c_str());
            writer.offer(source);
        }
        const auto checkpoint = fs::path(once) / "recent.jsonl";
        std::ifstream saved(checkpoint);
        std::string row;
        int frames = 0;
        while (std::getline(saved, row)) if (row.starts_with("{\"f\":")) ++frames;
        AIVERSE_TEST_CHECK(frames == 1);
        saved.close();
        fs::remove(checkpoint);
        fs::remove(once);
    }
    Device device;
    auto capture = client::ClientPulse::start(device, (root+".jsonl").c_str(), "0", true, true);
    AIVERSE_TEST_CHECK(capture);
    capture->enableRecovery(root.c_str());
    const auto file = fs::path(root)/"recent.jsonl";
    const auto other = device.router.subscribe();
    const auto start = Clock::now();
    for (int i=0; i<181; ++i) {
        // Third callback's successful but sub-resolution elapsed query
        // arrives at the fourth callback. Its GPU duration must stay unknown.
        device.milliseconds = i == 3 ? 0. : 2.;
        auto* frame = capture->begin(device, start+i*10ms, false);
        AIVERSE_TEST_CHECK(frame);
        if (!i) {
            AIVERSE_TEST_CHECK(device.issued.empty());
            device.router.unsubscribe(other);
        }
        frame->mapIdentity = pulse::identity("map");
        frame->projectIdentity = pulse::identity("game");
        capture->finish(start+i*10ms+3ms);
        pulse::timed(pulse::Phase::End, [] {});
        capture->afterFrame(start+i*10ms+4ms);
        pulse::timed(pulse::Phase::Begin, [] {});
        if (i==1) {
            for (int j=0; j<500 && !fs::exists(file); ++j) std::this_thread::sleep_for(2ms);
            AIVERSE_TEST_CHECK(fs::exists(file) && !fs::exists(root+".jsonl"));
        }
    }
    AIVERSE_TEST_CHECK(capture->shutdown(device));
    AIVERSE_TEST_CHECK(!pulse::platformTiming.enabled);
    std::ifstream input(file);
    std::string line;
    size_t count = 0;
    while (std::getline(input, line)) {
        AIVERSE_TEST_CHECK(!line.empty() && line.back()=='}');
        if (line.starts_with("{\"f\":")) {
            AIVERSE_TEST_CHECK(line.find("\"platform.begin\"")!=std::string::npos);
            AIVERSE_TEST_CHECK(line.find("\"serialDomain\":\"callback\"")!=std::string::npos);
            AIVERSE_TEST_CHECK(line.find(pulse::identity("map"))!=std::string::npos);
            ++count;
        }
    }
    input.close();
    AIVERSE_TEST_CHECK(count && count <= 120);
    std::ifstream final(root+".jsonl");
    std::string all{std::istreambuf_iterator<char>(final), {}};
    AIVERSE_TEST_CHECK(all.find("{\"gpu\":2,\"ms\":2")!=std::string::npos);
    AIVERSE_TEST_CHECK(all.find(R"({"gpu":3,)") == std::string::npos);
    AIVERSE_TEST_CHECK(all.find(R"({"gpu":4,"ms":2)") != std::string::npos);
    final.close();
    fs::remove(file);
    fs::remove(root);
    fs::remove(root+".jsonl");
}
