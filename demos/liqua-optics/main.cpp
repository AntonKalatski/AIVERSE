// A deterministic sample of a tank at the requested tick. WebGL2 has no
// compute stage. Use the same CPU mesh reference and GPU optical passes.
#include "engine/fluid/LiquaMesh.h"
#include "engine/fluid/LiquaRender.h"
#include "Checker.h"
#include <emscripten.h>
#include <emscripten/html5.h>
#include <cstdio>

using namespace aiverse;
using namespace aiverse::fluid;

namespace {
struct Streams {
    struct Vertex { render::float3 pos, normal; uint32_t color; };
    static_assert(sizeof(Vertex)==28);
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t addVertex(render::float3 p, render::float3 n, uint32_t c) {
        vertices.push_back({p,n,c});
        return uint32_t(vertices.size()-1);
    }
    void addTriangle(uint32_t a, uint32_t b, uint32_t c) {
        indices.insert(indices.end(),{a,b,c});
    }
};

bool draw(gfx::Device& d, int steps, float refraction, bool triangles) {
    constexpr int w=800,h=500;
    using S=Fixed;
    BasicLiquaSolver<S> tank;
    BasicLiquaParams<S> p;
    p.h=S::fromRatio(1,8);
    p.boxHi={S::fromRatio(12,8),S::fromInt(1),S::fromRatio(6,8)};
    p.spacing=S::fromRatio(1,2);
    p.particleRadius=p.spacing/2;
    const auto side=S::fromRatio(5,8);
    if (!tank.configure(p) || tank.fillBox({},{side,side,side})!=1000) return false;
    for (int i=0;i<steps;++i) tank.step();
    std::vector<LiquaRenderParticle> particles;
    liquaRenderParticles(tank,particles);

    LiquaCamera cam;
    cam.width=w;
    cam.height=h;
    cam.depthZeroToOne=d.info().clipDepthZeroToOne;
    cam.view=render::mat4::lookAt({1.22f,1.08f,2.18f},{.75f,.24f,.32f},{0,1,0});
    cam.proj=render::mat4::perspective(.74f,float(w)/h,.05f,20.f,cam.depthZeroToOne);
    const auto vp=cam.proj*cam.view;
    LiquaRenderer liquid;
    demo::Background bg;
    if (!bg.init(d) || !liquid.init(d)) return false;
    liquid.setMaterial(0,liquaRenderPreset(LiquaPreset::Water));
    liquid.setRefraction(refraction);
    liquid.setRadius(.075f);
    liquid.setThicknessScale(liquaThicknessScale(.0625f,liquid.radius()));

    gfx::TextureDesc t;
    t.width=w; t.height=h; t.renderTarget=true; t.format=gfx::PixelFormat::RGBA8;
    const auto scene=d.createTexture(t);
    t.format=gfx::PixelFormat::Depth;
    const auto depth=d.createTexture(t);
    if (!scene.valid() || !depth.valid()) return false;
    d.beginFrame(w,h);
    LiquaRenderer::WaterSurface surface;
    if (triangles) {
        LiquaMesh mesh;
        Streams data;
        const auto points=liquaMeshParticles(tank,1.7f*.0625f,.12f);
        const LiquaMeshGrid grid{40,30,25,{-.18f,-.18f,-.18f},.048f,.42f};
        if (!buildLiquaMesh(grid,points,mesh) || !mesh.append(data,0xffffffff) || data.indices.empty()) return false;
        surface.vb=d.createBuffer({gfx::BufferType::Vertex,gfx::Usage::Immutable,
            data.vertices.size()*sizeof(Streams::Vertex),data.vertices.data(),"water vertices"});
        surface.ib=d.createBuffer({gfx::BufferType::Index,gfx::Usage::Immutable,
            data.indices.size()*sizeof(uint32_t),data.indices.data(),"water triangles"});
        surface.count=particles.size();
        surface.indices=uint32_t(data.indices.size());
    }

    gfx::PassDesc capture;
    capture.colorTarget=scene; capture.depthTarget=depth;
    d.beginPass(capture);
    d.setViewport({0,0,w,h});
    bg.draw(d,vp);
    d.endPass();
    if (!liquid.upload(particles) || !liquid.prepare(cam,surface)) return false;
    d.beginPass({});
    d.setViewport({0,0,w,h});
    bg.draw(d,vp);
    liquid.composite(gfx::PixelFormat::RGBA8,scene);
    d.endPass();
    d.endFrame();
    std::printf("LIQUA WebGL2 %zu particles %u triangles tick %d refraction %.0f\n",
                particles.size(),surface.indices/3,steps,refraction);
    return d.gpuHealthy();
}
}

int main() {
    EmscriptenWebGLContextAttributes attrs;
    emscripten_webgl_init_context_attributes(&attrs);
    attrs.majorVersion=2;
    attrs.antialias=false;
    attrs.preserveDrawingBuffer=true;
    const auto ctx=emscripten_webgl_create_context("#tank",&attrs);
    bool ok=false;
    if (ctx>0 && emscripten_webgl_make_context_current(ctx)==EMSCRIPTEN_RESULT_SUCCESS &&
        emscripten_webgl_enable_extension(ctx,"EXT_color_buffer_float")) {
        auto d=gfx::createGLDevice(gfx::Backend::GLES3);
        const int steps=EM_ASM_INT({return Number(document.getElementById("tick").value);});
        const int pixels=EM_ASM_INT({return Number(document.getElementById("bend").value);});
        const bool triangles=EM_ASM_INT({return document.getElementById("surface").value==="mesh";});
        ok=d && draw(*d,std::clamp(steps,0,120),float(std::clamp(pixels,0,48)),triangles);
        if (!ok && d) std::fprintf(stderr,"LIQUA %s\n",d->lastError().c_str());
    }
    EM_ASM({ document.body.dataset.result=$0?"ready":"failed"; },int(ok));
    return ok?0:1;
}
