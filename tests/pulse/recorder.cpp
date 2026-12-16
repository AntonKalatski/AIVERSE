#include "engine/pulse/Recorder.h"
#include "tests/AlwaysCheck.h"
#include <chrono>
#include <iostream>
#include <string>

using namespace aiverse::pulse;
#define CHECK AIVERSE_TEST_CHECK

namespace {

Frame sample(uint64_t number, double interval = 10) {
    Frame f;
    f.frame = number;
    f.serial = 100 + number;
    f.tick = number / 2;
    f.ms = interval;
    f.bodyMs = interval - 1;
    f.seconds = number * 0.01;
    return f;
}

std::string exportTrace(const Recorder& r) {
    std::ostringstream stream;
    stream << std::hex; // observer stream formatting cannot corrupt JSON
    CHECK(r.writeJsonl(stream));
    return stream.str();
}

void thresholdAndWrap() {
    Recorder r;
    CHECK(!r.active() && !r.ready() && !r.mark() && !r.record(sample(0)));
    CHECK(r.start({2, 2, 20}));
    CHECK(!r.start({1, 0, 0}));
    Frame first = sample(0, 70);
    first.startup = true;
    CHECK(r.record(first) && !r.triggered());
    CHECK(r.recordGpu(100, 19.5));
    for (uint64_t i = 1; i < 13; ++i) CHECK(r.record(sample(i, 20)));
    CHECK(!r.triggered() && r.size() == 3);
    CHECK(!r.recordGpu(102, 10));
    CHECK(r.record(sample(13, 30)) && r.triggered() && !r.ready());
    CHECK(!r.mark() && !r.record(sample(13)));
    CHECK(r.record(sample(14, 33)));
    CHECK(r.active() && r.size() == 4);
    CHECK(r.record(sample(15)) && !r.active() && r.ready() && r.size() == 5);
    CHECK(!r.record(sample(16)));
    CHECK(!r.recordGpu(115, -1) && !r.recordGpu(110, 11) && !r.recordGpu(116, 10));
    CHECK(r.recordGpu(115, 8.5) && r.recordGpu(113, 24) && !r.recordGpu(113, 25));
    std::istringstream input(exportTrace(r));
    std::string line;
    for (int i = 11; i <= 15; ++i) {
        CHECK(std::getline(input, line));
        CHECK(line.starts_with(R"({"f":)" + std::to_string(i) + ','));
        CHECK((line.find(R"("trigger":"threshold")") != std::string::npos) == (i == 13));
        if (i == 13 || i == 15) {
            CHECK(std::getline(input, line));
            CHECK(line == (i == 13 ? R"({"gpu":113,"ms":24,"p":{}})" : R"({"gpu":115,"ms":8.5,"p":{}})"));
        }
    }
    CHECK(!std::getline(input, line));
    CHECK(!r.start({Recorder::kMaxFrames, 0, 0}));
    CHECK(!r.start({1, SIZE_MAX, 0}));
    CHECK(!r.start({0, 0, -1}));
    CHECK(!r.start({0, 0, std::numeric_limits<double>::quiet_NaN()}));
    CHECK(r.ready() && r.size() == 5);
    CHECK(r.start({0, 0, 5}) && r.record(sample(0)) && r.ready());
    CHECK(exportTrace(r).find(R"("gpu")") == std::string::npos);
}

void manualCapture() {
    Recorder r;
    std::ostringstream stream;
    CHECK(!r.writeJsonl(stream));
    CHECK(r.start({0, 1, 0}));
    CHECK(r.record(sample(0, 500)) && !r.triggered());
    CHECK(r.mark() && !r.mark());
    Frame bad = sample(1, std::numeric_limits<double>::infinity());
    CHECK(!r.record(bad));
    bad = sample(1);
    bad.hasCamera = true;
    bad.eye[1] = std::numeric_limits<double>::quiet_NaN();
    CHECK(!r.record(bad));
    bad = sample(1);
    bad.serial = 100;
    CHECK(!r.record(bad));
    bad = sample(1);
    bad.lod = std::numeric_limits<float>::quiet_NaN();
    CHECK(!r.record(bad));
    bad = sample(1);
    bad.textures = 0;
    CHECK(!r.record(bad));
    bad = sample(1);
    bad.bodyMs = -1;
    CHECK(!r.record(bad));
    Frame f;
    f.frame = 1;
    f.ms = 11;
    f.seconds = 0.25;
    f.lod = .75f;
    f.textures = 2;
    CHECK(f.addEvent("rain") && f.addEvent("rain") && f.addEvent("night"));
    CHECK(!f.region.assign("invalid/path") && !f.addEvent("quoted\"text"));
    CHECK(f.addScope("sim", 2) && f.addScope("sim", 1.5));
    CHECK(!f.addScope("sim", -1) && !f.addScope("gpu", std::numeric_limits<double>::infinity()));
    CHECK(r.record(f) && r.triggered() && !r.writeJsonl(stream));
    CHECK(!r.record(sample(2))); // start clock went backwards
    r.stop();
    CHECK(r.ready() && r.size() == 1);
    CHECK(exportTrace(r) == R"({"f":1,"t":0.25,"ms":11,"startup":false,"s":{"sim":3.5},"ctx":{"events":["rain","night"],"lod":0.75,"textures":2},"trigger":"manual"})" "\n");
    stream.setstate(std::ios::badbit);
    CHECK(!r.writeJsonl(stream));
    CHECK(r.start({1, 1, 0}));
    for (int i = 0; i < 5; ++i) CHECK(r.record(sample(i)));
    r.stop();
    CHECK(!r.triggered() && r.size() == 2 && r.ready());
    CHECK(exportTrace(r).find("trigger") == std::string::npos);
}

void boundedLabels() {
    Frame f;
    CHECK(!f.addEvent("") && !f.addEvent(std::string(64, 'a')));
    CHECK(f.region.assign(std::string(63, 'a')));
    CHECK(!f.addScope("bad\nname", 1));
    for (int i = 0; i < 32; ++i) {
        std::string id = "k." + std::to_string(i);
        CHECK(f.addScope(id, 1));
        CHECK(f.addEvent(id) == (i < 8));
    }
    CHECK(!f.addScope("overflow", 1) && f.addScope("k.1", 1));
    CHECK(f.addEvent("k.1"));
}

void resourceAssociations() {
    Recorder r;
    CHECK(r.start({2, 0, 0}));
    Frame f = sample(1);
    f.pacing = Pacing{2, 0};
    CHECK(!r.record(f)); // outside-body total is 1 ms
    f.pacing = Pacing{-1, 2};
    CHECK(!r.record(f));
    f.pacing = Pacing{0.25, 0.75};
    f.streaming = Streaming{1, 2, 3, 0};
    auto& memory = f.memory.emplace();
    memory.availableBytes = 0;
    memory.textureBytes = 4096;
    memory.unknownBuffers = 1;
    CHECK(!f.resources.add(ResourceKind::Load, 2, -1));
    CHECK(f.resources.add(ResourceKind::Load, 2, 4));
    CHECK(f.resources.add(ResourceKind::Load, 2, 3));
    CHECK(f.resources.add(ResourceKind::Prepare, 2, 5));
    CHECK(f.resources.add(ResourceKind::Prepare, 3, 1));
    CHECK(f.resources.add(ResourceKind::Prepare, 4, 2));
    CHECK(f.resources.add(ResourceKind::Wait, 9, 0.1));
    CHECK(f.resources.add(ResourceKind::Load, 8, 8));
    CHECK(!f.resources.add(ResourceKind::Load, 6, 1));
    CHECK(r.record(f));
    r.stop();
    const auto text = exportTrace(r);
    CHECK(text.find(R"("streaming":{"pendingTypes":1,"pendingVariants":2,"stalls":3,"gpuTextures":0})") != std::string::npos);
    CHECK(text.find(R"("memory":{"availableBytes":0,"textureBytes":4096,"unknownBuffers":1})") != std::string::npos);
    CHECK(text.find("memoryHistory") == std::string::npos);
    CHECK(text.find(R"("kind":"type_load","id":"type.2","count":2,"ms":7)") != std::string::npos);
    CHECK(text.find(R"("kind":"type_prepare","id":"type.2")") != std::string::npos);
    CHECK(text.find(R"("kind":"type_wait","id":"type.9")") != std::string::npos);
    CHECK(text.find(R"("kind":"type_load","id":"type.8")") != std::string::npos);
    CHECK(text.find("type.3") == std::string::npos && text.find("type.4") == std::string::npos);
}

void historyAcrossEviction() {
    Recorder r;
    CHECK(r.start({2, 0, 0}));
    auto splash = sample(0, 900);
    splash.startup = true;
    splash.memory.emplace().processBytes = 10000;
    CHECK(r.record(splash));
    for (uint64_t i = 1; i <= 241; ++i) {
        auto f = sample(i, i);
        if (i == 1 || i == 150 || i == 200)
            f.memory.emplace().processBytes = i == 1 ? 100 : i == 150 ? 400 : 200;
        CHECK(r.record(f));
        CHECK(!r.record(f)); // duplicates never advance history
    }
    splash = sample(242, 900);
    splash.startup = true;
    CHECK(r.record(splash));
    r.stop();
    CHECK(r.size() == 3);
    const auto text = exportTrace(r);
    CHECK(text.starts_with(R"({"f":240,)"));
    CHECK(text.find(R"("frameHistory":{"frames":241,"windowFrames":120,"firstP95Ms":114,"lastP95Ms":235)") != std::string::npos);
    CHECK(text.find(R"("firstFrame":1,"lastFrame":241)") != std::string::npos);
    CHECK(text.find(R"("samples":3,"firstBytes":100,"lastBytes":200,"peakBytes":400)") != std::string::npos);
    CHECK(text.find(R"("firstFrame":1,"lastFrame":200,"peakFrame":150)") != std::string::npos);
    CHECK(text.find("memoryHistory") == text.rfind("memoryHistory"));
    CHECK(text.find("memoryHistory") > text.find(R"({"f":241,)"));
    CHECK(text.find("memoryHistory") < text.find(R"({"f":242,)"));
    CHECK(r.start({0, 0, 0}));
    for (uint64_t i = 0; i < 239; ++i) CHECK(r.record(sample(i)));
    r.stop();
    CHECK(exportTrace(r).find("History") == std::string::npos);
}

void emit() {
    Recorder r;
    CHECK(r.start({2, 1, 30}));
    double start = 0;
    for (double ms : {10, 11, 45, 12}) {
        auto f = sample(r.size() + 1, ms);
        f.seconds = start;
        start += ms / 1000;
        f.region = "river";
        f.hasCamera = true;
        f.eye = {10, 2, 6};
        if (ms > 30) CHECK(f.addEvent("rain"));
        CHECK(f.addScope("sim", ms > 30 ? 37 : 3));
        CHECK(r.record(f));
    }
    CHECK(r.writeJsonl(std::cout));
}

void bench() {
    Recorder r;
    CHECK(r.start({900, 300, 0}));
    constexpr uint64_t count = 500000;
    const auto start = std::chrono::steady_clock::now();
    for (uint64_t n = 0; n < count; ++n) {
        auto f = sample(n);
        f.hasCamera = true;
        f.eye = {static_cast<double>(n), 2, 6};
        f.region = "river";
        CHECK(f.addEvent("rain") && f.addScope("sim", 3) && f.addScope("draw", 6));
        CHECK(r.record(f));
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    r.stop();
    CHECK(exportTrace(r).find(R"("f":499999,)") != std::string::npos);
    std::cout << "frames=" << count << " storageBytes=" << r.storageBytes()
              << " meanBuildAndRecordNs=" << std::chrono::duration<double, std::nano>(elapsed).count() / count << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--emit") emit();
    else if (argc == 2 && std::string_view(argv[1]) == "--bench") bench();
    else if (argc == 1) {
        thresholdAndWrap();
        manualCapture();
        boundedLabels();
        resourceAssociations();
        historyAcrossEviction();
        std::ostringstream stream;
        Recorder empty;
        CHECK(empty.start());
        empty.stop();
        CHECK(!empty.ready() && !empty.writeJsonl(stream));
    } else return 2;
    return 0;
}
