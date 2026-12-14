#include "engine/core/TimeSeries.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::series;
using units::Unit;

int main() {
    Recording capture;
    AIVERSE_TEST_CHECK(capture.add("distance", "camera", Unit::Millimeter, 0, 100));
    AIVERSE_TEST_CHECK(capture.add("speed", "imu", Unit::MetersPerSecond, -30, 200));
    AIVERSE_TEST_CHECK(!capture.add("speed", "other", Unit::Meter, 0, 10));
    AIVERSE_TEST_CHECK(!capture.add("bad name", "a", Unit::Meter, 0, 10));
    AIVERSE_TEST_CHECK(!capture.add("bad", "a", Unit::Count, 0, 10));
    AIVERSE_TEST_CHECK(!capture.add("bad", "a", Unit::Meter, 0, 0));
    for (int i = 0; i <= 6; ++i)
        AIVERSE_TEST_CHECK(capture.record(0, i * 100, Real::fromInt(i)));
    AIVERSE_TEST_CHECK(capture.record(1, 30, -2_fx));
    AIVERSE_TEST_CHECK(capture.record(1, 230, 4_fx));
    AIVERSE_TEST_CHECK(capture.record(1, 430, std::nullopt));
    AIVERSE_TEST_CHECK(capture.record(1, 630, 7_fx));
    AIVERSE_TEST_CHECK(capture.record(1, 1030, 9_fx));
    AIVERSE_TEST_CHECK(!capture.record(1, 1030, 1_fx));
    AIVERSE_TEST_CHECK(!capture.record(1, 800, 1_fx));
    AIVERSE_TEST_CHECK(!capture.record(1, INT64_MAX, 1_fx));
    AIVERSE_TEST_CHECK(!capture.record(0, 700, fromQ16(INT64_MIN)));
    AIVERSE_TEST_CHECK(!capture.record(3, 3, {}));
    const auto first = capture.replay(100);
    AIVERSE_TEST_CHECK(first.size() == 2 && first[0].quality == Quality::Recorded && first[0].value == 1_fx);
    AIVERSE_TEST_CHECK(first[1].quality == Quality::Interpolated && first[1].value == 1_fx);
    for (int t : {-1, 201, 300, 400, 500, 800, 1001})
        AIVERSE_TEST_CHECK(capture.replay(t)[1].quality == Quality::Missing);
    AIVERSE_TEST_CHECK(capture.replay(600)[1].value == 7_fx);
    const auto saved = capture.encode();
    Recording loaded;
    AIVERSE_TEST_CHECK(loaded.restore(saved) && loaded.encode() == saved);
    AIVERSE_TEST_CHECK(loaded.channels()[1].source == "imu" && loaded.channels()[1].unit == Unit::MetersPerSecond);
    for (int t = -1; t <= 1001; ++t) {
        auto a = capture.replay(t), b = loaded.replay(t);
        for (size_t i = 0; i < a.size(); ++i)
            AIVERSE_TEST_CHECK(a[i].quality == b[i].quality && a[i].value == b[i].value);
    }
    for (auto invalid : {"", "AITS2", "AITS1\n1 3", "AITS1\n@ a s foo 0 1", "AITS1\n@ a s mm 0 2\n-3 4x",
                         "AITS1\n@ a s mm 0 2\n1 ?\n1 2", "AITS1\n@ a s mm 0 2\n1 999999999999999999999999"}) {
        AIVERSE_TEST_CHECK(!loaded.restore(invalid) && loaded.encode() == saved);
    }
    AIVERSE_TEST_CHECK(loaded.restore("AITS1\r\n@ a b Hz 0 5\r\n-3 9007199254740993\r\n"));
    if constexpr (kDeterministicSimulation)   // 2^53 + 1 Q16 steps: exact only in the integer representation
        AIVERSE_TEST_CHECK(q16(loaded.replay(-3)[0].value) == 9007199254740993LL);
    for (size_t i = 1; i < Recording::kSamples; ++i)
        AIVERSE_TEST_CHECK(loaded.record(0, int64_t(i), 1_fx));
    AIVERSE_TEST_CHECK(!loaded.record(0, Recording::kSamples, 1_fx));
    AIVERSE_TEST_CHECK(capture.restore(loaded.encode()) && capture.encode() == loaded.encode());
    std::cout << "Two rates, clock offsets, 1003 replay positions, gaps, exact import and 65536 samples passed\n";
}
