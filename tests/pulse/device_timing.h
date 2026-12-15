// Real-device smoke, not a performance benchmark. No simulated clock or
// fabricated timing results. The first draw also validates a rendered pixel.
#pragma once

#include "apps/client/ClientPulse.h"
#include "engine/gfx/Gfx.h"
#include "engine/platform/PluginJson.h"
#include <algorithm>
#include <chrono>
#include <memory>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>

namespace aiverse::pulse_test {

inline int fail(const char* reason) {
    std::fprintf(stderr, "PULSE device timing failed at %s\n", reason);
    return 1;
}

// GPU-TWIN: exempt — bounded RHI timing and trace validation.
inline int run(gfx::Device& dev, const char* backend, const char* execution, int argc, char** argv) {
    using Clock = std::chrono::steady_clock;
    const bool isolated = dev.info().backend != gfx::Backend::Vulkan;
    if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--require-software"))
        return fail("options");
    std::printf("backend=%s execution=%s\n", backend, execution);
    if (argc == 2 && std::string_view(execution) != "software") return fail("expected software backend");

    // Enough work to avoid relying on zero-length fast clears on tiled GPUs.
    constexpr int size = 512, callbacks = 33;
    gfx::TextureDesc texture;
    texture.width = texture.height = size;
    texture.renderTarget = true;
    gfx::PassDesc pass;
    pass.colorTarget = dev.createTexture(texture);
    texture.format = gfx::PixelFormat::Depth;
    pass.depthTarget = dev.createTexture(texture);
    if (!pass.colorTarget.valid() || !pass.depthTarget.valid()) return fail("offscreen target");
    gfx::ShaderDesc desc;
    desc.glslVertex = R"(
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    gl_Position = vec4(p, 0.0, 1.0);
})";
    desc.glslFragment = R"(
precision highp float;
out vec4 color;
void main() {
    float a = gl_FragCoord.x * 0.03 + gl_FragCoord.y * 0.05;
    for (int i = 0; i < 32; ++i) a = sin(a * 2.0 + 1.0);
    color = vec4(0.0, 1.0, a * 0.5 + 0.5, 1.0);
})";
    gfx::PipelineDesc pipeline;
    pipeline.shader = dev.createShader(desc);
    pipeline.cull = gfx::CullMode::None;
    pipeline.depthTest = pipeline.depthWrite = false;
    if (!pipeline.shader.valid()) return fail("shader");
    const auto draw = dev.createPipeline(pipeline);
    if (!draw.valid()) return fail("pipeline");
    pass.requireLinkedPrograms = true;
    const auto rendered = std::make_shared<bool>(false);
    const std::string path = std::string("pulse-device-") + backend + "-" +
        std::to_string(Clock::now().time_since_epoch().count()) + ".jsonl";
    auto capture = client::ClientPulse::start(dev, path.c_str(), "0", true, isolated);
    if (!capture) return fail("capture");
    auto& router = dev.gpuTimingRouter();
    const auto peer = router.subscribe();
    if (!peer || router.subscribers() != 2) return fail("subscription");
    std::map<uint64_t, double> peerResults;
    std::map<uint64_t, uint64_t> serials;
    for (int i = 1; i <= callbacks; ++i) {
        dev.beginFrame(size, size);
        auto* frame = capture->begin(dev, Clock::now(), false);
        if (!frame || !frame->serial || frame->frame != uint64_t(i)) return fail("frame serial");
        const auto expected = isolated ? uint64_t(i) : dev.frameSerial();
        if (*frame->serial != expected || !serials.emplace(expected, frame->frame).second)
            return fail("serial domain");
        if (isolated && i == 1) {
            // With a second GL consumer present PULSE must not start a query.
            if (router.pendingRequests()) return fail("GL exclusivity");
            router.unsubscribe(peer);
        } else if (!isolated && !router.request(dev, peer, expected)) {
            return fail("second Vulkan subscriber");
        }

        pass.clearColor[0] = float(i & 1);
        dev.beginPass(pass);
        dev.setPipeline(draw);
        dev.draw(3);
        dev.endPass();
        if (i == 1 && !dev.captureTexture(pass.colorTarget, [rendered](int w, int h, auto pixels) {
                const size_t center = ((size / 2) * size + size / 2) * 4;
                *rendered = w == size && h == size && pixels.size() == size * size * 4 &&
                    pixels[center] == 0 && pixels[center + 1] == 255;
            })) return fail("texture readback");
        capture->finish(Clock::now());
        dev.endFrame();
        capture->afterFrame(Clock::now());
        if (!dev.gpuHealthy()) return fail("frame submission");
        if (!isolated) {
            for (const auto& result : router.take(peer)) {
                if (result.valid) peerResults.emplace(result.tag, result.milliseconds);
            }
        }
        // Give the driver a presentation-like cadence. No blocking query reads.
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (!capture->shutdown(dev)) return fail("trace export");
    if (!isolated) {
        for (const auto& result : router.take(peer)) {
            if (result.valid) peerResults.emplace(result.tag, result.milliseconds);
        }
        router.unsubscribe(peer);
    }
    if (router.subscribers() || router.pendingRequests() || router.droppedResults())
        return fail("router teardown");
    if (!dev.waitForResourceIdle()) return fail("resource retirement");
    dev.destroyPipeline(draw);
    dev.destroyShader(pipeline.shader);
    dev.destroyTexture(pass.depthTarget);
    dev.destroyTexture(pass.colorTarget);

    if (!*rendered) return fail("rendered pixel");
    std::ifstream input(path);
    std::string line;
    int frames = 0, gpuRows = 0, positive = 0;
    uint64_t pendingSerial = 0;
    double peak = 0;
    while (std::getline(input, line)) {
        plugins::json::Value row;
        if (!plugins::json::parse(line, row)) return fail("trace JSON");
        if (row.find("f")) {
            ++frames;
            pendingSerial = uint64_t(row["serial"].i64());
            if (row["f"].i64() != frames || serials[pendingSerial] != uint64_t(frames) ||
                ((row["ctx"]["serialDomain"].str() == "callback") != isolated)) return fail("trace serial");
        } else {
            const double ms = row["ms"].num(-1);
            if (!pendingSerial || uint64_t(row["gpu"].i64()) != pendingSerial ||
                (isolated && frames == 1) || !std::isfinite(ms) || ms < 0) return fail("GPU association");
            if (!isolated && (!peerResults.contains(pendingSerial) || peerResults.at(pendingSerial) != ms))
                return fail("subscriber timing parity");
            ++gpuRows;
            if (ms > 0) ++positive;
            peak = std::max(peak, ms);
            pendingSerial = 0;
        }
    }
    if (!input.eof()) return fail("trace read");
    input.close();
    if (!std::filesystem::remove(path)) return fail("trace cleanup");
    std::printf("intervals=%d gpuRows=%d positive=%d peakMs=%.6f\n", frames, gpuRows, positive, peak);
    if (gpuRows != positive) return fail("zero-duration GPU result exported");
    return frames == callbacks - 1 && positive >= 4 ? 0 : fail("positive timer coverage");
}

} // namespace aiverse::pulse_test
