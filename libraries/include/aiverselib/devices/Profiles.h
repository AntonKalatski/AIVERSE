#pragma once
// DeviceLink · profiles. Data-driven drivers so any vendor can be connected with a JSON file:
//  - a frame profile decodes a vendor advertisement (manufacturer or service data) by byte offsets;
//  - an envelope profile reads a gateway upload (HTTP body or MQTT message) into sightings.
// Profiles never execute code. Unknown keys are rejected so a typo does not silently drop a field.
#include "Frames.h"
#include "engine/data/Json.h"
#include <map>
#include <set>
#include <stdexcept>

namespace aiverse::lib::devices {

struct ProfileError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline void require(bool ok, const std::string &why) {
    if (!ok) throw ProfileError(why);
}
inline void onlyKeys(const Json &j, std::initializer_list<const char *> keys, const std::string &where) {
    require(j.isObject(), where + " must be an object");
    std::set<std::string> allowed(keys.begin(), keys.end());
    for (auto &[k, v] : j.members()) require(allowed.count(k) > 0, where + ": unknown key " + k);
}
inline int64_t boundedInt(const Json &j, const char *key, int64_t lo, int64_t hi, int64_t def, const std::string &where) {
    if (!j.has(key)) return def;
    require(j[key].isNumber(), where + ": " + key + " must be a number");
    const auto v = j.getInt(key, lo - 1);
    require(v >= lo && v <= hi, where + ": " + key + " out of range");
    return v;
}

// ---- Frame profiles -----------------------------------------------------------------------------------------

struct Field {
    Kind kind{};
    size_t offset = 0, size = 1;
    bool isSigned = false, bigEndian = false;
    uint32_t mask = 0xFFFFFFFFu;
    uint8_t shift = 0;
    int64_t scale = 1, divisor = 1, bias = 0; // value = (raw * scale) / divisor + bias
    bool skipZero = false; // e.g. a button field whose 0 means "no press"
};

struct FrameProfile {
    std::string id, vendor, model;
    bool manufacturerMatch = true; // false: 16-bit service data
    uint16_t key = 0;              // company ID or service UUID
    Bytes prefix;                  // bytes that must follow the key
    std::optional<std::pair<size_t, size_t>> identity; // offset, size (hex identity after the key)
    std::vector<Field> fields;
    size_t minLength = 0;

    static FrameProfile parse(const Json &j) {
        onlyKeys(j, {"id", "vendor", "model", "kind", "match", "identity", "fields", "notes"}, "frame profile");
        FrameProfile p;
        p.id = j.getStr("id");
        require(!p.id.empty() && p.id.size() <= 96, "frame profile: id required");
        const std::string where = "frame profile " + p.id;
        require(j.getStr("kind") == "frame", where + ": kind must be frame");
        p.vendor = j.getStr("vendor");
        p.model = j.getStr("model");
        const auto &m = j["match"];
        onlyKeys(m, {"manufacturer", "service", "prefix"}, where + " match");
        require(m.has("manufacturer") != m.has("service"), where + ": match one of manufacturer or service");
        p.manufacturerMatch = m.has("manufacturer");
        p.key = uint16_t(boundedInt(m, p.manufacturerMatch ? "manufacturer" : "service", 0, 0xFFFF, 0, where));
        if (m.has("prefix")) {
            auto b = fromHex(m.getStr("prefix"));
            require(b && b->size() <= 16, where + ": invalid prefix");
            p.prefix = *b;
        }
        p.minLength = p.prefix.size();
        if (j.has("identity")) {
            const auto &id = j["identity"];
            onlyKeys(id, {"offset", "size"}, where + " identity");
            const auto off = size_t(boundedInt(id, "offset", 0, 255, 0, where)), sz = size_t(boundedInt(id, "size", 1, 32, 6, where));
            p.identity = std::make_pair(off, sz);
            p.minLength = std::max(p.minLength, off + sz);
        }
        require(j["fields"].isArray() && j["fields"].size() <= 32, where + ": fields must be a list");
        for (auto &f : j["fields"].items()) {
            onlyKeys(f, {"kind", "offset", "size", "signed", "endian", "mask", "shift", "scale", "divisor", "bias", "skipZero"}, where + " field");
            Field x;
            auto kind = kindFromName(f.getStr("kind"));
            require(kind.has_value(), where + ": unknown field kind " + f.getStr("kind"));
            x.kind = *kind;
            x.offset = size_t(boundedInt(f, "offset", 0, 255, 0, where));
            x.size = size_t(boundedInt(f, "size", 1, 4, 1, where));
            x.isSigned = f.getBool("signed");
            const auto endian = f.getStr("endian", "le");
            require(endian == "le" || endian == "be", where + ": endian must be le or be");
            x.bigEndian = endian == "be";
            x.mask = uint32_t(boundedInt(f, "mask", 1, 0xFFFFFFFFll, 0xFFFFFFFFll, where));
            x.shift = uint8_t(boundedInt(f, "shift", 0, 31, 0, where));
            x.scale = boundedInt(f, "scale", -1000000, 1000000, 1, where);
            x.divisor = boundedInt(f, "divisor", 1, 1000000, 1, where);
            x.bias = boundedInt(f, "bias", -1000000, 1000000, 0, where);
            x.skipZero = f.getBool("skipZero");
            require(x.scale != 0, where + ": scale must not be 0");
            p.minLength = std::max(p.minLength, x.offset + x.size);
            p.fields.push_back(x);
        }
        return p;
    }

    std::optional<Frame> decode(const std::vector<Ad> &ads) const {
        auto d = manufacturerMatch ? manufacturer(ads, key) : serviceData(ads, key);
        if (!d || d->size() < minLength) return std::nullopt;
        for (size_t i = 0; i < prefix.size(); ++i)
            if (at(*d, i) != prefix[i]) return std::nullopt;
        Frame f{id, identity ? id + ":" + hex(*d, identity->first, identity->second) : std::string(), {}};
        for (auto &x : fields) {
            uint32_t raw = x.bigEndian ? be(*d, x.offset, x.size) : le(*d, x.offset, x.size);
            raw = (raw >> x.shift) & x.mask;
            int64_t v = raw;
            if (x.isSigned) {
                // Sign bit is the highest set bit of the mask (or of the size when unmasked).
                uint32_t width = 0;
                const uint32_t m = x.mask == 0xFFFFFFFFu ? (x.size >= 4 ? 0xFFFFFFFFu : (1u << (8 * x.size)) - 1) : x.mask;
                for (uint32_t t = m; t; t >>= 1) ++width;
                if (width < 32 && (raw >> (width - 1)) & 1) v = int64_t(raw) - (int64_t(1) << width);
                if (width == 32) v = int64_t(int32_t(raw));
            }
            if (x.skipZero && v == 0) continue;
            f.values.push_back({x.kind, v * x.scale / x.divisor + x.bias});
        }
        return f;
    }
};

// ---- Envelope profiles --------------------------------------------------------------------------------------

struct Sighting {
    std::string address;  // lowercase hex without separators
    std::string receiver; // gateway or scanner that heard it
    int rssi = 0;
    int64_t timeMs = 0;
    Bytes advertisement;
    std::string type; // vendor's own device type label, if the envelope has one
    // Ready readings (watch or phone app, cloud API): a stable identity and values instead of an advertisement.
    std::string identity;
    std::vector<Value> values;
};

inline const Json &path(const Json &j, const std::string &p) {
    if (p.empty()) return j;
    const Json *cur = &j;
    size_t start = 0;
    while (start <= p.size()) {
        const auto dot = p.find('.', start);
        cur = &(*cur)[p.substr(start, dot == std::string::npos ? std::string::npos : dot - start)];
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return *cur;
}
inline std::string normalizeAddress(const std::string &s) {
    std::string out;
    for (char c : s) {
        if (c == ':' || c == '-') continue;
        out += char(c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c);
    }
    return out;
}
// A receiver is a MAC (normalized like a device address) or an operator-chosen name (kept as is).
inline std::string normalizeReceiver(const std::string &s) {
    const auto a = normalizeAddress(s);
    if (a.size() != 12) return s;
    for (char c : a)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return s;
    return a;
}
// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
inline int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}
// "YYYY-MM-DDTHH:MM:SS[.fff]Z" to milliseconds; nullopt otherwise. Offsets other than Z are not accepted.
inline std::optional<int64_t> isoMs(const std::string &s) {
    if (s.size() < 20 || s.back() != 'Z' || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') || s[13] != ':' || s[16] != ':')
        return std::nullopt;
    auto num = [&](size_t i, size_t n) -> int64_t {
        int64_t v = 0;
        for (size_t k = i; k < i + n; ++k) {
            if (s[k] < '0' || s[k] > '9') return -1;
            v = v * 10 + (s[k] - '0');
        }
        return v;
    };
    const auto y = num(0, 4), mo = num(5, 2), d = num(8, 2), h = num(11, 2), mi = num(14, 2), se = num(17, 2);
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || se < 0 || se > 60) return std::nullopt;
    int64_t ms = 0;
    if (s.size() > 20) {
        if (s[19] != '.') return std::nullopt;
        const size_t digits = s.size() - 21;
        if (digits < 1 || digits > 9) return std::nullopt;
        const auto frac = num(20, digits);
        if (frac < 0) return std::nullopt;
        ms = frac;
        for (size_t k = digits; k < 3; ++k) ms *= 10;
        for (size_t k = 3; k < digits; ++k) ms /= 10;
    }
    return ((daysFromCivil(y, unsigned(mo), unsigned(d)) * 24 + h) * 60 + mi) * 60000 + se * 1000 + ms;
}

// A JSON number or a string of decimal digits (some gateways quote numbers).
inline std::optional<int64_t> number(const Json &j) {
    if (j.isNumber()) return j.integer(0);
    if (!j.isString()) return std::nullopt;
    const auto &t = j.str();
    if (t.empty() || t.size() > 18) return std::nullopt;
    size_t i = t[0] == '-' ? 1 : 0;
    if (i == t.size()) return std::nullopt;
    int64_t v = 0;
    for (; i < t.size(); ++i) {
        if (t[i] < '0' || t[i] > '9') return std::nullopt;
        v = v * 10 + (t[i] - '0');
    }
    return t[0] == '-' ? -v : v;
}

struct EnvelopeProfile {
    std::string id, vendor, model;
    std::string items, address, rssi, advertisement, time, timeUnit = "ms", receiver, batchReceiver, type;
    std::set<std::string> skipTypes;
    bool keyedByAddress = false; // items is an object whose keys are device addresses (Ruuvi style)
    std::string device;                                   // readings mode: path to the device's stable ID
    std::vector<std::pair<Kind, std::string>> valuePaths; // readings mode: kind -> path

    static EnvelopeProfile parse(const Json &j) {
        onlyKeys(j, {"id", "vendor", "model", "kind", "envelope", "notes"}, "envelope profile");
        EnvelopeProfile p;
        p.id = j.getStr("id");
        require(!p.id.empty() && p.id.size() <= 96, "envelope profile: id required");
        const std::string where = "envelope profile " + p.id;
        require(j.getStr("kind") == "envelope", where + ": kind must be envelope");
        p.vendor = j.getStr("vendor");
        p.model = j.getStr("model");
        const auto &e = j["envelope"];
        onlyKeys(e, {"items", "itemsKeyedByAddress", "address", "rssi", "advertisement", "time", "timeUnit", "receiver", "batchReceiver", "type", "skipTypes", "device", "values"}, where + " envelope");
        p.items = e.getStr("items");
        p.address = e.getStr("address");
        p.rssi = e.getStr("rssi");
        p.advertisement = e.getStr("advertisement");
        p.time = e.getStr("time");
        p.timeUnit = e.getStr("timeUnit", "ms");
        p.receiver = e.getStr("receiver");
        p.batchReceiver = e.getStr("batchReceiver");
        p.type = e.getStr("type");
        p.keyedByAddress = e.getBool("itemsKeyedByAddress");
        p.device = e.getStr("device");
        if (!p.device.empty() || e.has("values")) {
            // Readings mode: an app or service already decoded the device; no advertisement is involved.
            require(!p.device.empty() && e["values"].isObject() && e["values"].size() > 0 && e["values"].size() <= 16,
                    where + ": readings mode needs device and 1..16 values");
            require(p.advertisement.empty() && p.address.empty() && !p.keyedByAddress, where + ": readings mode takes no address or advertisement");
            for (auto &[k, v] : e["values"].members()) {
                const auto kind = kindFromName(k);
                require(kind.has_value() && v.isString() && !v.str().empty(), where + ": unknown value kind " + k);
                p.valuePaths.emplace_back(*kind, v.str());
            }
        } else {
            require((p.keyedByAddress || !p.address.empty()) && !p.rssi.empty() && !p.advertisement.empty(), where + ": address, rssi and advertisement paths are required");
        }
        require(p.timeUnit == "ms" || p.timeUnit == "s" || p.timeUnit == "iso", where + ": timeUnit must be ms, s or iso");
        for (auto &t : e["skipTypes"].items()) p.skipTypes.insert(t.str());
        return p;
    }

    // The receiver and time from the transport are used when the payload has none. Malformed entries are counted
    // and skipped, so one bad advertisement never drops the batch.
    std::vector<Sighting> read(const Json &body, const std::string &transportReceiver, int64_t transportTimeMs, int *rejected = nullptr) const {
        std::vector<Sighting> out;
        const Json &list = path(body, items);
        std::vector<std::pair<std::string, const Json *>> entries;
        if (keyedByAddress && list.isObject())
            for (auto &[k, x] : list.members()) entries.emplace_back(k, &x);
        else if (list.isArray())
            for (auto &x : list.items()) entries.emplace_back(std::string(), &x);
        else if (list.isObject())
            entries.emplace_back(std::string(), &list);
        int bad = 0;
        for (auto &[key, x] : entries) {
            Sighting s;
            s.type = type.empty() ? std::string() : path(*x, type).str();
            if (!s.type.empty() && skipTypes.count(s.type)) continue;
            if (!device.empty()) {
                const auto &idJson = path(*x, device);
                const auto idText = idJson.isString() ? idJson.str() : idJson.isNumber() ? std::to_string(idJson.integer(0)) : std::string();
                if (idText.empty() || idText.size() > 96) { ++bad; continue; }
                s.identity = id + ":" + idText;
                for (auto &[kind, p] : valuePaths)
                    if (const auto v = number(path(*x, p))) s.values.push_back({kind, *v});
                if (!rssi.empty())
                    if (const auto r = number(path(*x, rssi))) s.rssi = int(*r);
            } else {
                s.address = normalizeAddress(key.empty() ? path(*x, address).str() : key);
                const auto r = number(path(*x, rssi));
                auto adv = fromHex(path(*x, advertisement).str());
                if (s.address.size() != 12 || !r || !adv || adv->size() > 255) { ++bad; continue; }
                s.rssi = int(*r);
                if (s.rssi < -127 || s.rssi > 20) { ++bad; continue; }
                s.advertisement = std::move(*adv);
            }
            // Receiver: per entry, else for the whole upload, else from the transport (MQTT topic, HTTP route).
            if (!receiver.empty()) s.receiver = normalizeReceiver(path(*x, receiver).str());
            if (s.receiver.empty() && !batchReceiver.empty()) s.receiver = normalizeReceiver(path(body, batchReceiver).str());
            if (s.receiver.empty()) s.receiver = transportReceiver;
            s.timeMs = transportTimeMs;
            if (!time.empty()) {
                const auto &t = path(*x, time);
                if (timeUnit == "iso") {
                    if (auto ms = isoMs(t.str())) s.timeMs = *ms;
                } else if (const auto v = number(t)) {
                    s.timeMs = timeUnit == "s" ? *v * 1000 : *v;
                }
            }
            out.push_back(std::move(s));
        }
        if (rejected) *rejected = bad;
        return out;
    }
};

} // namespace aiverse::lib::devices
