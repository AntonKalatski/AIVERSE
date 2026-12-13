// Shared deterministic conversions. Persist the symbol and raw Q47.16 value together.
#pragma once
#include "Fixed.h"
#include <iterator>
#include <limits>
#include <optional>
#include <string_view>

namespace aiverse::units {

enum class Dimension { Length, Mass, Time, Angle, Pressure, Temperature, Force,
                       Speed, Acceleration, Frequency, Area, Volume, Voltage, Ratio };

enum class Unit : uint8_t {
    Millimeter, Centimeter, Meter, Gram, Kilogram, Millisecond, Second, Minute,
    Degree, Turn, Pascal, Kilopascal, Celsius, Kelvin, Millinewton, Newton,
    MillimetersPerSecond, MetersPerSecond, MillimetersPerSecondSquared, MetersPerSecondSquared,
    Hertz, Kilohertz, SquareMillimeter, SquareCentimeter, SquareMeter,
    CubicMillimeter, CubicCentimeter, Milliliter, Liter, CubicMeter, Microvolt, Millivolt, Ratio, BeatsPerMinute, Count
};

struct Quantity {
    Real value;
    Unit unit;
};

namespace detail {
struct Definition {
    std::string_view symbol;
    Dimension dimension;
    int64_t scale;
    int64_t offsetHundredths = 0;   // affine offset in 1/100 of the unit (degC: 273.15 K)
};

// Scale is an integer count of the smallest unit in this family. The only
// affine pair has equal scales, so converting it needs just one checked add.
inline constexpr Definition kDefinitions[] = {
    {"mm", Dimension::Length, 1}, {"cm", Dimension::Length, 10}, {"m", Dimension::Length, 1000},
    {"g", Dimension::Mass, 1}, {"kg", Dimension::Mass, 1000},
    {"ms", Dimension::Time, 1}, {"s", Dimension::Time, 1000}, {"min", Dimension::Time, 60000},
    {"deg", Dimension::Angle, 1}, {"turn", Dimension::Angle, 360},
    {"Pa", Dimension::Pressure, 1}, {"kPa", Dimension::Pressure, 1000},
    {"degC", Dimension::Temperature, 1, 27315},
    {"K", Dimension::Temperature, 1},
    {"mN", Dimension::Force, 1}, {"N", Dimension::Force, 1000},
    {"mm/s", Dimension::Speed, 1}, {"m/s", Dimension::Speed, 1000},
    {"mm/s2", Dimension::Acceleration, 1}, {"m/s2", Dimension::Acceleration, 1000},
    {"Hz", Dimension::Frequency, 60}, {"kHz", Dimension::Frequency, 60000},
    {"mm2", Dimension::Area, 1}, {"cm2", Dimension::Area, 100}, {"m2", Dimension::Area, 1000000},
    {"mm3", Dimension::Volume, 1}, {"cm3", Dimension::Volume, 1000},
    {"mL", Dimension::Volume, 1000}, {"L", Dimension::Volume, 1000000},
    {"m3", Dimension::Volume, 1000000000},
    {"uV", Dimension::Voltage, 1}, {"mV", Dimension::Voltage, 1000},
    {"1", Dimension::Ratio, 1}, {"bpm", Dimension::Frequency, 1}
};
static_assert(std::size(kDefinitions) == static_cast<unsigned>(Unit::Count));
static_assert([] {
    for (auto a : kDefinitions) {
        for (auto b : kDefinitions) {
            if (a.dimension != b.dimension || a.scale <= b.scale) continue;
            if (a.scale % b.scale || a.offsetHundredths || b.offsetHundredths) return false;
        }
    }
    return true;
}());
} // namespace detail

constexpr std::string_view symbol(Unit unit) {
    return unit < Unit::Count ? detail::kDefinitions[static_cast<unsigned>(unit)].symbol
                              : std::string_view{};
}

constexpr std::optional<Unit> parseUnit(std::string_view name) {
    for (unsigned i = 0; i < std::size(detail::kDefinitions); ++i)
        if (detail::kDefinitions[i].symbol == name) return static_cast<Unit>(i);
    return std::nullopt;
}

// Deterministic mode: round only once, to the nearest raw step, ties away from zero (Fixed::fromRatio); divide
// directly instead of normalizing through an intermediate that may overflow. Float mode: one multiply or divide
// in double (the Q16 overflow bounds do not apply).
constexpr std::optional<Quantity> convert(Quantity input, Unit target) {
    if (input.unit >= Unit::Count || target >= Unit::Count) return std::nullopt;
    const auto& from = detail::kDefinitions[static_cast<unsigned>(input.unit)];
    const auto& to = detail::kDefinitions[static_cast<unsigned>(target)];
    if (from.dimension != to.dimension) return std::nullopt;
#if AIVERSE_NUMERIC_FLOAT
    double v = input.value.toDouble();
    if (from.scale == to.scale) v += static_cast<double>(from.offsetHundredths - to.offsetHundredths) / 100.0;
    else if (from.scale > to.scale) v *= static_cast<double>(from.scale / to.scale);
    else v /= static_cast<double>(to.scale / from.scale);
    return Quantity{FloatReal::fromDouble(v), target};
#else

    constexpr auto lo = std::numeric_limits<int64_t>::min();
    constexpr auto hi = std::numeric_limits<int64_t>::max();
    int64_t raw = q16(input.value);
    if (from.scale == to.scale) {
        const auto delta = q16(Real::fromRatio(from.offsetHundredths, 100)) - q16(Real::fromRatio(to.offsetHundredths, 100));
        if ((delta > 0 && raw > hi - delta) || (delta < 0 && raw < lo - delta))
            return std::nullopt;
        raw += delta;
    } else if (from.scale > to.scale) {
        const auto factor = from.scale / to.scale;
        if (raw < lo / factor || raw > hi / factor) return std::nullopt;
        raw *= factor;
    } else {
        const auto divisor = to.scale / from.scale;
        const auto remainder = raw % divisor;
        raw /= divisor;
        if (2 * remainder >= divisor) ++raw;
        if (2 * remainder <= -divisor) --raw;
    }
    return Quantity{fromQ16(raw), target};
#endif
}

} // namespace aiverse::units
