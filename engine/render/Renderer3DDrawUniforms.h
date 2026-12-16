#pragma once

namespace aiverse::render::renderer3d_detail {

// The selection mask uses the same lit mesh shader and full U0 layout as the color pass.
struct DrawUniforms {
    float model[16];
    float color[4];
    float params[4];
    float waterRipples[64];
    float waterWakeShapes[64];
    float waterWind[4];
    float waterHydraulics[4];
    float waterRapidColor[4];
    float waterFlowRect[4];
};

} // namespace aiverse::render::renderer3d_detail
