// DeviceLink: standard frames, data-driven vendor profiles, gateway envelopes and deterministic zones.
#include <aiverselib/devices/DeviceLink.h>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <tuple>

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "DeviceLink check failed at line " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::abort(); } } while (false)
using namespace aiverse;
using namespace aiverse::lib::devices;

static Bytes hexBytes(const char *s) { auto b = fromHex(s); CHECK(b.has_value()); return *b; }
static int64_t valueOf(const std::vector<Value> &v, Kind k) {
    for (auto &x : v) if (x.kind == k) return x.value;
    std::cerr << "missing " << kindName(k) << '\n';
    std::abort();
}
static bool hasKind(const std::vector<Value> &v, Kind k) {
    for (auto &x : v) if (x.kind == k) return true;
    return false;
}
static Json readJson(const std::string &file) {
    std::ifstream in(file);
    CHECK(bool(in));
    std::stringstream ss;
    ss << in.rdbuf();
    return Json::parse(ss.str());
}
template <class F> static void throws(F f) {
    try { f(); } catch (const ProfileError &) { return; }
    std::abort();
}

int main(int argc, char **argv) {
    const std::string root = argc > 1 ? argv[1] : "libraries/devices/profiles";
    // Hex parsing and AD structures never read past the buffer.
    CHECK(!fromHex("abc") && !fromHex("zz") && fromHex("AA:bb-0c")->size() == 3);
    CHECK(parseAd(hexBytes("020106")).size() == 1);
    CHECK(parseAd(hexBytes("0201060aff")).size() == 1); // truncated second structure ignored
    CHECK(parseAd(hexBytes("00ff")).empty());

    // iBeacon: UUID, major 1, minor 258.
    const auto ib = decodeStandard(hexBytes("0201061aff4c000215f7826da64fa24e988024bc5b71e0893e00010102c5"));
    CHECK(ib && ib->format == "ibeacon" && ib->identity == "ibeacon:f7826da64fa24e988024bc5b71e0893e:1:258");
    CHECK(hasKind(ib->values, Kind::Presence));
    CHECK(!decodeStandard(hexBytes("0201061aff4c000215f7826da64fa24e988024bc5b71e0893e000101"))); // too short

    // Eddystone UID identity and TLM telemetry: 3000 mV, 25.5 C, 1000 packets.
    const auto uid = decodeStandard(hexBytes("0201060303aafe1516aafe00e800112233445566778899aabbccddeeff"));
    CHECK(uid && uid->identity == "eddystone:00112233445566778899:aabbccddeeff");
    const auto tlm = decodeStandard(hexBytes("0201060303aafe1116aafe20000bb81980000003e80000000a"));
    CHECK(tlm && tlm->format == "eddystone-tlm" && tlm->identity.empty());
    CHECK(valueOf(tlm->values, Kind::BatteryMillivolts) == 3000 && valueOf(tlm->values, Kind::TemperatureCenti) == 2550);
    CHECK(valueOf(tlm->values, Kind::Counter) == 1000);
    const auto minus = decodeStandard(hexBytes("0201060303aafe1116aafe20000bb8fe80000003e80000000a"));
    CHECK(minus && valueOf(minus->values, Kind::TemperatureCenti) == -150); // 0xFE80 = -1.5 C

    // BTHome v2 example: 25.00 C, 50.55 % humidity; encrypted frames are not decoded.
    const auto bt = decodeStandard(hexBytes("0201060a16d2fc4002c40903bf13"));
    CHECK(bt && bt->format == "bthome" && valueOf(bt->values, Kind::TemperatureCenti) == 2500 && valueOf(bt->values, Kind::HumidityCenti) == 5055);
    CHECK(!decodeStandard(hexBytes("0201060a16d2fc4102c40903bf13")));
    const auto press = decodeStandard(hexBytes("0201060816d2fc4001553a01"));
    CHECK(press && valueOf(press->values, Kind::BatteryPercent) == 85 && valueOf(press->values, Kind::Button) == 1);
    const auto unknownObject = decodeStandard(hexBytes("0201060916d2fc4001557f0102"));
    CHECK(unknownObject && unknownObject->values.size() == 1); // stops at an unknown object ID

    // Heart Rate Measurement: 8-bit and 16-bit.
    CHECK(heartRateMeasurement(hexBytes("0048"))->value == 72);
    CHECK(heartRateMeasurement(hexBytes("012c01"))->value == 300);
    CHECK(!heartRateMeasurement(hexBytes("01")));

    // Profiles from the shipped files.
    ProfileSet set;
    for (auto f : {"generic-json.json", "ruuvi-gateway-http.json", "ruuvi-rawv2.json", "minew-gateway-json.json", "app-readings.json"})
        set.load(readJson(root + "/" + f));
    CHECK(set.frames().size() == 1 && set.envelopes().size() == 4);
    throws([&] { set.load(readJson(root + "/ruuvi-rawv2.json")); }); // duplicate ID

    // Ruuvi RAWv2 sample from the Ruuvi Gateway documentation.
    const auto ruuviAdv = hexBytes("0201061BFF99040513C85714C7CC00240008041CAB76F41C3CC6A5B9E0AD06");
    Sighting s{"c6a5b9e0ad06", "gw1", -71, 1653633986000, ruuviAdv, "", "", {}};
    const auto r = set.decode(s);
    CHECK(r.profile == "ruuvi-rawv2" && r.device == "ruuvi-rawv2:c6a5b9e0ad06");
    CHECK(valueOf(r.values, Kind::TemperatureCenti) == 2532 && valueOf(r.values, Kind::HumidityCenti) == 5573);
    CHECK(valueOf(r.values, Kind::BatteryMillivolts) == 2971 && valueOf(r.values, Kind::Counter) == 244);
    CHECK(hasKind(r.values, Kind::Presence));

    // Ruuvi gateway envelope: tags keyed by MAC, quoted second timestamps, receiver from data.gw_mac.
    const auto ruuviBody = Json::parse(R"({"data":{"coordinates":"","timestamp":"1653633988","gw_mac":"C8:25:2D:8E:9C:2C",
      "tags":{"C6:A5:B9:E0:AD:06":{"rssi":-71,"timestamp":"1653633986","data":"0201061BFF99040513C85714C7CC00240008041CAB76F41C3CC6A5B9E0AD06"},
              "D1:00:00:00:00:01":{"rssi":-80,"timestamp":"1653633987","data":"0201060a16d2fc4002c40903bf13"},
              "BAD":{"rssi":-60,"timestamp":"1","data":"02"}}}})");
    int rejected = -1;
    const auto readings = set.ingest("ruuvi-gateway-http", ruuviBody, "http:route", 0, &rejected);
    CHECK(readings.size() == 2 && rejected == 1);
    CHECK(readings[0].receiver == "c8252d8e9c2c" && readings[0].timeMs == 1653633986000 && readings[0].rssi == -71);
    CHECK(readings[0].device == "ruuvi-rawv2:c6a5b9e0ad06");
    CHECK(readings[1].format == "bthome" && readings[1].device == "mac:d10000000001");

    // Generic bridge envelope and an unknown advertisement: still a presence reading keyed by address.
    const auto generic = Json::parse(R"([{"mac":"AA:BB:CC:DD:EE:FF","rssi":-55,"rawData":"0201060303e1ff","timestamp":1700000000123,"gateway":"g-ward-2"},
                                         {"mac":"AA:BB:CC:DD:EE:01","rssi":"-61","rawData":"0201061aff4c000215f7826da64fa24e988024bc5b71e0893e00010102c5"}])");
    const auto g = set.ingest("generic-json", generic, "fallback", 42, &rejected);
    CHECK(g.size() == 2 && rejected == 0);
    CHECK(g[0].format == "unknown" && g[0].device == "mac:aabbccddeeff" && g[0].receiver == "g-ward-2" && g[0].timeMs == 1700000000123);
    CHECK(g[1].receiver == "fallback" && g[1].timeMs == 42 && g[1].rssi == -61 && g[1].device.rfind("ibeacon:", 0) == 0);

    // Minew draft envelope: ISO time, gateway status entries skipped by type.
    const auto minew = Json::parse(R"([{"timestamp":"2026-12-05T10:00:01.250Z","type":"Gateway","mac":"AC233FC00001"},
      {"timestamp":"2026-12-05T10:00:01.5Z","type":"iBeacon","mac":"AC233F000002","rssi":-70,"rawData":"0201061aff4c000215f7826da64fa24e988024bc5b71e0893e00010102c5"}])");
    const auto m = set.ingest("minew-gateway-json", minew, "ac233fc00001", 0, &rejected);
    CHECK(m.size() == 1 && rejected == 0 && m[0].timeMs == isoMs("2026-12-05T10:00:01.500Z").value());
    CHECK(isoMs("1970-01-01T00:00:00Z") == 0 && isoMs("2026-12-05T10:00:01.5Z") == isoMs("2026-12-05T10:00:01.500Z"));
    CHECK(!isoMs("2026-12-05T10:00:01+03:00"));

    // Readings mode (watch or phone app): stable ID and measured values, no advertisement, no implied presence.
    const auto app = Json::parse(R"({"readings":[{"device":"watch-7","heartRate":"88","sos":1,"battery":64,"timestamp":1700000000500,"via":"iphone-3"},
      {"device":"watch-8","heartRate":71},{"heartRate":60},{"device":12345,"fall":1}]})");
    const auto a = set.ingest("app", app, "bridge", 9, &rejected);
    CHECK(a.size() == 3 && rejected == 1);
    CHECK(a[0].device == "app:watch-7" && a[0].format == "values" && a[0].receiver == "iphone-3" && a[0].timeMs == 1700000000500);
    CHECK(valueOf(a[0].values, Kind::HeartRate) == 88 && valueOf(a[0].values, Kind::Button) == 1 && valueOf(a[0].values, Kind::BatteryPercent) == 64);
    CHECK(!hasKind(a[0].values, Kind::Presence));
    CHECK(a[1].receiver == "bridge" && a[1].timeMs == 9 && a[1].values.size() == 1);
    CHECK(a[2].device == "app:12345" && valueOf(a[2].values, Kind::Fall) == 1);
    throws([] { EnvelopeProfile::parse(Json::parse(R"({"id":"e","kind":"envelope","envelope":{"device":"d","values":{"pulse":"p"}}})")); });
    throws([] { EnvelopeProfile::parse(Json::parse(R"({"id":"e","kind":"envelope","envelope":{"device":"d","values":{"heartRate":"hr"},"advertisement":"raw"}})")); });

    // Profile validation: unknown keys, bad kinds and ranges are refused.
    throws([] { FrameProfile::parse(Json::parse(R"({"id":"x","kind":"frame","match":{"manufacturer":1},"fields":[{"kind":"pulse","offset":0}]})")); });
    throws([] { FrameProfile::parse(Json::parse(R"({"id":"x","kind":"frame","match":{"manufacturer":1,"service":2},"fields":[]})")); });
    throws([] { FrameProfile::parse(Json::parse(R"({"id":"x","kind":"frame","match":{"manufacturer":1},"fields":[{"kind":"button","offset":0,"size":5}]})")); });
    throws([] { EnvelopeProfile::parse(Json::parse(R"({"id":"e","kind":"envelope","envelope":{"address":"mac","rssi":"rssi","advertisment":"raw"}})")); });
    throws([] { EnvelopeProfile::parse(Json::parse(R"({"id":"e","kind":"envelope","envelope":{"address":"mac","rssi":"rssi","advertisement":"raw","timeUnit":"h"}})")); });

    // A vendor button tag described only by data: manufacturer 0xFFFF test ID, prefix a1 08, SOS bit 0 of byte 2,
    // battery percent byte 3, identity bytes 4..9.
    ProfileSet custom;
    custom.load(Json::parse(R"({"profiles":[{"id":"demo-sos-tag","kind":"frame","vendor":"Example","match":{"manufacturer":65535,"prefix":"a108"},
      "identity":{"offset":4,"size":6},"fields":[{"kind":"button","offset":2,"mask":1,"skipZero":true},{"kind":"batteryPercent","offset":3}]}]})"));
    auto tag = custom.decode({"112233445566", "gw", -60, 5, hexBytes("0201060dffffffa1080164112233445566"), "", "", {}});
    CHECK(tag.profile == "demo-sos-tag" && tag.device == "demo-sos-tag:112233445566");
    CHECK(valueOf(tag.values, Kind::Button) == 1 && valueOf(tag.values, Kind::BatteryPercent) == 100);
    tag = custom.decode({"112233445566", "gw", -60, 5, hexBytes("0201060dffffffa1080064112233445566"), "", "", {}});
    CHECK(!hasKind(tag.values, Kind::Button));

    // Zones: first zone at once, hysteresis and dwell for a switch, lost after stale, replay identical.
    auto run = [] {
        ZoneTracker z({-95, 500, 6, 3000, 15000});
        z.setReceiverZone("gw-a", "R204");
        z.setReceiverZone("gw-b", "C1");
        std::vector<ZoneChange> out;
        auto feed = [&](const char *rx, int rssi, int64_t t) { if (auto c = z.observe("tag1", rx, rssi, t)) out.push_back(*c); };
        feed("gw-a", -60, 0);         // first zone at once
        feed("gw-b", -63, 500);       // weaker: stay
        feed("gw-b", -50, 1000);      // smoothed -56.5 leads by 3.5 dB < 6: stay
        feed("gw-a", -60, 2000);
        feed("gw-b", -50, 3500);      // smoothed -53.25 leads by 6.75 dB: dwell starts
        feed("gw-b", -50, 5000);      // 1.5 s: wait
        feed("gw-b", -50, 6600);      // 3.1 s: switch
        feed("gw-x", -40, 7000);      // unknown receiver ignored
        feed("gw-b", -99, 7500);      // below minRssi ignored
        if (auto c = z.expire("tag1", 22000)) out.push_back(*c);
        CHECK(z.zoneOf("tag1").empty());
        return out;
    };
    const auto changes = run();
    CHECK(changes.size() == 3);
    CHECK((changes[0] == ZoneChange{"tag1", "", "R204", 0}));
    CHECK((changes[1] == ZoneChange{"tag1", "R204", "C1", 6600}));
    CHECK((changes[2] == ZoneChange{"tag1", "C1", "", 22000}));
    CHECK(run() == changes);
    // Snapshot and restore between batches give the same transitions as one long-running tracker.
    {
        ZoneConfig cfg{-95, 500, 6, 3000, 15000};
        std::vector<ZoneChange> out;
        std::vector<ZoneDeviceState> saved;
        const std::vector<std::tuple<const char *, int, int64_t>> feed{{"gw-a", -60, 0}, {"gw-b", -63, 500}, {"gw-b", -50, 1000},
            {"gw-a", -60, 2000}, {"gw-b", -50, 3500}, {"gw-b", -50, 5000}, {"gw-b", -50, 6600}};
        for (auto &[rx, rssi, t] : feed) {
            ZoneTracker z(cfg);
            z.setReceiverZone("gw-a", "R204");
            z.setReceiverZone("gw-b", "C1");
            z.restore(saved);
            if (auto c = z.observe("tag1", rx, rssi, t)) out.push_back(*c);
            saved = z.snapshot();
        }
        CHECK(out.size() == 2 && out[0] == changes[0] && out[1] == changes[1]);
    }

    std::cout << "DeviceLink: standard frames, profiles, envelopes and zones passed\n";
    return 0;
}
