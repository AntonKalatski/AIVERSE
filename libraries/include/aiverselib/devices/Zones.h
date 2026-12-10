#pragma once
// DeviceLink · zones. Deterministic room-level presence from signal strength: each receiver (gateway, fixed
// beacon scanner) belongs to a zone; a device's zone is the receiver zone with the strongest smoothed signal,
// switched only after it leads by a hysteresis margin for a dwell time. Integer math only, so the same ordered
// input always produces the same transitions (replay-safe). Not a trilateration engine: accuracy is "which room".
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::lib::devices {

struct ZoneConfig {
    int minRssi = -95;        // weaker sightings are ignored
    int alphaPermille = 300;  // smoothing weight of a new sample
    int hysteresisDb = 6;     // a new zone must lead the current one by this much
    int64_t dwellMs = 3000;   // and keep leading for this long
    int64_t staleMs = 15000;  // a receiver that has not heard the device for this long no longer counts
};

struct ZoneChange {
    std::string device, from, to; // empty "to": lost
    int64_t timeMs = 0;
    friend bool operator==(const ZoneChange &, const ZoneChange &) = default;
};

// Persistable tracker state, so a stateless host (a plugin called once per upload) can restore the tracker,
// feed one batch and store it again with the same result as a long-running process.
struct ZoneReceiverState {
    std::string receiver;
    int64_t smoothed = 0, lastMs = 0;
    friend bool operator==(const ZoneReceiverState &, const ZoneReceiverState &) = default;
};
struct ZoneDeviceState {
    std::string device, zone, candidate;
    int64_t candidateSince = 0;
    std::vector<ZoneReceiverState> receivers;
    friend bool operator==(const ZoneDeviceState &, const ZoneDeviceState &) = default;
};

class ZoneTracker {
public:
    explicit ZoneTracker(ZoneConfig c = {}) : config_(c) {}
    void setReceiverZone(const std::string &receiver, const std::string &zone) { zones_[receiver] = zone; }
    const std::string &zoneOf(const std::string &device) const {
        static const std::string none;
        auto it = devices_.find(device);
        return it == devices_.end() ? none : it->second.zone;
    }

    // Feed sightings in time order per device. Returns a change when the device's zone switches.
    std::optional<ZoneChange> observe(const std::string &device, const std::string &receiver, int rssi, int64_t timeMs) {
        auto z = zones_.find(receiver);
        if (z == zones_.end() || rssi < config_.minRssi) return expire(device, timeMs);
        auto &d = devices_[device];
        auto &r = d.receivers[receiver];
        const int64_t sample = int64_t(rssi) * 1000;
        r.smoothed = r.seen ? r.smoothed + (sample - r.smoothed) * config_.alphaPermille / 1000 : sample;
        r.seen = true;
        r.lastMs = timeMs;
        return decide(device, d, timeMs);
    }
    // Advance time without a sighting (e.g. a periodic tick) so a silent device is reported lost.
    std::optional<ZoneChange> expire(const std::string &device, int64_t nowMs) {
        auto it = devices_.find(device);
        if (it == devices_.end()) return std::nullopt;
        return decide(device, it->second, nowMs);
    }

    std::vector<ZoneDeviceState> snapshot() const {
        std::vector<ZoneDeviceState> out;
        for (auto &[id, d] : devices_) {
            ZoneDeviceState s{id, d.zone, d.candidate, d.candidateSince, {}};
            for (auto &[rx, r] : d.receivers)
                if (r.seen) s.receivers.push_back({rx, r.smoothed, r.lastMs});
            out.push_back(std::move(s));
        }
        return out;
    }
    void restore(const std::vector<ZoneDeviceState> &states) {
        devices_.clear();
        for (auto &s : states) {
            auto &d = devices_[s.device];
            d.zone = s.zone;
            d.candidate = s.candidate;
            d.candidateSince = s.candidateSince;
            for (auto &r : s.receivers) d.receivers[r.receiver] = {r.smoothed, r.lastMs, true};
        }
    }

private:
    struct Receiver { int64_t smoothed = 0, lastMs = 0; bool seen = false; };
    struct Device {
        std::map<std::string, Receiver> receivers;
        std::string zone, candidate;
        int64_t candidateSince = 0;
    };
    std::optional<ZoneChange> decide(const std::string &device, Device &d, int64_t nowMs) {
        // Best smoothed signal per zone among fresh receivers; ties break by zone name for determinism.
        std::map<std::string, int64_t> best;
        for (auto &[id, r] : d.receivers) {
            if (nowMs - r.lastMs > config_.staleMs) continue;
            const auto &zone = zones_[id];
            auto b = best.find(zone);
            if (b == best.end() || r.smoothed > b->second) best[zone] = r.smoothed;
        }
        std::string top;
        int64_t topValue = 0;
        for (auto &[zone, v] : best)
            if (top.empty() || v > topValue) { top = zone; topValue = v; }
        if (top.empty()) {
            if (d.zone.empty()) return std::nullopt;
            ZoneChange c{device, d.zone, "", nowMs};
            d.zone.clear();
            d.candidate.clear();
            return c;
        }
        if (top == d.zone) { d.candidate.clear(); return std::nullopt; }
        const auto current = best.find(d.zone);
        const bool leads = d.zone.empty() || current == best.end() || topValue - current->second >= int64_t(config_.hysteresisDb) * 1000;
        if (!leads) { d.candidate.clear(); return std::nullopt; }
        if (d.candidate != top) { d.candidate = top; d.candidateSince = nowMs; }
        // The first zone of a device is taken at once; later switches wait for the dwell time.
        if (!d.zone.empty() && nowMs - d.candidateSince < config_.dwellMs) return std::nullopt;
        ZoneChange c{device, d.zone, top, nowMs};
        d.zone = top;
        d.candidate.clear();
        return c;
    }
    ZoneConfig config_;
    std::map<std::string, std::string> zones_;
    std::map<std::string, Device> devices_;
};

} // namespace aiverse::lib::devices
