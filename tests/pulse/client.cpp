#include "apps/client/ClientPulse.h"
#if defined(_WIN32) && (defined(near) || defined(far))
#error "ClientPulse must not leak the Windows near and far macros"
#endif
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <fstream>
#include <limits>
#include <utility>
#include <vector>

using aiverse::client::ClientPulse;
using Router = aiverse::gfx::GpuTimingRouter;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {
struct Device {
    Router router;
    uint64_t serial = 0;
    std::vector<uint64_t> issued;
    std::vector<Router::Sample> completed;

    Router& gpuTimingRouter() { return router; }
    uint64_t frameSerial() const { return serial; }
    bool timeGpuFrame(uint64_t tag) { issued.push_back(tag); return true; }
    auto takeGpuTimings() { return std::exchange(completed, {}); }
};

std::string read(const std::string& path) {
    std::ifstream in(path);
    AIVERSE_TEST_CHECK(in);
    return {std::istreambuf_iterator<char>(in), {}};
}
} // namespace

int main() {
    Device device;
    const auto path = "pulse-client-" + std::to_string(Clock::now().time_since_epoch().count()) + ".jsonl";
    AIVERSE_TEST_CHECK(!ClientPulse::start(device, nullptr, nullptr, true));
    AIVERSE_TEST_CHECK(!ClientPulse::start(device, "", nullptr, true));
    AIVERSE_TEST_CHECK(!ClientPulse::start(device, path.c_str(), "10oops", true));
    AIVERSE_TEST_CHECK(!ClientPulse::start(device, path.c_str(), "nan", true));
    AIVERSE_TEST_CHECK(device.router.subscribers() == 0);

    const auto other = device.router.subscribe();
    AIVERSE_TEST_CHECK(device.router.request(device, other, 17));
    auto capture = ClientPulse::start(device, path.c_str(), "25", true);
    AIVERSE_TEST_CHECK(capture);
    const Clock::time_point start{};
    // Unknown serial and late startup do not attribute GPU time or fire a trigger.
    AIVERSE_TEST_CHECK(capture->begin(device, start, true));
    AIVERSE_TEST_CHECK(!capture->memoryDue(start));
    AIVERSE_TEST_CHECK(!ClientPulse::bytesFromMiB(-1));
    AIVERSE_TEST_CHECK(!ClientPulse::bytesFromMiB(std::numeric_limits<double>::infinity()));
    AIVERSE_TEST_CHECK(!ClientPulse::bytesFromMiB(std::numeric_limits<double>::quiet_NaN()));
    AIVERSE_TEST_CHECK(ClientPulse::bytesFromMiB(1.5) == 1572864);
    capture->finish(start + 14ms);
    capture->afterFrame(start + 13ms); // invalid boundary is omitted
    device.serial = 17;
    auto* sample = capture->begin(device, start + 40ms, false);
    AIVERSE_TEST_CHECK(sample && sample == capture->pending());
    AIVERSE_TEST_CHECK(capture->memoryDue(start + 40ms));
    sample->memory.emplace().processBytes = ClientPulse::bytesFromMiB(1.5);
    aiverse::render::Camera camera;
    camera.setPose({1, 2, 3}, {});
    capture->camera(*sample, camera, 960, 540);
    AIVERSE_TEST_CHECK(!sample->pose);
    sample->shadows = 0;
    sample->postfx = 3;
    int calls = 0;
    ClientPulse::measure(nullptr, "render.fx", [&] { ++calls; });
    ClientPulse::measure(sample, "render.scene", [&] { ++calls; });
    ClientPulse::measureType(nullptr, aiverse::pulse::ResourceKind::Load, 19, [&] { ++calls; });
    ClientPulse::measureType(sample, aiverse::pulse::ResourceKind::Wait, 33, [&] { ++calls; });
    AIVERSE_TEST_CHECK(calls == 4);
    AIVERSE_TEST_CHECK(sample->hasCamera && sample->eye[0] == 1 && sample->eye[2] == 3 && sample->yaw == 0);
    sample->region = "map.4";
    sample->tick = 71;
    sample->addScope("scene", 3);
    sample->addEvent("ready");
    capture->afterFrame(start + 45ms); // not finished
    capture->finish(start + 46ms);
    capture->afterFrame(start + 51ms);
    capture->afterFrame(start + 57ms); // host overlay, do not move the boundary
    device.serial = 21;
    auto* next = capture->begin(device, start + 68ms, false);
    AIVERSE_TEST_CHECK(next && !next->hasCamera && !next->tick);
    AIVERSE_TEST_CHECK(!next->memory && !capture->memoryDue(start + 68ms));
    capture->camera(*next, camera, 960, 540);
    capture->finish(start + 73ms);
    AIVERSE_TEST_CHECK(device.issued.size() == 3);
    // Reverse GPU completion order and an independent subscriber with the same client tag.
    device.completed = {{device.issued[2], 0, false}, {device.issued[1], 13, true}, {device.issued[0], 91, true}};
    device.serial = 24;
    AIVERSE_TEST_CHECK(capture->begin(device, start + 84ms, false));
    AIVERSE_TEST_CHECK(!capture->memoryDue(start + 539ms));
    AIVERSE_TEST_CHECK(capture->memoryDue(start + 540ms));
    AIVERSE_TEST_CHECK(capture->shutdown(device));
    AIVERSE_TEST_CHECK(device.router.subscribers() == 1 && device.router.pendingRequests() == 0);
    const auto delivered = device.router.take(other);
    AIVERSE_TEST_CHECK(delivered.size() == 1 && delivered[0].tag == 17 && delivered[0].milliseconds == 91);
    const auto bytes = read(path);
    AIVERSE_TEST_CHECK(bytes.find(R"("pacing":{"endFrameMs":5,"nextFrameMs":17})") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find("pacing") == bytes.rfind("pacing"));
    AIVERSE_TEST_CHECK(bytes.find(R"("stream.wait":)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("kind":"type_wait","id":"type.33")") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find("type.19") == std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("samples":1,"firstBytes":1572864)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("ms":28,"body":6)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("trigger":"threshold")") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("gpu":17,"ms":13)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("gpu":21)") == std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("serial":24)") == std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("shadows":0,"postfx":3)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("tick":71)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("region":"map.4")") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("events":["first_view","ready"])") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find("first_view") == bytes.rfind("first_view"));
    AIVERSE_TEST_CHECK(bytes.find(R"("render.scene":)") != std::string::npos);
    AIVERSE_TEST_CHECK(bytes.find(R"("scene":3)") != std::string::npos);

    auto duplicate = ClientPulse::start(device, path.c_str(), nullptr, false);
    AIVERSE_TEST_CHECK(duplicate && duplicate->begin(device, start, false));
    AIVERSE_TEST_CHECK(duplicate->begin(device, start + 1ms, false));
    AIVERSE_TEST_CHECK(!duplicate->shutdown(device));
    AIVERSE_TEST_CHECK(read(path) == bytes);
    AIVERSE_TEST_CHECK(std::filesystem::remove(path));

    // Browser export finishes while the client is still alive. The same
    // exclusive native writer is used with the tab's in-memory filesystem.
    for (const char* bad : {"0", "-1", "1801", "2x", "42949672960"})
        AIVERSE_TEST_CHECK(!ClientPulse::start(device, path.c_str(), "0", false, false, bad));
    AIVERSE_TEST_CHECK(!ClientPulse::start(device, path.c_str(), "15", false, false, "2"));
    auto bounded = ClientPulse::start(device, path.c_str(), "0", false, false, "2");
    AIVERSE_TEST_CHECK(bounded && !bounded->ready());
    AIVERSE_TEST_CHECK(bounded->begin(device, start, true));
    AIVERSE_TEST_CHECK(bounded->begin(device, start + 10ms, false));
    AIVERSE_TEST_CHECK(bounded->begin(device, start + 20ms, true));
    AIVERSE_TEST_CHECK(bounded->begin(device, start + 30ms, false));
    AIVERSE_TEST_CHECK(!bounded->ready() && !std::filesystem::exists(path));
    AIVERSE_TEST_CHECK(!bounded->begin(device, start + 40ms, false));
    AIVERSE_TEST_CHECK(bounded->ready() && !bounded->pending());
    AIVERSE_TEST_CHECK(bounded->shutdown(device));
    const auto window = read(path);
    AIVERSE_TEST_CHECK(std::count(window.begin(), window.end(), '\n') == 4);
    AIVERSE_TEST_CHECK(std::filesystem::remove(path));
}
