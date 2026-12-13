// Walk stats overlay numbers (apps/renderbench/WalkStats.h, issue #484): pacing percentiles, CPU sections that
// appear late, the rolling window and the explicit "not available" line for GPU passes.
#include "apps/renderbench/WalkStats.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
    aiverse::bench::WalkStats s;
    s.window = 10;
    for(int i = 0; i < 20; ++i) s.frame(i < 15 ? 10.0 : 40.0, {{"render", 4.0}, {"gi.update", 1.0}, {"render/sub", 2.0}});
    s.frame(10.0, {{"render", 4.0}, {"stream.upload", 8.0}});   // a section that starts late
    assert(s.intervals.size() == 10);
    assert(s.sections.at("render").size() == 10 && s.sections.count("render/sub") == 0);
    assert(s.sections.at("stream.upload").size() == 10);         // padded with zeros for earlier frames
    assert(s.sections.at("gi.update").back() == 0.f);           // absent this frame
    const auto lines = s.lines(false);
    assert(lines[0].find("frame p50 40.0 ms") == 0);             // 5 of the last 10 at 40 ms -> median 40
    assert(lines[2].find("render") != std::string::npos);        // largest mean first
    bool unavailable = false;
    for(const auto& l : lines) unavailable |= l.find("GPU per pass: not available") == 0;
    assert(unavailable);
    s.gpuFrame({{"scene", 3.f}, {"post", 1.f}});
    const auto gpu = s.lines(true);
    bool scene = false;
    for(const auto& l : gpu) scene |= l.find("  scene") == 0;
    assert(scene);
    std::puts("walk stats passed");
    return 0;
}
