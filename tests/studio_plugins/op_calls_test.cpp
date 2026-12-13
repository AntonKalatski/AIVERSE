// Agent calls of JS plugin operations (Studio plugins P5): tickets, single claim, replies, expiry, dropped clients.
#include "apps/studio-native/StudioPluginOpCalls.h"

#include "tests/TestCheck.h"

#include <iostream>

#define CHECK(x) AIVERSE_TEST_CHECK(x)

int main() {
    using aiverse::Json;
    aiverse::studio::StudioPluginOpCalls calls;
    const std::string a = calls.begin(7, Json::number(int64_t(1)), "sim-kit", "sim_kit_run", 100);
    const std::string b = calls.begin(8, Json::number(int64_t(2)), "sim-kit", "sim_kit_compare", 100);
    CHECK(a.size() == 32 && a != b && calls.size() == 2);
    CHECK(!calls.finish(a));                     // unclaimed: no page ran it
    CHECK(calls.claim(a) && !calls.claim(a));    // the first page only
    CHECK(!calls.claim("unknown"));
    const auto done = calls.finish(a);
    CHECK(done && done->client == 7 && done->name == "sim_kit_run" && done->id.integer() == 1);
    CHECK(!calls.finish(a) && calls.size() == 1);
    CHECK(calls.expire(100 + 59).empty());
    const auto expired = calls.expire(100 + 60);
    CHECK(expired.size() == 1 && expired[0].client == 8 && calls.size() == 0);
    calls.begin(9, Json::number(int64_t(3)), "p", "p_x", 0);
    calls.begin(10, Json::number(int64_t(4)), "p", "p_x", 0);
    calls.dropClient(9);
    CHECK(calls.size() == 1);
    for (size_t i = calls.size(); i < aiverse::studio::StudioPluginOpCalls::kMaxPending; ++i) calls.begin(1, Json::number(int64_t(5)), "p", "p_x", 0);
    CHECK(calls.full());
    std::cout << "PASS studio plugin op calls: tickets, single claim, replies, expiry, dropped clients\n";
}
