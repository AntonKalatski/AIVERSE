#pragma once
namespace aiverse::game {
// Conservative GLES preflight for the high terrain permutation. The reported
// non-detail program exposes 25 fragment samplers; detail adds two declarations.
// This is a screening bound, not a reflection of the active linked resources.
// Lower tiers and unusual drivers retain the existing link/fallback path.
constexpr int terrainGlesSamplerTier(int requested, int limit, bool detail) {
    return requested >= 2 && limit > 0 && limit < (detail ? 27 : 25)
        ? 1 : requested;
}
} // namespace aiverse::game
