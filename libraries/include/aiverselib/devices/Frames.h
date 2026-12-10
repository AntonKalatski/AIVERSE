#pragma once
// DeviceLink · frames. Vendor-neutral decoding of Bluetooth LE advertising data into normalized readings.
// Pure and allocation-light; no clock, no I/O, no global state. Standard formats are decoded here (iBeacon,
// Eddystone UID/TLM, BTHome v2 unencrypted, GATT Heart Rate Measurement); vendor formats are described by data
// (see Profiles.h) so a new device needs a profile file, not code.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::lib::devices {

using Bytes = std::vector<uint8_t>;

// What a reading means. Values use fixed units so drivers agree: battery percent or millivolts, temperature
// and humidity in hundredths, heart rate in beats per minute, button in press count or event code.
enum class Kind : uint8_t { Presence, Button, BatteryPercent, BatteryMillivolts, TemperatureCenti, HumidityCenti,
                            HeartRate, Motion, Fall, Counter };

inline const char *kindName(Kind k) {
    switch (k) {
    case Kind::Presence: return "presence";
    case Kind::Button: return "button";
    case Kind::BatteryPercent: return "batteryPercent";
    case Kind::BatteryMillivolts: return "batteryMillivolts";
    case Kind::TemperatureCenti: return "temperatureCenti";
    case Kind::HumidityCenti: return "humidityCenti";
    case Kind::HeartRate: return "heartRate";
    case Kind::Motion: return "motion";
    case Kind::Fall: return "fall";
    case Kind::Counter: return "counter";
    }
    return "unknown";
}
inline std::optional<Kind> kindFromName(std::string_view s) {
    for (uint8_t i = 0; i <= uint8_t(Kind::Counter); ++i)
        if (s == kindName(Kind(i))) return Kind(i);
    return std::nullopt;
}

struct Value {
    Kind kind{};
    int64_t value = 0;
    friend bool operator==(const Value &, const Value &) = default;
};

// One decoded advertisement: a stable identity when the frame carries one (iBeacon, Eddystone UID), the
// format that produced it, and values. An empty identity means "use the transport address".
struct Frame {
    std::string format, identity;
    std::vector<Value> values;
};

// AD structure: length, type, data. Malformed tails are ignored, never read past the buffer.
struct Ad {
    uint8_t type = 0;
    std::string_view data; // view into the caller's bytes as chars
};
inline std::vector<Ad> parseAd(const Bytes &adv) {
    std::vector<Ad> out;
    size_t i = 0;
    while (i < adv.size()) {
        const size_t len = adv[i];
        if (len == 0 || i + 1 + len > adv.size()) break;
        out.push_back({adv[i + 1], std::string_view(reinterpret_cast<const char *>(adv.data() + i + 2), len - 1)});
        i += 1 + len;
    }
    return out;
}
inline uint8_t at(std::string_view d, size_t i) { return static_cast<uint8_t>(d[i]); }
inline uint32_t le(std::string_view d, size_t i, size_t n) {
    uint32_t v = 0;
    for (size_t k = 0; k < n; ++k) v |= uint32_t(at(d, i + k)) << (8 * k);
    return v;
}
inline uint32_t be(std::string_view d, size_t i, size_t n) {
    uint32_t v = 0;
    for (size_t k = 0; k < n; ++k) v = (v << 8) | at(d, i + k);
    return v;
}
inline int64_t signExtend(uint32_t v, size_t bytes) {
    if (bytes >= 4) return int64_t(int32_t(v));
    const int64_t m = int64_t(1) << (8 * bytes), x = int64_t(v) & (m - 1);
    return x >= m / 2 ? x - m : x;
}
inline std::string hex(std::string_view d, size_t from, size_t n) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string s;
    for (size_t k = 0; k < n; ++k) {
        s += digits[at(d, from + k) >> 4];
        s += digits[at(d, from + k) & 15];
    }
    return s;
}
// Hex text (any case, optional separators ':' '-' ' ') to bytes; nullopt on odd length or bad digit.
inline std::optional<Bytes> fromHex(std::string_view s) {
    Bytes out;
    int hi = -1;
    for (char c : s) {
        if (c == ':' || c == '-' || c == ' ') continue;
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) return std::nullopt;
        if (hi < 0) hi = v;
        else { out.push_back(uint8_t(hi << 4 | v)); hi = -1; }
    }
    if (hi >= 0) return std::nullopt;
    return out;
}

// Manufacturer specific data (type 0xFF): company ID little-endian, then payload.
inline std::optional<std::string_view> manufacturer(const std::vector<Ad> &ads, uint16_t company) {
    for (auto &a : ads)
        if (a.type == 0xFF && a.data.size() >= 2 && le(a.data, 0, 2) == company) return a.data.substr(2);
    return std::nullopt;
}
// 16-bit service data (type 0x16): UUID little-endian, then payload.
inline std::optional<std::string_view> serviceData(const std::vector<Ad> &ads, uint16_t uuid) {
    for (auto &a : ads)
        if (a.type == 0x16 && a.data.size() >= 2 && le(a.data, 0, 2) == uuid) return a.data.substr(2);
    return std::nullopt;
}

// Apple iBeacon: company 0x004C, 0x02 0x15, UUID 16, major 2 BE, minor 2 BE, measured power 1.
inline std::optional<Frame> iBeacon(const std::vector<Ad> &ads) {
    auto m = manufacturer(ads, 0x004C);
    if (!m || m->size() < 23 || at(*m, 0) != 0x02 || at(*m, 1) != 0x15) return std::nullopt;
    Frame f{"ibeacon", "ibeacon:" + hex(*m, 2, 16) + ":" + std::to_string(be(*m, 18, 2)) + ":" + std::to_string(be(*m, 20, 2)), {}};
    f.values.push_back({Kind::Presence, 1});
    return f;
}

// Eddystone (service 0xFEAA): UID frame 0x00 gives identity namespace(10)+instance(6); TLM frame 0x20 version 0
// gives battery millivolts (BE16, 0 = unknown) and temperature 8.8 signed (0x8000 = unknown) and a packet counter.
inline std::optional<Frame> eddystone(const std::vector<Ad> &ads) {
    auto s = serviceData(ads, 0xFEAA);
    if (!s || s->empty()) return std::nullopt;
    const uint8_t type = at(*s, 0);
    if (type == 0x00 && s->size() >= 18) {
        Frame f{"eddystone-uid", "eddystone:" + hex(*s, 2, 10) + ":" + hex(*s, 12, 6), {}};
        f.values.push_back({Kind::Presence, 1});
        return f;
    }
    if (type == 0x20 && s->size() >= 14 && at(*s, 1) == 0x00) {
        Frame f{"eddystone-tlm", "", {}};
        if (const auto mv = be(*s, 2, 2)) f.values.push_back({Kind::BatteryMillivolts, int64_t(mv)});
        if (const auto t = be(*s, 4, 2); t != 0x8000) f.values.push_back({Kind::TemperatureCenti, signExtend(t, 2) * 100 / 256});
        f.values.push_back({Kind::Counter, int64_t(be(*s, 6, 4))});
        return f;
    }
    return std::nullopt;
}

// BTHome v2 (service 0xFCD2), unencrypted only. Object IDs with known sizes; parsing stops at an unknown ID,
// because BTHome objects carry no length. Values are converted to the units of Kind.
inline std::optional<Frame> btHome(const std::vector<Ad> &ads) {
    auto s = serviceData(ads, 0xFCD2);
    if (!s || s->empty()) return std::nullopt;
    const uint8_t info = at(*s, 0);
    if ((info & 1) || (info >> 5) != 2) return std::nullopt; // encrypted or not version 2
    Frame f{"bthome", "", {}};
    size_t i = 1;
    auto need = [&](size_t n) { return i + 1 + n <= s->size(); };
    while (i < s->size()) {
        const uint8_t id = at(*s, i);
        if (id == 0x00 && need(1)) { f.values.push_back({Kind::Counter, at(*s, i + 1)}); i += 2; }
        else if (id == 0x01 && need(1)) { f.values.push_back({Kind::BatteryPercent, at(*s, i + 1)}); i += 2; }
        else if (id == 0x02 && need(2)) { f.values.push_back({Kind::TemperatureCenti, signExtend(le(*s, i + 1, 2), 2)}); i += 3; }
        else if (id == 0x03 && need(2)) { f.values.push_back({Kind::HumidityCenti, int64_t(le(*s, i + 1, 2))}); i += 3; }
        else if (id == 0x0C && need(2)) { f.values.push_back({Kind::BatteryMillivolts, int64_t(le(*s, i + 1, 2))}); i += 3; }
        else if (id == 0x2E && need(1)) { f.values.push_back({Kind::HumidityCenti, int64_t(at(*s, i + 1)) * 100}); i += 2; }
        else if (id == 0x3A && need(1)) { if (at(*s, i + 1)) f.values.push_back({Kind::Button, at(*s, i + 1)}); i += 2; }
        else if (id == 0x45 && need(2)) { f.values.push_back({Kind::TemperatureCenti, signExtend(le(*s, i + 1, 2), 2) * 10}); i += 3; }
        else break;
    }
    return f;
}

// GATT Heart Rate Measurement characteristic (0x2A37) as delivered by a phone or hub bridge: flags bit 0 selects
// an 8- or 16-bit value.
inline std::optional<Value> heartRateMeasurement(const Bytes &v) {
    if (v.empty()) return std::nullopt;
    if (v[0] & 1) {
        if (v.size() < 3) return std::nullopt;
        return Value{Kind::HeartRate, int64_t(v[1] | v[2] << 8)};
    }
    if (v.size() < 2) return std::nullopt;
    return Value{Kind::HeartRate, v[1]};
}

// Built-in decoders in a fixed order; the first match wins.
inline std::optional<Frame> decodeStandard(const Bytes &adv) {
    const auto ads = parseAd(adv);
    if (auto f = iBeacon(ads)) return f;
    if (auto f = eddystone(ads)) return f;
    if (auto f = btHome(ads)) return f;
    return std::nullopt;
}

} // namespace aiverse::lib::devices
