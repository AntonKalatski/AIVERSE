// LIQUA <-> Box3D bridge (float mode): a light Box3D box dropped into a pool floats, a dense one sinks.
#include "engine/fluid/LiquaBox3D.h"
#include <cstdio>

using namespace aiverse;
using namespace aiverse::fluid;
using S = FloatReal;

static float dropBox(float density) {
    b3WorldDef wd = b3DefaultWorldDef();
    wd.gravity = {0, -9.81f, 0};
    b3WorldId world = b3CreateWorld(&wd);
    b3BodyDef bd = b3DefaultBodyDef();
    bd.type = b3_dynamicBody;
    bd.position = {0.3f, 0.45f, 0.2f};
    bd.linearDamping = 0.5f;
    bd.angularDamping = 0.5f;
    b3BodyId body = b3CreateBody(world, &bd);
    b3ShapeDef sd = b3DefaultShapeDef();
    sd.density = density;
    b3BoxHull hull = b3MakeBoxHull(0.07f, 0.07f, 0.07f);
    b3CreateHullShape(body, &sd, &hull.base);

    BasicLiquaSolver<S> liquid;
    BasicLiquaParams<S> p;
    p.boxHi = {S::fromRatio(6, 10), S::fromRatio(6, 10), S::fromRatio(4, 10)};
    liquid.configure(p);
    liquid.fillBox({}, {S::fromRatio(6, 10), S::fromRatio(25, 100), S::fromRatio(4, 10)});
    const std::vector<LiquaBox3DBody> bodies{{body, LiquaShape::Box, {0.07f, 0.07f, 0.07f}}};
    for (int k = 0; k < 480; ++k) {
        liquaSyncBox3DBodies(liquid, bodies);
        liquid.step();
        liquaApplyBox3DImpulses(liquid, bodies);
        b3World_Step(world, float(p.dt.toDouble()), 4);
        // The pool floor: keep the box inside the container (no Box3D ground in this test).
        const b3Pos pos = b3Body_GetPosition(body);
        if (pos.y < 0.07f) b3Body_SetTransform(body, {pos.x, 0.07f, pos.z}, b3Body_GetRotation(body));
    }
    const float y = float(b3Body_GetPosition(body).y);
    b3DestroyWorld(world);
    return y;
}

int main() {
    const float light = dropBox(400), heavy = dropBox(3000);
    std::printf("liqua box3d: 400 kg/m^3 box centre y %.3f m, 3000 kg/m^3 box centre y %.3f m (water 0.25 m)\n", light, heavy);
    if (!(light > 0.2f && light < 0.33f) || !(heavy < 0.14f)) { std::printf("liqua box3d FAIL\n"); return 1; }
    std::printf("liqua box3d: all checks passed\n");
    return 0;
}
