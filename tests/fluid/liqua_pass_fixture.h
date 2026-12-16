#pragma once
#include "engine/platform/Platform.h"
#include "engine/render/Renderer3D.h"
#include "engine/view/game/GameLiquids.h"
#include <cstdio>
#include <cstring>

namespace aiverse::game::test {
// Switch only the representation of one frozen water volume. A planar
// receiver triggers the real mirrored pass. It never casts a shadow.
inline int checkLiquidPasses() {
    using namespace render;
    constexpr int width=640, height=400;
    auto renderer=std::make_unique<Renderer3D>();
    GameLiquidsView view;
    gfx::Device* device=nullptr;
    Mesh receiver;
    LiquidSceneFrame frame;
    frame.spacing=.12f;
    frame.radius=.15f;
    frame.grid={22,22,22,{-1.05f,-.55f,-1.05f},.10f,.42f};
    for (int z=-3;z<=3;++z) for (int y=0;y<6;++y) for (int x=-3;x<=3;++x)
        frame.particles.push_back({x*.12f,.1f+y*.12f,z*.12f,20.f,0});
    std::array<std::vector<uint8_t>,2> depths,mirrors;
    std::array<uint64_t,2> cameraTriangles{};
    int serial=0;
    bool failed=false, complete=false;
    auto fail=[&](const char* reason) {
        std::printf("LIQUA passes FAIL %s\n",reason);
        failed=true;
        platform::requestQuit();
    };
    platform::AppConfig cfg;
    cfg.width=width;
    cfg.height=height;
    cfg.highDpi=false;
    cfg.title="LIQUA water depth and reflection";
    platform::AppCallbacks app;
    app.init=[&](gfx::Device& d) {
        if (d.info().backend!=gfx::Backend::Metal || !renderer->init(d)) return fail("Metal init");
        device=&d;
        renderer->setProfiling(true);
        renderer->setShadowQuality(ShadowQuality::High);
        renderer->lights.setQuality(LightQuality::High);
        renderer->lights.setWaterReflections(true);
        renderer->setTraceEnabled(false);
        renderer->setShadowBounds({-2,-1,-2},{2,2,2});
        if (!renderer->setShadowMapSize(512)) return fail("shadow size");
        receiver=MeshBuilder().box({0,-.2f,0},{6,.04f,6}).upload(d);
        if (!receiver.vb.valid() || !receiver.ib.valid()) return fail("receiver mesh");
    };
    app.frame=[&](gfx::Device& d,double) {
        if(failed || complete) return;
        if(++serial>90) return fail("readback timeout");
        const int mode=serial>5;
        if (serial==6)
            for(const auto& p:frame.particles)frame.surface.push_back({{p.x,p.y,p.z},.20f,{},0.f});
        Camera cam;
        cam.target={0,0,0};
        cam.distance=3.5f;
        cam.pitch=.33f;
        cam.yaw=.4f;
        renderer->setPresentationTime(0);
        renderer->beginScene(cam,width,height);
        renderer->drawMesh(receiver,{}, {.16f,.27f,.44f,.58f},kDrawWaterSurface|kDrawNoCastShadow,.98f);
        if (!view.draw(*renderer,d,frame)) return fail("liquid draw");
        renderer->render({});
        d.endPass();
        if (serial==4 || serial==9) {
            cameraTriangles[mode]=renderer->profile().cameraMeshTriangles;
            if(!renderer->requestSunShadowDepthReadback([&,mode](int w,int h,std::vector<uint8_t> v){
                    if (w!=512 || h!=512 || v.size()!=512*512*sizeof(float)) return fail("sun depth size");
                    depths[mode]=std::move(v);
                })) return fail("sun depth");
            if(!renderer->lights.stats().reflection ||
               !renderer->requestPlanarReflectionColorReadback([&,mode](int w,int h,std::vector<uint8_t> v){
                    if (w<=0 || h<=0 || v.size()!=size_t(w*h*4)) return fail("reflection size");
                    mirrors[mode]=std::move(v);
                })) return fail("planar reflection");
        }
        if(depths[0].empty() || depths[1].empty() || mirrors[0].empty() || mirrors[1].empty()) return;
        if(mirrors[0].size()!=mirrors[1].size())return fail("changing resolution");
        auto different=[](const auto& pair) {
            size_t n=0;
            for(size_t i=0;i<pair[0].size();i+=4)
                n+=std::memcmp(pair[0].data()+i,pair[1].data()+i,4)!=0;
            return n;
        };
        const auto sun=different(depths), mirror=different(mirrors);
        std::printf("LIQUA passes sun depth %zu changed samples, planar reflection %zu changed pixels, camera triangles %llu/%llu\n",
                    sun,mirror,(unsigned long long)cameraTriangles[0],(unsigned long long)cameraTriangles[1]);
        if(sun<100 || mirror<100 || cameraTriangles[0]!=cameraTriangles[1] || !d.gpuHealthy())
            return fail("missing proxy or duplicate camera draw");
        complete=true;
        platform::requestQuit();
    };
    app.shutdown=[&] {
        if(!device)return;
        view.shutdown();
        if(receiver.vb.valid())device->destroyBuffer(receiver.vb);
        if(receiver.ib.valid())device->destroyBuffer(receiver.ib);
        renderer->shutdown();
    };
    platform::run(cfg,app);
    return complete && !failed ? 0 : 1;
}
} // namespace aiverse::game::test
