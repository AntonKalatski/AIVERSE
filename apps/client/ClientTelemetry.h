// Device telemetry in the game client (docs/device-telemetry.md): owns the telemetry::Session of this run, feeds it
// frame intervals and the platform vitals, installs crash capture while the player has opted in, sends the crash the
// previous run left, and flushes when the app loses focus or quits. Nothing runs while the game has no "telemetry"
// endpoint, the player has not opted in, or the client is hosted inside Studio (editor play is not player data).
#pragma once
#include <memory>
#include <string>

namespace aiverse::gfx { class Device; }
namespace aiverse::telemetry { class Session; }

namespace aiverse::client {

class ClientTelemetry {
public:
    ClientTelemetry();
    ~ClientTelemetry();
    // Sets the consent storage folder (userDataDir()/telemetry) so UI Lua `telemetry.*` works from the first screen.
    void prepare();
    void frame(gfx::Device& dev, double dtSec);   // once per presented frame
    void flush();                                 // focus lost / going to background / quit
    // Platform thermal state is serious or worse, or warm while frames slowed down: the compute policy weighs GPU up.
    // Without consent only the live platform state is read (polled every 2 s), nothing is recorded.
    bool thermalThrottled();
    std::string statusJson() const;               // "{}" until a session exists

private:
    void start(gfx::Device& dev);
    std::unique_ptr<telemetry::Session> session_;
    bool prepared_ = false, started_ = false, hosted_ = false;
    double lastThermalPoll_ = -1e9, lastFrame_ = -1;
    bool thermalHot_ = false;
};

}  // namespace aiverse::client
