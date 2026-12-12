// Device telemetry (docs/device-telemetry.md): frame pacing p50/p95, memory, crashes with stacks, heat and throttling
// from players' real devices, sent to a collection server the game names in game.json. Opt-in only: nothing is
// collected, stored or sent until the player agrees (setOptIn(true)), and withdrawing deletes what is queued.
//
//   game.json  "telemetry": { "endpoint": "https://telemetry.example.com/v1/report",   // reference server:
//                             "key": "public-ingest-key",                              //   tools/telemetry/telemetry_server.py
//                             "intervalSec": 300 }
//   UI Lua     telemetry.available()  telemetry.optedIn()  telemetry.asked()  telemetry.optIn(true|false)
//
// No personal data: a random id per launch (never stored), coarse device class (platform, OS version, model, GPU,
// cores, RAM), game id/version/build, and the measurements. Every string passes scrubPaths (no file system paths;
// stacks carry module file names and offsets). Like analytics, telemetry is client-side only: never call it from
// simulation code (replays would report again).
//
// The client host (apps/client/ClientTelemetry.h) owns one Session: it feeds frame intervals, samples
// engine/platform/DeviceVitals once a second, hands over the crash engine/platform/CrashCapture saved on the previous
// run, and gives the Session the platform HTTP stack (pack::httpRequest) as its Sender.
#pragma once
#include "TelemetryReport.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::telemetry {

// File CrashCapture writes into the storage folder (engine/platform/CrashCapture.h); deleted on opt-out.
inline constexpr const char* kCrashFileName = "crash-pending.txt";

struct Config {
    std::string endpoint;      // POST URL; empty = telemetry disabled for this game
    std::string key;           // public ingest key sent as X-Aiverse-Telemetry-Key (identifies the game, not a secret)
    double intervalSec = 300;  // one interval report per this many seconds of play (30 .. 3600)
    size_t maxQueueFiles = 32; // reports kept on the device while offline; the oldest are dropped first
    bool enabled() const { return !endpoint.empty(); }
    // game.json "telemetry" (plugins::gameSection); $AIVERSE_TELEMETRY_ENDPOINT / $AIVERSE_TELEMETRY_INTERVAL override
    // (local testing). Endpoints must be https://, plain http:// only for localhost / 127.0.0.1.
    static Config fromGame();
    static Config parse(const std::string& sectionJson);
    static bool endpointAllowed(const std::string& url);
};

// --- player consent (opt-in) ----------------------------------------------------------------------------------
// Stored as <storage>/consent.json; the host sets the storage folder (platform::userDataDir() + "/telemetry") first.
void setStorageDir(const std::string& dir);
const std::string& storageDir();
bool available();              // the game has an endpoint (Config::fromGame().enabled())
bool optedIn();                // false until the player agrees
bool asked();                  // the player answered once (either way): the game need not ask again
void setOptIn(bool on);        // persists; false also deletes queued reports and a pending crash file
void resetForTests();          // forget cached state (tests, a launcher switching games)

// One HTTP POST. done(status) is called exactly once, from any thread (0 = no response).
using Sender = std::function<bool(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                                  const std::string& body, std::function<void(int status)> done)>;

// Vitals the host samples from the platform (engine/platform/DeviceVitals.h).
struct VitalsSample {
    double rssMiB = -1;          // resident memory of the process, < 0 unknown
    double availMiB = -1;        // memory the OS reports available, < 0 unknown
    Thermal thermal = Thermal::Unknown;
};

struct SessionStatus {
    bool active = false;         // consent given and endpoint configured
    std::string session;
    uint32_t sentReports = 0, failedSends = 0, queued = 0;
    int lastStatus = 0;
    IntervalStats current;       // the interval being recorded
};

// One play session. Main thread only (the Sender's completion may come from another thread; it is picked up on the
// next update()). Recording a frame does not allocate.
class Session {
public:
    Session(Config cfg, BuildInfo build, DeviceInfo device, Sender send);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    const std::string& id() const { return id_; }
    bool active() const;                                   // optedIn() && endpoint configured

    void frame(double intervalMs);                         // one presented frame
    // nowSec: monotonic seconds. Samples vitals through `sample` once a second, closes an interval every intervalSec,
    // drives the upload queue. Cheap when nothing is due.
    void update(double nowSec, const std::function<VitalsSample()>& sample);
    void addCrash(const CrashRecord& crash);               // crash of the previous run: queued as its own report
    // Closes the current interval now (app goes to background / quits) and tries to send what is queued.
    void flush(double nowSec);
    // Thermal state of the last sample: hosts pass it to the compute policy (engine/compute/ComputeRuntime.h).
    Thermal thermal() const { return lastThermal_; }
    bool throttledNow() const { return throttledNow_; }

    SessionStatus status() const;
    std::string statusJson() const;
    // The pending interval as report JSON (no queueing); tests and the Studio preview use it.
    std::string intervalPreview() const;

    // Reports waiting in <storage>/queue (oldest first): file names only.
    std::vector<std::string> queuedFiles() const;

private:
    void sampleVitals(double nowSec, const VitalsSample& v);
    void closeInterval(double nowSec);
    void enqueue(const std::string& body, const char* kind);
    void pump(double nowSec);
    std::string queueDir() const;

    Config cfg_;
    BuildInfo build_;
    DeviceInfo device_;
    Sender send_;
    std::string id_;
    uint32_t seq_ = 0, fileSeq_ = 0;
    IntervalStats cur_;
    double intervalStart_ = -1, lastSample_ = -1, lastSend_ = -1e9, backoffSec_ = 5;
    Thermal lastThermal_ = Thermal::Unknown;
    bool throttledNow_ = false;
    // throttling heuristic: mean frame time per 10 s window vs the best window of the session
    double winStart_ = -1, winSumMs_ = 0, bestWinMs_ = 0;
    uint32_t winFrames_ = 0;
    bool winSlow_ = false;
    struct InFlight { std::atomic<int> status{-1}; std::string file; };
    std::shared_ptr<InFlight> inFlight_;
    uint32_t sent_ = 0, failed_ = 0;
    int lastStatus_ = 0;
};

}  // namespace aiverse::telemetry
