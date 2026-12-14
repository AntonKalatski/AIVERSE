#pragma once
// LIQUA volumes in the game view (docs/liqua.md, docs/agents/liqua.md). Presentation only: sceneFromSim copies the
// particles of every LiquaVolume into a LiquidSceneFrame (read only, never writes the world), GameView draws them
// with fluid::LiquaRenderer inside the main pass, tested against the scene depth.
//
// Material look: each volume records a preset per material slot (LiquaLook, written by liquaSpawn from the map
// "liqua" section). Slots without a preset are guessed from the solver material (lava when it solidifies, mud with
// a yield speed, honey when cohesive and very viscous, oil when viscous, else water). Renderer slot = preset index.
//
// Resolution: LiquaLook.resolution picks the surface passes' resolution (full, half, or auto: half on the web and
// phones). Walls: volumes with LiquaLook.walls draw their container as glass (four walls and a floor, translucent)
// with a dark frame on the edges, so liquid does not stand in an invisible box.
#include "engine/fluid/LiquaRender.h"
#include <memory>
#include <vector>

namespace aiverse { class World; namespace render { class Renderer3D; struct Mesh; } }

namespace aiverse::game {

struct LiquidSceneFrame {
    std::vector<fluid::LiquaRenderParticle> particles; // world metres, material = fluid::LiquaPreset index
    float radius = 0;                                  // splat radius in metres (largest of the volumes)
    float spacing = 0;                                 // particle spacing in metres (of the volume with that radius)
    uint32_t volumes = 0;
    int resolutionScale = 1;                           // 1 full, 2 half (surface passes)
    struct Box { float lo[3], hi[3]; };
    std::vector<Box> walls;                            // containers drawn as glass, world metres
    std::vector<Box> bounds;                           // every volume's box: the surface is cut to them
};

// Resolution divisor for a recorded LiquaLook.resolution (0 auto: 2 on the web and phones, else 1).
int liquidResolutionScale(uint8_t resolution);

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
    void drawWalls(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame);
    std::unique_ptr<fluid::LiquaRenderer> renderer_;
    std::unique_ptr<render::Mesh> cube_;   // unit box for the container walls
    gfx::Device* dev_ = nullptr;
    bool failed_ = false;
    std::string error_;
};

} // namespace aiverse::game
