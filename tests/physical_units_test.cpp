#include "engine/core/PhysicalUnits.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

using aiverse::Real;
using namespace aiverse::units;

int main() {
    using enum Unit;
    constexpr auto length = convert({Real::fromInt(1250), Millimeter}, Meter);
    static_assert(length && length->value == Real::fromRatio(5, 4));
    constexpr auto lo = std::numeric_limits<int64_t>::min();
    constexpr auto hi = std::numeric_limits<int64_t>::max();
    auto check = [](Real value, Unit from, Unit to, Real expected) {
        auto result = convert({value, from}, to);
        if constexpr (aiverse::kDeterministicSimulation) {
            AIVERSE_TEST_CHECK(result && result->unit == to && result->value == expected);
        } else {   // float mode: one rounding of a double
            const double e = expected.toDouble(), tol = 1e-12 * (e < 0 ? -e : e) + 1e-12;
            AIVERSE_TEST_CHECK(result && result->unit == to && result->value.toDouble() - e <= tol && e - result->value.toDouble() <= tol);
        }
    };
    auto pair = [&](Unit large, Unit small, int64_t factor) {
        check(Real::fromInt(1), large, small, Real::fromInt(factor));
        check(Real::fromInt(-factor), small, large, Real::fromInt(-1));
    };
    pair(Meter, Millimeter, 1000);
    pair(Centimeter, Millimeter, 10);
    pair(Kilogram, Gram, 1000);
    pair(Minute, Second, 60);
    pair(Second, Millisecond, 1000);
    pair(Turn, Degree, 360);
    pair(Kilopascal, Pascal, 1000);
    pair(Newton, Millinewton, 1000);
    pair(MetersPerSecond, MillimetersPerSecond, 1000);
    pair(MetersPerSecondSquared, MillimetersPerSecondSquared, 1000);
    pair(Kilohertz, Hertz, 1000);
    pair(Hertz, BeatsPerMinute, 60);
    pair(Millivolt, Microvolt, 1000);
    pair(SquareMeter, SquareCentimeter, 10000);
    pair(SquareCentimeter, SquareMillimeter, 100);
    pair(CubicMeter, CubicMillimeter, 1000000000);
    pair(Liter, Milliliter, 1000);
    pair(CubicCentimeter, Milliliter, 1);
    check({}, Celsius, Kelvin, Real::fromRatio(27315, 100));
    check(Real::fromRatio(23315, 100), Kelvin, Celsius, Real::fromInt(-40));
    check(Real::fromInt(90), Degree, Turn, Real::fromRatio(1, 4));
    // Q16 rounding and int64 overflow bounds exist only in the deterministic mode.
    if constexpr (aiverse::kDeterministicSimulation) {
    check(aiverse::fromQ16(5), Millimeter, Centimeter, aiverse::fromQ16(1));
    check(aiverse::fromQ16(-5), Millimeter, Centimeter, aiverse::fromQ16(-1));
    check(aiverse::fromQ16(-4), Millimeter, Centimeter, {});
    check(aiverse::fromQ16(lo), Millimeter, Meter, aiverse::fromQ16(-9223372036854776LL));
    for (auto bound : {lo, hi}) {
        for (unsigned i = 0; i < static_cast<unsigned>(Count); ++i) {
            const auto u = static_cast<Unit>(i);
            AIVERSE_TEST_CHECK(parseUnit(symbol(u)) == u);
            auto saved = Quantity{aiverse::fromQ16(bound), u};
            const auto name = symbol(saved.unit);
            const auto raw = aiverse::q16(saved.value);
            auto restored = Quantity{aiverse::fromQ16(raw), *parseUnit(name)};
            check(restored.value, restored.unit, u, saved.value);
        }
        const auto limit = bound / 1000000000;
        check(aiverse::fromQ16(limit), CubicMeter, CubicMillimeter, aiverse::fromQ16(limit * 1000000000));
        AIVERSE_TEST_CHECK(!convert({aiverse::fromQ16(limit + (bound < 0 ? -1 : 1)), CubicMeter}, CubicMillimeter));
    }
    AIVERSE_TEST_CHECK(!convert({aiverse::fromQ16(hi), Celsius}, Kelvin));
    AIVERSE_TEST_CHECK(!convert({aiverse::fromQ16(lo), Kelvin}, Celsius));
    }
    AIVERSE_TEST_CHECK(!convert({{}, Meter}, SquareMeter));
    AIVERSE_TEST_CHECK(!convert({{}, Hertz}, Second));
    AIVERSE_TEST_CHECK(!convert({{}, Count}, Count));
    AIVERSE_TEST_CHECK(!convert({{}, Meter}, static_cast<Unit>(255)));
    AIVERSE_TEST_CHECK(!parseUnit("ML") && !parseUnit("") && symbol(Count).empty());
    std::cout << "Physical units: 12 dimensions, 30 symbols, reference conversions and bounds passed\n";
}
