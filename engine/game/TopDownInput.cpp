// Shared wire-format input math, available even without direct-control simulation.
#include "TopDown.h"
#include "../core/FixedMath.h"

namespace aiverse::game {
topdown::Input TopDown::requantize(const TopDownRules& r, topdown::Input in) {
    in.moveMag = topdown::quantizeMag(in.moveMag, r.magnitudeSteps, r.deadzone);
    in.moveAngle = in.moveMag > 0 ? topdown::quantizeAngle(in.moveAngle, r.sectors) : 0;
    in.aimAngle = in.aim ? topdown::quantizeAngle(in.aimAngle, 0) : 0;
    return in;
}

Vec3 TopDown::direction(int32_t angle) {
    const Fixed t = Fixed::fromRaw(int64_t(angle & 0xFFFF));   // Q16 turns: one binary step = one raw unit
    return {fxSinTurns(t), Fixed{}, fxCosTurns(t)};
}

int32_t TopDown::angleOf(Vec3 d) {
    if (d.x.raw == 0 && d.z.raw == 0) return 0;
    return int32_t((fxAtan2Turns(d.x, d.z).raw + topdown::kAngleSteps) & 0xFFFF);
}

} // namespace aiverse::game
