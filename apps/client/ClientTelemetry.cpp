#include "ClientTelemetry.h"

#include "engine/gfx/Gfx.h"
#include "engine/pack/http/HttpRequest.h"
#include "engine/platform/CrashCapture.h"
#include "engine/platform/DeviceVitals.h"
#include "engine/platform/Platform.h"
#include "engine/platform/PluginJson.h"
#include "engine/platform/Plugins.h"
#include "engine/services/Telemetry.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>

namespace aiverse::client {
namespace {
double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
const char* backendName(gfx::Backend b) {
    switch (b) {
        case gfx::Backend::Metal: return "metal";
        case gfx::Backend::Vulkan: return "vulkan";
#if defined(__EMSCRIPTEN__)
        case gfx::Backend::GLES3: return "webgl2";
#else
        case gfx::Backend::GLES3: return "gles3";
#endif
        case gfx::Backend::GL33: return "gl33";
        case gfx::Backend::Direct3D9: return "d3d9";
        case gfx::Backend::Direct3D11: return "d3d11";
        case gfx::Backend::WebGPU: return "webgpu";
        default: return "cpu";
    }
}
telemetry::Thermal toThermal(platform::ThermalState s) { return telemetry::Thermal(uint8_t(s)); }
std::string gameField(const char* key) { return plugins::json::parseOr(plugins::gameSection(key), plugins::json::Value()).str(); }
}  // namespace

ClientTelemetry::ClientTelemetry() = default;
ClientTelemetry::~ClientTelemetry() { flush(); }

void ClientTelemetry::prepare() {
    if (prepared_) return;
    prepared_ = true;
    hosted_ = platform::hostedView() != nullptr;
    if (hosted_) return;
    // one folder per game: desktop platforms share userDataDir() between games, and consent is per game
    std::string text, id;
    if (platform::readContentFile("game.json", text))
        for (char c : plugins::json::parseOr(plugins::json::stripComments(text))["id"].str())
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-') id += c;
    std::filesystem::path dir = std::filesystem::path(platform::userDataDir()) / "telemetry";
    if (!id.empty()) dir /= id.substr(0, 96);
    telemetry::setStorageDir(dir.string());
}

void ClientTelemetry::start(gfx::Device& dev) {
    started_ = true;
    const telemetry::Config cfg = telemetry::Config::fromGame();
    if (!cfg.enabled()) return;
    const platform::DeviceDescription desc = platform::deviceDescription();
    telemetry::DeviceInfo device;
    device.platform = platform::name();
    device.os = desc.os;
    device.model = desc.model;
    device.gpu = dev.info().name;
    device.backend = backendName(dev.info().backend);
    device.cpuCores = desc.cpuCores;
    device.ramMiB = desc.ramMiB;
    telemetry::BuildInfo build;
    build.game = gameField("id");
    build.version = gameField("version");
    if (const uint64_t packs = platform::contentPacksHash()) {
        char buf[17];
        std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(packs));
        build.build = buf;
    } else build.build = "loose";
    telemetry::Sender send = [](const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                                const std::string& body, std::function<void(int)> done) {
        pack::HttpCall call;
        call.method = "POST";
        call.url = url;
        call.headers = headers;
        call.body = body;
        call.timeoutMs = 15000;
        call.forbidRedirects = true;
        call.maxReplyBytes = 64 * 1024;
        return pack::httpRequest(call, [done](pack::HttpReply r) { done(r.status); });
    };
    session_ = std::make_unique<telemetry::Session>(cfg, build, device, std::move(send));
    std::fprintf(stderr, "[telemetry] endpoint configured; %s\n", telemetry::optedIn() ? "player opted in" : "waiting for the player's consent");
}

void ClientTelemetry::frame(gfx::Device& dev, double dtSec) {
    if (!prepared_) prepare();
    if (hosted_) return;
    if (!started_) start(dev);
    if (!session_) return;
    const bool active = session_->active();
    const std::string crashFile = (std::filesystem::path(telemetry::storageDir()) / telemetry::kCrashFileName).string();
    if (active && !platform::crashCaptureInstalled()) {
        // the previous run's crash first: installing truncates nothing, but a new crash would overwrite the file
        std::string text;
        telemetry::CrashRecord crash;
        if (platform::takePendingCrash(crashFile, text) && telemetry::parseCrashFile(text, crash)) session_->addCrash(crash);
        platform::installCrashCapture(crashFile, session_->id());
    } else if (!active && platform::crashCaptureInstalled()) {
        platform::disableCrashCapture();
    }
    const double now = nowSec();
    const double interval = lastFrame_ < 0 ? -1 : (now - lastFrame_) * 1000.0;   // wall time between presented frames
    lastFrame_ = now;
    if (!active) return;
    (void)dtSec;   // the simulation dt can be scaled or frozen; pacing is measured on the wall clock
    if (interval > 0) session_->frame(interval);
    session_->update(now, [] {
        telemetry::VitalsSample v;
        const platform::MemoryVitals m = platform::memoryVitals();
        v.rssMiB = m.rssMiB;
        v.availMiB = m.availMiB;
        v.thermal = toThermal(platform::thermalState());
        return v;
    });
}

void ClientTelemetry::flush() {
    lastFrame_ = -1;   // the gap until the next frame (background) is not a frame
    if (!session_ || !session_->active()) return;
    session_->flush(nowSec());
    platform::syncUserData();   // the web keeps the queue in IndexedDB
}

bool ClientTelemetry::thermalThrottled() {
    if (session_ && session_->active()) return session_->throttledNow();
    // without consent nothing is recorded, but the compute policy still gets the live platform thermal state
    const double now = nowSec();
    if (now - lastThermalPoll_ >= 2.0) {
        lastThermalPoll_ = now;
        thermalHot_ = platform::thermalState() >= platform::ThermalState::Serious;
    }
    return thermalHot_;
}

std::string ClientTelemetry::statusJson() const { return session_ ? session_->statusJson() : std::string("{}"); }

}  // namespace aiverse::client
