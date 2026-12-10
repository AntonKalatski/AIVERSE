#pragma once
// DeviceLink: connect any wireless device to an AIVERSE project through one abstraction.
//
//   transport (HTTP/MQTT/serial, outside this library) -> envelope profile -> sightings
//   sighting advertisement -> frame profiles (vendor JSON) -> standard decoders (iBeacon, Eddystone, BTHome)
//   -> Reading {device identity, receiver, time, rssi, values}  -> project-owned registry and ZoneTracker
//
// Drivers are data: a ProfileSet holds envelope and frame profiles loaded from JSON. The library has no I/O,
// clock or global state; the caller supplies transport time and receiver, and owns persistence and authority.
#include "Frames.h"
#include "Profiles.h"
#include "Zones.h"

namespace aiverse::lib::devices {

struct Reading {
    std::string device;   // frame identity, else "mac:<address>"
    std::string address, receiver, format, profile;
    int rssi = 0;
    int64_t timeMs = 0;
    std::vector<Value> values;
};

class ProfileSet {
public:
    // Accepts one profile object or {"profiles": [...]}. Duplicate IDs are rejected.
    void load(const Json &doc) {
        if (doc.has("profiles")) {
            require(doc["profiles"].isArray(), "profiles must be a list");
            for (auto &p : doc["profiles"].items()) load(p);
            return;
        }
        const auto kind = doc.getStr("kind");
        if (kind == "frame") {
            auto p = FrameProfile::parse(doc);
            require(!has(p.id), "duplicate profile " + p.id);
            frames_.push_back(std::move(p));
        } else if (kind == "envelope") {
            auto p = EnvelopeProfile::parse(doc);
            require(!has(p.id), "duplicate profile " + p.id);
            envelopes_.push_back(std::move(p));
        } else {
            throw ProfileError("profile kind must be frame or envelope");
        }
    }
    bool has(const std::string &id) const {
        for (auto &f : frames_) if (f.id == id) return true;
        for (auto &e : envelopes_) if (e.id == id) return true;
        return false;
    }
    const EnvelopeProfile *envelope(const std::string &id) const {
        for (auto &e : envelopes_) if (e.id == id) return &e;
        return nullptr;
    }
    const std::vector<FrameProfile> &frames() const { return frames_; }
    const std::vector<EnvelopeProfile> &envelopes() const { return envelopes_; }

    // Vendor profiles first (more specific), then standard formats; an unrecognized advertisement still yields a
    // presence reading keyed by its address so unknown devices can be discovered and registered.
    Reading decode(const Sighting &s) const {
        Reading r{"", s.address, s.receiver, "", "", s.rssi, s.timeMs, {}};
        if (!s.identity.empty()) {
            // Ready readings from an app or service: no presence implied, the sender reports what it measured.
            r.device = s.identity;
            r.format = "values";
            r.values = s.values;
            return r;
        }
        const auto ads = parseAd(s.advertisement);
        std::optional<Frame> f;
        for (auto &p : frames_)
            if ((f = p.decode(ads))) { r.profile = p.id; break; }
        if (!f) f = decodeStandard(s.advertisement);
        if (f) {
            r.format = f->format;
            r.device = f->identity;
            r.values = f->values;
        } else {
            r.format = "unknown";
        }
        if (r.device.empty()) r.device = "mac:" + s.address;
        bool presence = false;
        for (auto &v : r.values) presence |= v.kind == Kind::Presence;
        if (!presence) r.values.insert(r.values.begin(), Value{Kind::Presence, 1});
        return r;
    }

    // One upload from a receiver: envelope -> sightings -> readings.
    std::vector<Reading> ingest(const std::string &envelopeId, const Json &body, const std::string &transportReceiver,
                                int64_t transportTimeMs, int *rejected = nullptr) const {
        const auto *e = envelope(envelopeId);
        require(e != nullptr, "unknown envelope profile " + envelopeId);
        std::vector<Reading> out;
        for (auto &s : e->read(body, transportReceiver, transportTimeMs, rejected)) out.push_back(decode(s));
        return out;
    }

private:
    std::vector<FrameProfile> frames_;
    std::vector<EnvelopeProfile> envelopes_;
};

} // namespace aiverse::lib::devices
