// Studio side of device telemetry (docs/device-telemetry.md): reads the project's collection server
// (tools/telemetry/telemetry_server.py or a compatible service) for the Device Telemetry window and the MCP operation
// studio_device_telemetry. Requests run in the background; `status` returns the last snapshot at once.
//
//   action status   -> {configured, server, fetching, error, fetchedAt, summary, crash}
//   action refresh  -> starts GET /v1/summary (optional version / platform / days filters), returns status
//   action crash    -> starts GET /v1/crash/<signature>, returns status
//   action connect  -> server URL and read token for this Studio session only (never written to the project)
//
// Server: connect > $AIVERSE_TELEMETRY_SERVER > game.json telemetry.dashboard > telemetry.endpoint without /v1/report.
// Read token: connect > $AIVERSE_TELEMETRY_READ_TOKEN. Neither is stored in project files.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "engine/data/Json.h"
#include "engine/pack/http/HttpRequest.h"

namespace aiverse::studio {

class StudioTelemetry {
public:
    using Fetch = std::function<bool(const pack::HttpCall&, std::function<void(pack::HttpReply)>)>;
    explicit StudioTelemetry(Fetch fetch = {});
    // params: {action, version?, platform?, days?, signature?, server?, token?}. gameJsonText: the project's game.json.
    Json handle(const Json& params, const std::string& gameJsonText);
    // Server base URL the project resolves to ("" when none); exposed for tests.
    std::string serverFor(const std::string& gameJsonText) const;

private:
    struct State {
        std::mutex m;
        bool fetching = false;
        std::string error, summary, crash;   // raw JSON bodies of the last successful replies
        int64_t fetchedAt = 0;
        uint64_t generation = 0;
    };
    Json status(const std::string& server) const;
    void start(const std::string& url, bool crash);
    Fetch fetch_;
    std::shared_ptr<State> state_ = std::make_shared<State>();
    std::string server_, token_;   // from connect (memory only)
};

// Allowed server URL: https://, or http:// on localhost / 127.0.0.1 (same rule as the game's endpoint).
bool telemetryServerAllowed(const std::string& url);

}  // namespace aiverse::studio
