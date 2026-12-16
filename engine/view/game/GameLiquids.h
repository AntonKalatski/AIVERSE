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
#include "engine/fluid/LiquaMesh.h"
namespace aiverse::fluid { class GpuLiquaSurface; }
#include <functional>
#include <memory>
#include <vector>

namespace aiverse { class World; class Json; namespace render { class Renderer3D; struct Mesh; } }
namespace aiverse::lib::nereid { struct WaterBodyComponent; }

namespace aiverse::game {

struct LiquidSceneFrame {
    std::vector<fluid::LiquaRenderParticle> particles; // world metres, material = fluid::LiquaPreset index
    // Optional resident surface for one closed water volume. Keep the original
    // particle range for a lossless fallback on devices without storage indices.
    std::vector<fluid::LiquaMeshParticle> surface;
    fluid::LiquaMeshGrid grid{};
    size_t surfaceStart = 0;
    float radius = 0;                                  // splat radius in metres (largest of the volumes)
    float spacing = 0;                                 // particle spacing in metres (of the volume with that radius)
    uint32_t volumes = 0;
    int resolutionScale = 1;                           // 1 full, 2 half (surface passes)
    struct Box { float lo[3], hi[3]; };
    std::vector<Box> walls;                            // containers drawn as glass, world metres
    std::vector<Box> bounds;                           // every volume's box: the surface is cut to them
    struct Zone { float x, z, radius, width; };
    std::vector<Zone> zones;                           // particle zones: the surface fades out at their edge
};

// Resolution divisor for a recorded LiquaLook.resolution (0 auto: 2 on the web and phones, else 1).
int liquidResolutionScale(uint8_t resolution);

// Guess the look of a solver material that has no recorded preset.
fluid::LiquaPreset liquidLookGuess(const fluid::BasicLiquaMaterial<Real>& m);
// Copies the particles of every enabled volume. Positions are the latest tick's; with alpha (0..1 between ticks)
// each particle is placed (alpha - 1) ticks along its velocity so drawing between ticks does not stutter.
void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out);

void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out, bool mesh);

// "zone": {"follow": "camera"} volumes (docs/liqua.md): particles only in a cylinder around the camera's ground
// point, the water beyond stays the NEREID surface. Presentation only: the authoritative simulation never runs
// them (GameCore skips them), so where a player looks changes nothing in lockstep, replays or checksums. Each zone
// is a float solver (BasicLiquaSolver<FloatReal>) filled from the map's water surfaces, the same ones the view
// draws, so the particles meet the mesh at its level; the ground is the map's terrain.
class GameLiquidCameraZones {
public:
    GameLiquidCameraZones();
    ~GameLiquidCameraZones();
    // The map JSON (its "liqua" section and "size"), the ground height at (x, z) in metres, the map's water
    // surfaces and the simulation tick rate. No camera zones in the map: inactive.
    void setMap(const Json& map, const std::function<float(float, float)>& ground,
                const std::vector<lib::nereid::WaterBodyComponent>& water, uint32_t tickRate);
    void clear();
    bool active() const;
    // Moves the zones to the camera's ground point and advances them by `seconds` of view time (fixed ticks at
    // the tick rate, at most 3 per call so a stalled frame does not snowball).
    void update(float x, float z, double seconds);
    // Adds the zones' particles (and their splat radius) to a frame built by liquidsFromWorld.
    void append(LiquidSceneFrame& out) const;
    size_t particles() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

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
    bool prepareSurface(gfx::Device& dev, const LiquidSceneFrame& frame);
    std::unique_ptr<fluid::GpuLiquaSurface> surface_;
    std::unique_ptr<render::Mesh> water_;
    std::vector<fluid::LiquaRenderParticle> ordered_;
    void drawWalls(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame);
    std::unique_ptr<fluid::LiquaRenderer> renderer_;
    std::unique_ptr<render::Mesh> cube_;   // unit box for the container walls
    gfx::Device* dev_ = nullptr;
    bool failed_ = false;
    std::string error_;
};

} // namespace aiverse::game
