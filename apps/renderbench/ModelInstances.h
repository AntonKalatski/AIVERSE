// Recipe model entries may draw one loaded model several times:
//   {"id": ..., "path": ..., "bake": false, "instances": [{"translation": [x,y,z], "yawDegrees": 25,
//     "persistentId": 1234}, ...]}
// Each instance is translation * rotateY(yaw) * entry scale; a nonzero persistentId gives the draw a
// stable identity (Renderer3D LOD report, motion tracking). Without "instances" the entry keeps its
// single translation/scale transform. Used by SceneAssets (eager) and BenchStreaming (streamed).
#pragma once
#include "engine/render/Math3D.h"
#include "engine/render/Renderer3D.h"
#include "engine/data/Json.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace aiverse::bench {
// An opt-in horizontal detail layer. Only the local neighbourhood of a
// fixed world lattice is drawn. Moving the eye never translates a tile.
struct DetailGrid {
    render::float3 origin{}, center{};
    float step = 0, radius = 0;
    bool grouped = false, fixedOrigin = false;
    void read(const Json& entry) {
        if (!entry.has("detailGrid")) return;
        const auto& grid = entry["detailGrid"];
        const auto& t = entry["translation"];
        const auto& c = grid["center"];
        grouped = grid.getBool("grouped", false);
        fixedOrigin = grid.getBool("fixedOrigin", false);
        if (fixedOrigin && !grouped)
            throw std::runtime_error("fixedOrigin requires a grouped detailGrid");
        step = float(grid["step"].toDouble());
        radius = float(grid["radius"].toDouble());
        if (!(step > 0 && radius >= step && radius/step < 100000) ||
            !std::isfinite(radius) || t.size()!=3 || c.size()!=2 || entry.has("instances") ||
            entry.has("scale") || entry.has("animation"))
            throw std::runtime_error("detailGrid requires a static unit tile, xyz origin, xz center, step and radius");
        origin = {float(t[0].toDouble()),float(t[1].toDouble()),float(t[2].toDouble())};
        center = {float(c[0].toDouble()),origin.y,float(c[1].toDouble())};
        if (!std::isfinite(origin.x+origin.y+origin.z+center.x+center.z) ||
            std::abs(origin.x-center.x)>radius || std::abs(origin.z-center.z)>radius)
            throw std::runtime_error("invalid detailGrid origin");
    }
    template<class Emit> void visit(render::float3 eye, Emit emit) const {
        if (!step || !(std::abs(eye.y-origin.y)<(grouped?5:3)*step &&
            std::abs(eye.x-center.x)<radius+step && std::abs(eye.z-center.z)<radius+step)) return;
        int ix=int(std::round((eye.x-origin.x)/step)), iz=int(std::round((eye.z-origin.z)/step));
        // Grouped assets already include their neighbours and outer LOD skirt.
        if (grouped) {
            // A planned landing can lock the chart without bypassing the
            // altitude gate or repeatedly snapping the skirt during the push.
            emit(fixedOrigin ? origin : render::float3{origin.x+ix*step,origin.y,origin.z+iz*step});
            return;
        }
        for(int z=iz-1;z<=iz+1;++z) for(int x=ix-1;x<=ix+1;++x) {
            render::float3 p{origin.x+x*step,origin.y,origin.z+z*step};
            float dx=std::abs(p.x-center.x)-.5f*step, dz=std::abs(p.z-center.z)-.5f*step;
            if(std::hypot(std::max(0.f,dx),std::max(0.f,dz))>radius) continue;
            emit(p);
        }
    }
    float reliefScale(float eyeY) const {
        if (!grouped || !step) return 1.f;
        // Raise relief gradually from the receiver. Keep a non-singular
        // transform at the outer limit for the inverse normal matrix.
        float t=std::clamp((5.f-std::abs(eyeY-origin.y)/step)/3.f,0.f,1.f);
        return .005f+.995f*t*t*(3.f-2.f*t);
    }
    void draw(render::Renderer3D& r, const render::Model& model) const {
        visit(r.camera().eye(), [&](render::float3 p){
            const float scale=reliefScale(r.camera().eye().y);
            // Start below the receiver. Scaling alone leaves a positive
            // sliver over the entire chart, visible even at minimum scale.
            if(grouped) p.y-=std::max(0.f,model.boundsMax.y)*(1.f-scale)*(1.f-scale);
            render::ModelDraw md; md.model=&model; md.world=render::mat4::translate(p);
            if(grouped) md.world=md.world*render::mat4::scale({1.f,scale,1.f});
            r.drawModel(md);
        });
    }
};

struct ModelInstance { render::mat4 world; uint64_t persistentId = 0; };

inline std::vector<ModelInstance> parseModelInstances(const Json& entry, render::float3 scale) {
    std::vector<ModelInstance> out;
    constexpr float deg = 0.0174532925199433f;
    for (const auto& i : entry["instances"].items()) {
        const auto& t = i["translation"];
        if (!t.isArray() || t.size() != 3) throw std::runtime_error("model instances need a translation xyz");
        const double yaw = i["yawDegrees"].toDouble(0), id = i["persistentId"].toDouble(0);
        if (!std::isfinite(yaw) || !(id >= 0 && id < 9007199254740992.0) || id != std::floor(id))
            throw std::runtime_error("model instance: finite yawDegrees, integer persistentId >= 0");
        ModelInstance m;
        m.world = render::mat4::translate({float(t[0].toDouble()), float(t[1].toDouble()), float(t[2].toDouble())}) *
                  render::mat4::rotateY(float(yaw) * deg) * render::mat4::scale(scale);
        m.persistentId = uint64_t(id);
        out.push_back(m);
    }
    return out;
}
inline void drawModelInstances(render::Renderer3D& r, const render::Model& model, const render::mat4& single,
                               const std::vector<ModelInstance>& instances,
                               const std::vector<render::mat4>* nodeWorld = nullptr, bool vsmStatic=false) {   // per-node override (switch rockers)
    if (nodeWorld && nodeWorld->size() != model.nodes.size()) nodeWorld = nullptr;
    if (instances.empty()) { render::ModelDraw md; md.model = &model; md.world = single; md.nodeWorld = nodeWorld; md.sunVsmStaticCaster=vsmStatic; r.drawModel(md); return; }
    for (const auto& i : instances) {
        render::ModelDraw md; md.model = &model; md.world = i.world; md.persistentId = i.persistentId; md.nodeWorld = nodeWorld; md.sunVsmStaticCaster=vsmStatic;
        r.drawModel(md);
    }
}
}
