#include "Telemetry.h"

#include "engine/platform/PluginJson.h"
#include "engine/platform/Plugins.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>

#ifndef AIVERSE_ENGINE_VERSION
#define AIVERSE_ENGINE_VERSION "dev"
#endif

namespace aiverse::telemetry {
namespace fs = std::filesystem;

namespace {
struct State {
    std::string dir;
    bool loaded = false, optedIn = false, asked = false;
};
State& S() { static State s; return s; }

bool readFile(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}
bool writeFile(const fs::path& p, const std::string& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(data.data(), std::streamsize(data.size()));
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}
void loadConsent() {
    State& s = S();
    if (s.loaded) return;
    s.loaded = true;
    s.optedIn = s.asked = false;
    if (s.dir.empty()) return;
    std::string text;
    if (!readFile(fs::path(s.dir) / "consent.json", text)) return;
    json::Value v = json::parseOr(text, json::Value::object());
    s.asked = v["asked"].boolean(false);
    s.optedIn = s.asked && v["optIn"].boolean(false);
}
std::string randomId() {
    std::random_device rd;
    std::mt19937_64 gen((uint64_t(rd()) << 32) ^ rd());
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(gen()));
    return buf;
}
bool isLocalHost(const std::string& host) { return host == "localhost" || host == "127.0.0.1" || host == "[::1]"; }
}  // namespace

// --- config ----------------------------------------------------------------------------------------------------
bool Config::endpointAllowed(const std::string& url) {
    if (url.rfind("https://", 0) == 0) return url.size() > 8;
    if (url.rfind("http://", 0) != 0) return false;
    std::string host = url.substr(7);
    host = host.substr(0, host.find_first_of("/?#"));
    if (host.size() && host[0] != '[') host = host.substr(0, host.find(':'));
    else host = host.substr(0, host.find(']') + 1);
    return isLocalHost(host);
}

Config Config::parse(const std::string& sectionJson) {
    Config c;
    json::Value v = json::parseOr(sectionJson, json::Value::object());
    if (!v.isObject()) return c;
    c.endpoint = v["endpoint"].str();
    c.key = v["key"].str();
    c.intervalSec = std::clamp(v["intervalSec"].num(300), 30.0, 3600.0);
    if (!endpointAllowed(c.endpoint)) {
        if (!c.endpoint.empty()) std::fprintf(stderr, "[telemetry] endpoint refused (use https://, http:// only for localhost)\n");
        c.endpoint.clear();
    }
    return c;
}

Config Config::fromGame() {
    Config c = parse(plugins::gameSection("telemetry"));
    if (const char* e = std::getenv("AIVERSE_TELEMETRY_ENDPOINT"); e && *e) {
        if (endpointAllowed(e)) c.endpoint = e;
        else std::fprintf(stderr, "[telemetry] AIVERSE_TELEMETRY_ENDPOINT refused (use https://, http:// only for localhost)\n");
    }
    if (const char* e = std::getenv("AIVERSE_TELEMETRY_INTERVAL"); e && *e) c.intervalSec = std::clamp(std::atof(e), 1.0, 3600.0);
    return c;
}

// --- consent ---------------------------------------------------------------------------------------------------
void setStorageDir(const std::string& dir) {
    State& s = S();
    if (s.dir == dir) return;
    s.dir = dir;
    s.loaded = false;
}
const std::string& storageDir() { return S().dir; }
bool available() { return Config::fromGame().enabled(); }
bool optedIn() { loadConsent(); return S().optedIn; }
bool asked() { loadConsent(); return S().asked; }

void setOptIn(bool on) {
    loadConsent();
    State& s = S();
    s.optedIn = on;
    s.asked = true;
    if (s.dir.empty()) return;
    json::Value v = json::Value::object();
    v.set("schema", json::Value::number(int64_t(1))).set("asked", json::Value::boolean_(true)).set("optIn", json::Value::boolean_(on));
    writeFile(fs::path(s.dir) / "consent.json", json::dump(v));
    if (!on) {   // withdrawing consent removes everything collected and not yet sent
        std::error_code ec;
        fs::remove_all(fs::path(s.dir) / "queue", ec);
        fs::remove(fs::path(s.dir) / kCrashFileName, ec);
    }
}

void resetForTests() { S() = State{}; }

// --- session ---------------------------------------------------------------------------------------------------
Session::Session(Config cfg, BuildInfo build, DeviceInfo device, Sender send)
    : cfg_(std::move(cfg)), build_(std::move(build)), device_(std::move(device)), send_(std::move(send)), id_(randomId()) {
    if (build_.engine.empty()) build_.engine = AIVERSE_ENGINE_VERSION;
    // continue numbering after what an earlier run left in the queue, so names stay in send order
    for (const auto& f : queuedFiles()) fileSeq_ = std::max<uint32_t>(fileSeq_, uint32_t(std::strtoul(f.c_str(), nullptr, 10)));
}

Session::~Session() = default;

bool Session::active() const { return cfg_.enabled() && !storageDir().empty() && optedIn(); }

std::string Session::queueDir() const { return (fs::path(storageDir()) / "queue").string(); }

void Session::frame(double intervalMs) {
    if (!active()) return;
    cur_.frames.add(intervalMs);
    if (std::isfinite(intervalMs) && intervalMs > 0 && intervalMs < 1000) { winSumMs_ += intervalMs; ++winFrames_; }
}

void Session::sampleVitals(double nowSec, const VitalsSample& v) {
    const double dt = lastSample_ < 0 ? 0 : std::clamp(nowSec - lastSample_, 0.0, 5.0);
    lastSample_ = nowSec;
    if (v.rssMiB >= 0) {
        cur_.memoryKnown = true;
        cur_.rssMiB = v.rssMiB;
        cur_.peakRssMiB = std::max(cur_.peakRssMiB, v.rssMiB);
    }
    if (v.availMiB >= 0) cur_.availMiB = cur_.availMiB < 0 ? v.availMiB : std::min(cur_.availMiB, v.availMiB);
    lastThermal_ = v.thermal;
    if (v.thermal != Thermal::Unknown) {
        cur_.thermalKnown = true;
        cur_.thermalSec[size_t(v.thermal)] += dt;
    }
    // Throttled: the OS says serious / critical, or it says fair (warm) while frames are 30% slower than the session's
    // best 10-second window. Without a thermal signal (web, desktop Windows) nothing is called throttling.
    throttledNow_ = v.thermal >= Thermal::Serious || (v.thermal == Thermal::Fair && winSlow_);
    if (throttledNow_) cur_.throttleSec += dt;
}

void Session::closeInterval(double nowSec) {
    if (intervalStart_ < 0) return;
    cur_.durationSec = nowSec - intervalStart_;
    if (cur_.frames.count > 0 && cur_.durationSec >= 1.0)
        enqueue(json::dump(intervalJson(id_, ++seq_, build_, device_, cur_)), "interval");
    const double rss = cur_.rssMiB;
    const bool memKnown = cur_.memoryKnown;
    cur_ = IntervalStats{};
    cur_.rssMiB = cur_.peakRssMiB = memKnown ? rss : 0;   // the next interval starts from the current footprint
    cur_.memoryKnown = memKnown;
    intervalStart_ = nowSec;
}

void Session::update(double nowSec, const std::function<VitalsSample()>& sample) {
    if (!active()) { intervalStart_ = -1; return; }
    if (intervalStart_ < 0) { intervalStart_ = nowSec; winStart_ = nowSec; }
    if (lastSample_ < 0 || nowSec - lastSample_ >= 1.0) sampleVitals(nowSec, sample ? sample() : VitalsSample{});
    if (nowSec - winStart_ >= 10.0) {
        if (winFrames_ >= 30) {
            const double mean = winSumMs_ / double(winFrames_);
            bestWinMs_ = bestWinMs_ <= 0 ? mean : std::min(bestWinMs_, mean);
            winSlow_ = mean > bestWinMs_ * 1.3;
        }
        winStart_ = nowSec; winSumMs_ = 0; winFrames_ = 0;
    }
    if (nowSec - intervalStart_ >= cfg_.intervalSec) closeInterval(nowSec);
    pump(nowSec);
}

void Session::addCrash(const CrashRecord& crash) {
    if (!active()) return;
    enqueue(json::dump(crashJson(crash, build_, device_)), "crash");
}

void Session::flush(double nowSec) {
    if (!active()) return;
    closeInterval(nowSec);
    lastSend_ = -1e9;   // send now even if a failure set a back-off
    pump(nowSec);
}

void Session::enqueue(const std::string& body, const char* kind) {
    char name[64];
    std::snprintf(name, sizeof name, "%010u-%s.json", ++fileSeq_, kind);
    writeFile(fs::path(queueDir()) / name, body);
    auto files = queuedFiles();
    for (size_t i = 0; files.size() > cfg_.maxQueueFiles && i + cfg_.maxQueueFiles < files.size(); ++i) {   // offline too long
        if (inFlight_ && inFlight_->file == files[i]) continue;
        std::error_code ec;
        fs::remove(fs::path(queueDir()) / files[i], ec);
    }
}

std::vector<std::string> Session::queuedFiles() const {
    std::vector<std::string> out;
    if (storageDir().empty()) return out;
    std::error_code ec;
    for (fs::directory_iterator it(queueDir(), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = it->path().filename().string();
        if (it->is_regular_file(ec) && n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0) out.push_back(n);
    }
    std::sort(out.begin(), out.end());
    return out;
}

void Session::pump(double nowSec) {
    if (inFlight_) {
        const int status = inFlight_->status.load(std::memory_order_acquire);
        if (status < 0) return;   // still running
        lastStatus_ = status;
        const bool ok = status >= 200 && status < 300;
        const bool rejected = status >= 400 && status < 500 && status != 408 && status != 429;   // malformed: never retry
        std::error_code ec;
        if (ok || rejected) fs::remove(fs::path(queueDir()) / inFlight_->file, ec);
        if (ok) ++sent_;
        else ++failed_;
        if (ok || rejected) { backoffSec_ = 5; lastSend_ = -1e9; }   // the server answered: go on with the next report
        else { backoffSec_ = std::min(backoffSec_ * 2, 600.0); lastSend_ = nowSec; }   // offline / server error: back off
        if (rejected) std::fprintf(stderr, "[telemetry] server rejected a report (HTTP %d); dropped\n", status);
        inFlight_.reset();
    }
    if (!send_ || nowSec - lastSend_ < backoffSec_) return;
    const auto files = queuedFiles();
    if (files.empty()) return;
    std::string body;
    if (!readFile(fs::path(queueDir()) / files.front(), body)) return;
    auto job = std::make_shared<InFlight>();
    job->file = files.front();
    std::vector<std::pair<std::string, std::string>> headers = {{"Content-Type", "application/json"}};
    if (!cfg_.key.empty()) headers.emplace_back("X-Aiverse-Telemetry-Key", cfg_.key);
    lastSend_ = nowSec;
    inFlight_ = job;
    if (!send_(cfg_.endpoint, headers, body, [job](int status) { job->status.store(std::max(0, status), std::memory_order_release); })) {
        inFlight_.reset();   // no HTTP stack in this build: keep the files, try again much later
        backoffSec_ = 600;
    }
}

SessionStatus Session::status() const {
    SessionStatus s;
    s.active = active();
    s.session = id_;
    s.sentReports = sent_;
    s.failedSends = failed_;
    s.queued = uint32_t(queuedFiles().size());
    s.lastStatus = lastStatus_;
    s.current = cur_;
    return s;
}

std::string Session::intervalPreview() const {
    IntervalStats copy = cur_;
    copy.durationSec = intervalStart_ < 0 || lastSample_ < 0 ? 0 : lastSample_ - intervalStart_;
    return json::dump(intervalJson(id_, seq_ + 1, build_, device_, copy));
}

std::string Session::statusJson() const {
    const SessionStatus s = status();
    json::Value o = json::Value::object();
    o.set("available", json::Value::boolean_(cfg_.enabled())).set("optedIn", json::Value::boolean_(optedIn()))
     .set("asked", json::Value::boolean_(asked())).set("active", json::Value::boolean_(s.active))
     .set("session", json::Value::string(s.session)).set("sent", json::Value::number(int64_t(s.sentReports)))
     .set("failed", json::Value::number(int64_t(s.failedSends))).set("queued", json::Value::number(int64_t(s.queued)))
     .set("lastStatus", json::Value::number(int64_t(s.lastStatus))).set("thermal", json::Value::string(name(lastThermal_)))
     .set("throttled", json::Value::boolean_(throttledNow_)).set("intervalSec", num(cfg_.intervalSec, 0));
    json::Value f = json::Value::object();
    f.set("count", json::Value::number(int64_t(s.current.frames.count))).set("p50Ms", num(s.current.frames.percentile(0.5)))
     .set("p95Ms", num(s.current.frames.percentile(0.95)));
    o.set("frames", f).set("rssMiB", num(s.current.rssMiB, 1)).set("peakMiB", num(s.current.peakRssMiB, 1));
    return json::dump(o);
}

}  // namespace aiverse::telemetry
