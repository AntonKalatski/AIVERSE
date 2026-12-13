#pragma once
// LIQUA volumes in the game view (docs/liqua.md, docs/agents/liqua.md). Presentation only: sceneFromSim copies the
// particles of every LiquaVolume into a LiquidSceneFrame (read only, never writes the world), GameView draws them
// with fluid::LiquaRenderer inside the main pass, tested against the scene depth.
//
// Material look: each volume records a preset per material slot (LiquaLook, written by liquaSpawn from the map
// "liqua" section). Slots without a preset are guessed from the solver material (lava when it solidifies, mud with
// a yield speed, honey when cohesive and very viscous, oil when viscous, else water). Renderer slot = preset index.
#include "engine/fluid/LiquaRender.h"
#include <memory>
#include <vector>

namespace aiverse { class World; namespace render { class Renderer3D; } }

namespace aiverse::game {

struct LiquidSceneFrame {
    std::vector<fluid::LiquaRenderParticle> particles; // world metres, material = fluid::LiquaPreset index
    float radius = 0;                                  // splat radius in metres (largest of the volumes)
    uint32_t volumes = 0;
};

// Guess the look of a solver material that has no recorded preset.
fluid::LiquaPreset liquidLookGuess(const fluid::BasicLiquaMaterial<Real>& m);
// Copies the particles of every enabled volume. Positions are the latest tick's; with alpha (0..1 between ticks)
// each particle is placed (alpha - 1) ticks along its velocity so drawing between ticks does not stutter.
void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out);

class GameLiquidsView {
public:
    GameLiquidsView();
    ~GameLiquidsView();
    // Between Renderer3D::beginScene and render: uploads, encodes the offscreen passes and registers the composite.
    // Returns false when nothing is drawn (no particles, init failed once, zero-size scene).
    bool draw(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame);
    void shutdown();
    const std::string& error() const { return error_; }

private:
    std::unique_ptr<fluid::LiquaRenderer> renderer_;
    gfx::Device* dev_ = nullptr;
    bool failed_ = false;
    std::string error_;
};

} // namespace aiverse::game
