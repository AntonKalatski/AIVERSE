// Studio Device Telemetry reader (apps/studio-native/StudioTelemetry.h) without a window: server resolution from
// game.json / connect, URL rules, query building, background fetch states, error texts, crash lookup validation.
#include "apps/studio-native/StudioTelemetry.h"
#include "tests/AlwaysCheck.h"

#include <iostream>
#include <vector>

using namespace aiverse;

int main() {
    try {
        std::vector<pack::HttpCall> calls;
        std::vector<std::function<void(pack::HttpReply)>> pending;
        studio::StudioTelemetry t([&](const pack::HttpCall& c, std::function<void(pack::HttpReply)> done) {
            calls.push_back(c);
            pending.push_back(std::move(done));
            return true;
        });
        const std::string game = R"({"id":"org.test.game","telemetry":{"endpoint":"http://127.0.0.1:8791/v1/report","key":"k"}})";
        AIVERSE_TEST_CHECK(t.serverFor(game) == "http://127.0.0.1:8791");
        AIVERSE_TEST_CHECK(t.serverFor(R"({"telemetry":{"endpoint":"https://t.example.com/v1/report","dashboard":"https://dash.example.com/"}})") == "https://dash.example.com");
        AIVERSE_TEST_CHECK(t.serverFor(R"({"telemetry":{"endpoint":"http://t.example.com/v1/report"}})").empty());   // plain http off localhost
        AIVERSE_TEST_CHECK(t.serverFor("{}").empty());
        AIVERSE_TEST_CHECK(t.serverFor("not json").empty());

        Json st = t.handle(Json::parse(R"({"action":"status"})"), "{}");
        AIVERSE_TEST_CHECK(!st.getBool("configured") && st.has("hint"));
        bool threw = false;
        try { t.handle(Json::parse(R"({"action":"refresh"})"), "{}"); } catch (const std::exception&) { threw = true; }
        AIVERSE_TEST_CHECK(threw);

        st = t.handle(Json::parse(R"({"action":"refresh","version":"1.2","days":7})"), game);
        AIVERSE_TEST_CHECK(st.getBool("configured") && st.getBool("fetching"));
        AIVERSE_TEST_CHECK(calls.size() == 1 && calls[0].url == "http://127.0.0.1:8791/v1/summary?version=1.2&days=7&game=org.test.game");
        AIVERSE_TEST_CHECK(calls[0].method == "GET" && calls[0].forbidRedirects);
        pack::HttpReply ok;
        ok.status = 200;
        ok.body = R"({"schema":1,"totals":{"sessions":3},"devices":[{"model":"SM-A055F","p95Ms":48.5}],"crashGroups":[]})";
        pending[0](ok);
        st = t.handle(Json::parse(R"({"action":"status"})"), game);
        AIVERSE_TEST_CHECK(!st.getBool("fetching") && st.getStr("error").empty());
        AIVERSE_TEST_CHECK(st["summary"]["devices"].items().size() == 1 && st["summary"]["devices"].items()[0].getStr("model") == "SM-A055F");
        AIVERSE_TEST_CHECK(st["fetchedAt"].toDouble() > 0);

        threw = false;
        try { t.handle(Json::parse(R"({"action":"refresh","version":"1.0&x=y"})"), game); } catch (const std::exception&) { threw = true; }
        AIVERSE_TEST_CHECK(threw);   // query injection refused
        threw = false;
        try { t.handle(Json::parse(R"({"action":"crash","signature":"../../etc"})"), game); } catch (const std::exception&) { threw = true; }
        AIVERSE_TEST_CHECK(threw);

        t.handle(Json::parse(R"({"action":"crash","signature":"380c46fe185a03ca"})"), game);
        AIVERSE_TEST_CHECK(calls.back().url == "http://127.0.0.1:8791/v1/crash/380c46fe185a03ca");
        pack::HttpReply unauthorized;
        unauthorized.status = 401;
        pending.back()(unauthorized);
        st = t.handle(Json::parse(R"({"action":"status"})"), game);
        AIVERSE_TEST_CHECK(st.getStr("error").find("read token") != std::string::npos);

        // connect: session-only server and token, sent as a Bearer header
        threw = false;
        try { t.handle(Json::parse(R"({"action":"connect","server":"http://evil.example.com"})"), game); } catch (const std::exception&) { threw = true; }
        AIVERSE_TEST_CHECK(threw);
        st = t.handle(Json::parse(R"({"action":"connect","server":"https://telemetry.example.com/","token":"tok"})"), game);
        AIVERSE_TEST_CHECK(st.getStr("server") == "https://telemetry.example.com" && st.getBool("token") && st["summary"].isNull());
        t.handle(Json::parse(R"({"action":"refresh"})"), game);
        bool bearer = false;
        for (auto& [k, v] : calls.back().headers) bearer |= k == "Authorization" && v == "Bearer tok";
        AIVERSE_TEST_CHECK(bearer);
        // a stale reply of an older request does not overwrite the newer one
        pack::HttpReply offline;
        pending[pending.size() - 1](offline);
        st = t.handle(Json::parse(R"({"action":"status"})"), game);
        AIVERSE_TEST_CHECK(st.getStr("error") == "Server unreachable");
        pending[0](ok);   // very old request finishing late: ignored
        st = t.handle(Json::parse(R"({"action":"status"})"), game);
        AIVERSE_TEST_CHECK(st["summary"].isNull());

        threw = false;
        try { t.handle(Json::parse(R"({"action":"delete"})"), game); } catch (const std::exception&) { threw = true; }
        AIVERSE_TEST_CHECK(threw);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    std::cout << "studio telemetry: OK\n";
    return 0;
}
