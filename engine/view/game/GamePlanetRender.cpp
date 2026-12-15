// Planet renderer (see GamePlanetRender.h).
#include "GamePlanetRender.h"
#include "engine/view/FogStyle.h"
#include "engine/core/HashPrimitives.h"
#include "engine/world/PlanetSnowFineMeshSet.h"
#include "engine/render/MacroSnowDepthCoating.h"
#include "engine/view/Frustum.h"
#include "engine/view/Horizon.h"
#include "engine/view/GridGeometry.h"
#include "engine/render/TriangleFacing.h"
#include "engine/core/FixedMath.h"
#include "engine/spatial/QuadtreeLod.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../platform/Platform.h"
#include "engine/nav/MapGrid.h"
#include "engine/spatial/CubeSphere.h"
#include "GamePlanetShaders.h"
#include "engine/render/BakedLighting.h"
#include "engine/render/LightmapUv.h"
#include "engine/render/RtScene.h"
#include <limits>

namespace aiverse::game {

using namespace render;

namespace {
constexpr int kGrid = 16;               // quads per chunk side
constexpr float kPi = 3.14159265f;

uint32_t hashCell(int f, int x, int y) { uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(f) * 83492791u; h ^= h >> 13; h *= 0x5bd1e995u; return h ^ (h >> 15); }

struct PU0 {
    float model[16];
    float morph[4], body[4], opts[4], scale[4], tint[4][4], cliff[4], cliffTint[4], water[4], fog[4], fogColor[4], atmo[4], sun[4];
    float bakeST[4], bakeInfo[4];
    float detail[4], rock[4];   // detail look (PLANET_DETAIL): x cavity, y rock on slopes, zw slope range; rock rgb
    float wave[4], swell[4];
    view::FogStyleGpu fogStyle;   // engine/view/FogStyle.h
};
struct SU0 { float inv[16]; float eye[4], star[4], starColor[4]; };
struct AU0 { float model[16]; float body[4], shell[4], color[4], sun[4]; };
void put(float* d, float3 v, float w) { d[0] = v.x; d[1] = v.y; d[2] = v.z; d[3] = w; }

} // namespace

void PlanetRenderer::init(gfx::Device& dev, const TerrainLook& look, const FileReader& read, const std::string& contentBase) {
    if (dev_) shutdown(*dev_);
    dev_ = &dev;
    look_ = look;
    read_ = read;
    base_ = contentBase;
    textures_.init(dev);
    texturesLoaded_ = false;
    auto tex1 = [&](uint32_t px, const char* label) {
        gfx::TextureDesc td; td.width = td.height = 1; td.data = &px; td.repeat = true; td.label = label;
        return dev.createTexture(td);
    };
    white_ = tex1(0xffffffffu, "planet white");
    gray_ = tex1(0xff808080u, "planet gray");
    black_ = tex1(0x00000000u, "planet black");
    MeshBuilder mb;
    mb.color(0xffffffffu).sphere({0, 0, 0}, 1.0f, 24, 40);
    sphere_ = mb.upload(dev);
}

void PlanetRenderer::shutdown(gfx::Device& dev) {
    for(const auto& b:bodies_)if(b.caveCutEpoch)throw std::logic_error("Retire planetary cave cut before renderer shutdown");
    if(snowFine_&&!dev.waitForResourceIdle())throw std::logic_error("Planet snow buffers still in use");
    clearSnowFineBuffers(dev);
    for (auto& b : bodies_) {
        for (auto& c : b.chunks) freeChunk(dev, c);
        if (b.vision.valid()) dev.destroyTexture(b.vision);
        if (b.detailTex.valid()) dev.destroyTexture(b.detailTex);
    }
    bodies_.clear();
    world_ = {};
    for (Mesh* m : {&sphere_, &atmoSphere_}) { dev.destroyBuffer(m->vb); dev.destroyBuffer(m->ib); *m = {}; }
    for (auto t : {white_, gray_, black_}) if (t.valid()) dev.destroyTexture(t);
    white_ = gray_ = black_ = {};
    for (int i = 0; i < 3; ++i)
        for (int d = 0; d < 2; ++d) {
            for (auto& p : pipes_[i][d]) { if (p.valid()) dev.destroyPipeline(p); p = {}; }
            if (shaders_[i][d].valid()) dev.destroyShader(shaders_[i][d]);
            shaders_[i][d] = {}; shaderFailed_[i][d] = false;
            if(aoReplayPipes_[i][d].valid())dev.destroyPipeline(aoReplayPipes_[i][d]);
            if(aoReplayShaders_[i][d].valid())dev.destroyShader(aoReplayShaders_[i][d]);
            aoReplayPipes_[i][d]={};aoReplayShaders_[i][d]={};aoReplayFailed_[i][d]=false;
        }
    for (auto p : {skyPipe_, atmoPipe_}) if (p.valid()) dev.destroyPipeline(p);
    for (auto s : {skyShader_, atmoShader_}) if (s.valid()) dev.destroyShader(s);
    skyPipe_ = atmoPipe_ = {}; skyShader_ = atmoShader_ = {};
    textures_.shutdown();
    dev_ = nullptr;
}

uint64_t PlanetRenderer::caveSurfaceCutWatermark(int body)const noexcept {
    return body>=0&&size_t(body)<bodies_.size()?bodies_[size_t(body)].caveCutWatermark:0;
}
uint64_t PlanetRenderer::caveSurfaceCutEpoch(int body)const noexcept {
    return body>=0&&size_t(body)<bodies_.size()?bodies_[size_t(body)].caveCutEpoch:0;
}
std::vector<terraweave::caverns::CavePlanetSurfaceSlotKey> PlanetRenderer::selectCaveSurfaceSlots(
        const terraweave::caverns::CavePlanetFrame& frame,terraweave::caverns::SurfaceRectCm footprint,size_t maxSlots)const{
    namespace cave=terraweave::caverns;
    const int body=frame.body();const int64_t cap=frame.anchor().halfExtentCm;
    if(body<0||size_t(body)>=bodies_.size()||!bodies_[size_t(body)].surf||
       world_.bodies[size_t(body)].id!=frame.anchor().bodyId||!maxSlots||maxSlots>64||
       footprint.minX>=footprint.maxX||footprint.minZ>=footprint.maxZ||
       footprint.minX< -cap||footprint.minZ< -cap||footprint.maxX>cap||footprint.maxZ>cap)
        throw std::invalid_argument("Planet cave leaf selection bounds");
    const auto& b=bodies_[size_t(body)];const auto& s=*b.surf;const int G=s.gridSize();
    if(!b.snowLeaves.empty())throw std::logic_error("Retire planetary snow mesh before cave selection");
    std::vector<cave::CavePlanetSurfaceSlotKey> out;
    size_t samples=0;
    const auto f=[](float x){
        if(!std::isfinite(x)||std::abs(x)>100000.f)throw std::invalid_argument("Planet cave selection vertex");
        return fromQ16(int64_t(std::llround(double(x)*kQ16One)));
    };
    const auto loX=Real::fromRatio(footprint.minX,100),hiX=Real::fromRatio(footprint.maxX,100);
    const auto loZ=Real::fromRatio(footprint.minZ,100),hiZ=Real::fromRatio(footprint.maxZ,100);
    const auto extent=Real::fromRatio(cap,100);
    for(const auto& c:b.chunks){
        if(c.child>=0)continue;
        const auto centre=frame.vectorFromBody(Vec3{f(c.center.x),f(c.center.y),f(c.center.z)}-frame.originBody());
        // Use the native chunk bound to avoid traversing far side samples.
        const auto radius=f(c.boundR)+Real::fromRatio(1,10);
        if(centre.x+radius<loX||centre.x-radius>hiX||centre.z+radius<loZ||centre.z-radius>hiZ||
           centre.y+radius< -extent||centre.y-radius>extent)continue;
        const int x1=std::min(c.x0+c.size,G),z1=std::min(c.y0+c.size,G),step=std::max(1,c.size/kGrid);
        std::vector<int> xs,zs;
        for(int x=c.x0;x<x1;x+=step)xs.push_back(x);xs.push_back(x1);
        for(int z=c.y0;z<z1;z+=step)zs.push_back(z);zs.push_back(z1);
        Vec3 minimum{Real::fromInt(100000),Real::fromInt(100000),Real::fromInt(100000)};
        Vec3 maximum{Real::fromInt(-100000),Real::fromInt(-100000),Real::fromInt(-100000)};
        for(int z:zs)for(int x:xs){
            if(++samples>2000000)throw std::length_error("Planet cave leaf selection sample budget");
            const auto p=s.gridPos(c.face,x,z);
            const auto q=frame.vectorFromBody(Vec3{f(p.x),f(p.y),f(p.z)}-frame.originBody());
            minimum={fxMin(minimum.x,q.x),fxMin(minimum.y,q.y),fxMin(minimum.z,q.z)};
            maximum={fxMax(maximum.x,q.x),fxMax(maximum.y,q.y),fxMax(maximum.z,q.z)};
        }
        if(maximum.x<loX||minimum.x>hiX||maximum.z<loZ||minimum.z>hiZ||
           maximum.y< -extent||minimum.y>extent)continue;
        frame.checkLocal(minimum);frame.checkLocal(maximum);
        if(out.size()>=maxSlots)throw std::length_error("Planet cave leaf group capacity");
        out.push_back({c.face,c.x0,c.y0,c.size,c.level});
    }
    if(out.empty())throw std::invalid_argument("Planet cave footprint has no eligible leaf");
    std::sort(out.begin(),out.end());
    return out;
}
std::vector<terraweave::caverns::CavePlanetSurfaceSlotKey> PlanetRenderer::caveSurfaceLeafKeys(int body,size_t maxKeys)const{
    if(body<0||size_t(body)>=bodies_.size()||!bodies_[size_t(body)].surf||!maxKeys||maxKeys>65536)
        throw std::invalid_argument("Planet physical leaf enumeration");
    if(!bodies_[size_t(body)].snowLeaves.empty())throw std::logic_error("Retire planetary snow mesh before cave enumeration");
    std::vector<terraweave::caverns::CavePlanetSurfaceSlotKey> result;
    for(const auto& c:bodies_[size_t(body)].chunks){
        if(c.child>=0)continue;
        if(result.size()>=maxKeys)throw std::length_error("Planet physical leaf enumeration budget");
        result.push_back({c.face,c.x0,c.y0,c.size,c.level});
    }
    std::sort(result.begin(),result.end());return result;
}
std::vector<terraweave::caverns::CavePlanetSurfaceSlot> PlanetRenderer::captureCaveSurfaceSlots(int body,
        std::span<const terraweave::caverns::CavePlanetSurfaceSlotKey> keys)const {
    namespace cave=terraweave::caverns;
    if(body<0||size_t(body)>=bodies_.size()||!bodies_[size_t(body)].surf||keys.empty()||keys.size()>64)
        throw std::invalid_argument("Planet cave surface capture");
    const auto& b=bodies_[size_t(body)];const auto& s=*b.surf;
    if(!b.snowLeaves.empty())throw std::logic_error("Retire planetary snow mesh before cave capture");
    const auto fixed=[](float x){if(!std::isfinite(x)||std::abs(x)>100000.f)throw std::invalid_argument("Planet cave vertex");return fromQ16(int64_t(std::llround(double(x)*kQ16One)));};
    std::vector<cave::CavePlanetSurfaceSlot> out;
    std::set<cave::CavePlanetSurfaceSlotKey> seen;
    for(const auto& key:keys){
        const auto it=std::find_if(b.chunks.begin(),b.chunks.end(),[&](const auto& c){
            return c.face==key.face&&c.x0==key.x&&c.y0==key.z&&c.size==key.size&&c.level==key.level;
        });
        if(it==b.chunks.end()||it->child>=0||!seen.insert(key).second)
            throw std::invalid_argument("Planet cave requires unique existing leaf slots");
        const auto& c=*it;const int G=s.gridSize();
        const int x1=std::min(c.x0+c.size,G),z1=std::min(c.y0+c.size,G);
        const int step=std::max(1,c.size/kGrid);
        std::vector<int> xs,zs;
        for(int x=c.x0;x<x1;x+=step)xs.push_back(x);xs.push_back(x1);
        for(int z=c.y0;z<z1;z+=step)zs.push_back(z);zs.push_back(z1);
        std::vector<Vec3> points;std::vector<uint32_t> indices;
        for(int z:zs)for(int x:xs){const auto p=s.gridPos(c.face,x,z);points.push_back({fixed(p.x),fixed(p.y),fixed(p.z)});}
        ::aiverse::view::appendQuadGridIndices(indices,int(xs.size()),int(zs.size()));
        cave::CavePlanetSurfaceSlot slot;slot.key=key;
        for(size_t i=0;i<indices.size();i+=3){
            world::Triangle t{points[indices[i]],points[indices[i+1]],points[indices[i+2]]};
            if(fxCross(t.b-t.a,t.c-t.a).dot(t.a)<Real{})std::swap(t.b,t.c);
            slot.bodyTriangles.push_back(t);
        }
        out.push_back(std::move(slot));
    }
    return out;
}
bool PlanetRenderer::clearCaveSurfaceCut(int body,const std::function<bool()>& exclusive){
    if(body<0||size_t(body)>=bodies_.size()||bodies_[size_t(body)].caveCutAggregate)return false;
    return clearCaveBodyCut(body,caveSurfaceCutEpoch(body),exclusive);
}
bool PlanetRenderer::clearCaveBodyCut(int body,uint64_t expectedEpoch,const std::function<bool()>& exclusive){
    if(!dev_||body<0||size_t(body)>=bodies_.size()||!exclusive||!exclusive())return false;
    auto& b=bodies_[size_t(body)];
    if(b.caveCutEpoch!=expectedEpoch)return false;
    if(!b.caveCutEpoch)return true;
    if(!dev_->waitForResourceIdle()||!exclusive())return false;
    for(auto& c:b.chunks){
        if(c.caveVb.valid())dev_->destroyBuffer(c.caveVb);
        if(c.caveIb.valid())dev_->destroyBuffer(c.caveIb);
        c.caveVb={};c.caveIb={};c.caveIndices=0;c.caveCut=false;c.caveDescendant=false;c.caveRegion=0;
    }
    b.caveCutEpoch=0;b.caveCutAggregate=false;return true;
}
bool PlanetRenderer::installCaveSurfaceCut(int body,const terraweave::caverns::CavePlanetCutPlan& plan,
        const std::function<bool()>& exclusive,const std::function<bool()>& nativeOwnersReady){
    namespace cave=terraweave::caverns;
    if(body<0||size_t(body)>=bodies_.size()||bodies_[size_t(body)].caveCutAggregate)return false;
    auto aggregate=cave::singlePlanetBodyCut(std::make_shared<const cave::CavePlanetCutPlan>(plan));
    if(!installCaveBodyCut(body,aggregate,caveSurfaceCutEpoch(body),exclusive,nativeOwnersReady))return false;
    bodies_[size_t(body)].caveCutAggregate=false;return true;
}
bool PlanetRenderer::installCaveBodyCut(int body,const terraweave::caverns::CavePlanetBodyCutPlan& plan,
        uint64_t expectedEpoch,const std::function<bool()>& exclusive,const std::function<bool()>& nativeOwnersReady){
    namespace cave=terraweave::caverns;
    if(!dev_||body<0||size_t(body)>=bodies_.size()||!exclusive||!exclusive()||
       !nativeOwnersReady||plan.bodyId!=world_.bodies[size_t(body)].id||
       plan.surfaceRevision!=caveSurfaceRevision_||!plan.surfaceEpoch)return false;
    auto& b=bodies_[size_t(body)];const auto& pb=world_.bodies[size_t(body)];
    if(!b.surf||!b.snowLeaves.empty()||b.caveCutEpoch!=expectedEpoch||plan.surfaceEpoch<=b.caveCutWatermark)return false;
    const auto slots=cave::collectPlanetBodyCutSlots(plan);
    // A full native replacement cannot silently restore an old cut leaf:
    // its collision owner would still hold that leaf. Explicit coordinated
    // clear/restore is required before shrinking the active set.
    for(const auto& c:b.chunks)if(c.caveCut){
        const auto it=slots.find({c.face,c.x0,c.y0,c.size,c.level});
        if(it==slots.end()||it->second.region!=c.caveRegion)return false;
    }
    if(!dev_->waitForResourceIdle()||!exclusive())return false;
    std::vector<cave::CavePlanetSurfaceSlotKey> keys;
    for(const auto& [key,slot]:slots){(void)slot;keys.push_back(key);}
    const auto original=captureCaveSurfaceSlots(body,keys);
    const auto sameTriangle=[](const world::Triangle& a,const world::Triangle& b){return a.a==b.a&&a.b==b.b&&a.c==b.c;};
    struct Staged{size_t index;gfx::BufferHandle vb,ib;uint32_t count=0;uint64_t region=0;};
    std::vector<Staged> staged;staged.reserve(keys.size());
    const auto discard=[&]{for(auto& st:staged){if(st.vb.valid())dev_->destroyBuffer(st.vb);if(st.ib.valid())dev_->destroyBuffer(st.ib);}staged.clear();};
    const auto& s=*b.surf;const int N=s.faceSize(),G=s.gridSize(),K=std::max(1,s.detailScale());
    const auto asFloat=[](Vec3 p){return float3{float(p.x.toDouble()),float(p.y.toDouble()),float(p.z.toDouble())};};
    try{
        for(const auto& captured:original){
            const auto& slot=*slots.at(captured.key).slot;
            if(slot.originalBody.size()!=captured.bodyTriangles.size()||
               !std::equal(slot.originalBody.begin(),slot.originalBody.end(),captured.bodyTriangles.begin(),sameTriangle)||
               slot.bodyTriangles.size()>65534){discard();return false;}
            const auto& key=captured.key;
            const auto it=std::find_if(b.chunks.begin(),b.chunks.end(),[&](const auto& c){return c.face==key.face&&c.x0==key.x&&c.y0==key.z&&c.size==key.size&&c.level==key.level;});
            const auto& chunk=*it;
            // Preserve authored terrain shading, fog/detail atlases and
            // body-relative origin in the original PlanetRenderer shader.
            // New vertices sample the same source face (no seam-face switch).
            std::vector<PV> vertices;std::vector<uint32_t> indices;
            vertices.reserve(slot.bodyTriangles.size()*3);indices.reserve(slot.bodyTriangles.size()*3);
            const auto fixed=[](float x){return fromQ16(int64_t(std::llround(double(x)*kQ16One)));};
            std::map<cave::SurfaceVertexKey,PV> originalPV;
            const int step=std::max(1,chunk.size/kGrid),x1=std::min(chunk.x0+chunk.size,G),z1=std::min(chunk.y0+chunk.size,G);
            std::vector<int> xs,zs;
            for(int x=chunk.x0;x<x1;x+=step)xs.push_back(x);xs.push_back(x1);
            for(int z=chunk.y0;z<z1;z+=step)zs.push_back(z);zs.push_back(z1);
            for(int z:zs)for(int x:xs){
                const auto p=s.gridPos(chunk.face,x,z);uint32_t splat=0;
                const auto col=s.detailScale()?sampleColor(pb,s,chunk.face,x,z,splat):cornerColor(pb,s,chunk.face,x,z,splat);
                PV pv{};pv.pos=p-chunk.center;pv.morph=pv.pos;pv.nrm=s.gridNormal(chunk.face,x,z);
                pv.rgba=rgbaf({col.x,col.y,col.z,1});pv.splat=splat;
                pv.uv[0]=(float(chunk.face%3)*N+float(x)/K)/float(3*N);
                pv.uv[1]=(float(chunk.face/3)*N+float(z)/K)/float(2*N);
                pv.duv[0]=(float((chunk.face%3)*(G+1)+x)+.5f)/float(3*(G+1));
                pv.duv[1]=(float((chunk.face/3)*(G+1)+z)+.5f)/float(2*(G+1));
                originalPV.emplace(cave::surfaceVertexKey({fixed(p.x),fixed(p.y),fixed(p.z)}),pv);
            }
            const auto vertex=[&](Vec3 point){
                if(const auto found=originalPV.find(cave::surfaceVertexKey(point));found!=originalPV.end())return found->second;
                const auto p=asFloat(point);
                for(const auto& source:captured.bodyTriangles){
                    const auto a=asFloat(source.a),u=asFloat(source.b)-a,v=asFloat(source.c)-a,w=p-a;
                    const double uu=dot(u,u),uv=dot(u,v),vv=dot(v,v),wu=dot(w,u),wv=dot(w,v);
                    const double det=uu*vv-uv*uv;if(det<=1e-20)continue;
                    const float y=float((wu*vv-wv*uv)/det),z=float((wv*uu-wu*uv)/det),x=1.f-y-z;
                    if(std::min({x,y,z})<-.001f||length(a+u*y+v*z-p)>.005f)continue;
                    const auto& A=originalPV.at(cave::surfaceVertexKey(source.a));
                    const auto& B=originalPV.at(cave::surfaceVertexKey(source.b));
                    const auto& C=originalPV.at(cave::surfaceVertexKey(source.c));
                    PV pv{};pv.pos=p-chunk.center;pv.morph=pv.pos;pv.nrm=normalize(A.nrm*x+B.nrm*y+C.nrm*z);
                    const auto packed=[&](uint32_t aa,uint32_t bb,uint32_t cc){uint32_t out=0;for(unsigned shift=0;shift<32;shift+=8){
                        const auto q=uint32_t(std::clamp(float((aa>>shift)&255)*x+float((bb>>shift)&255)*y+float((cc>>shift)&255)*z,0.f,255.f)+.5f);out|=q<<shift;}return out;};
                    pv.rgba=packed(A.rgba,B.rgba,C.rgba);pv.splat=packed(A.splat,B.splat,C.splat);
                    for(int i=0;i<2;++i){pv.uv[i]=A.uv[i]*x+B.uv[i]*y+C.uv[i]*z;pv.duv[i]=A.duv[i]*x+B.duv[i]*y+C.duv[i]*z;}
                    return pv;
                }
                throw std::invalid_argument("Planet cave fragment is outside original terrain triangles");
            };
            // Bound the interpolation scan even for hostile native input.
            if(slot.bodyTriangles.size()*3ull*captured.bodyTriangles.size()>4000000)throw std::length_error("Planet cave attribute work budget");
            for(const auto& t:slot.bodyTriangles)for(const auto& p:{t.a,t.b,t.c}){indices.push_back(uint32_t(vertices.size()));vertices.push_back(vertex(p));}
            staged.push_back({size_t(it-b.chunks.begin()),{},{},uint32_t(indices.size()),slots.at(captured.key).region});
            auto& st=staged.back();
            if(!indices.empty()){
                gfx::BufferDesc vb;vb.type=gfx::BufferType::Vertex;vb.size=vertices.size()*sizeof(PV);vb.data=vertices.data();vb.label="planet cave cut";
                gfx::BufferDesc ib;ib.type=gfx::BufferType::Index;ib.size=indices.size()*sizeof(uint32_t);ib.data=indices.data();ib.label="planet cave cut";
                st.vb=dev_->createBuffer(vb);st.ib=dev_->createBuffer(ib);
                if(!st.vb.valid()||!st.ib.valid()){discard();return false;}
            }
        }
        // No new terrain becomes visible until the real volume/physics
        // owner acknowledges the matching cut. Original ocean remains.
        if(!exclusive()||!nativeOwnersReady()||!exclusive()){discard();return false;}
    }catch(...){discard();throw;}
    for(auto& c:b.chunks){
        if(c.caveVb.valid())dev_->destroyBuffer(c.caveVb);
        if(c.caveIb.valid())dev_->destroyBuffer(c.caveIb);
        c.caveVb={};c.caveIb={};c.caveIndices=0;c.caveCut=false;c.caveDescendant=false;c.caveRegion=0;
    }
    for(auto& st:staged){
        auto& leaf=b.chunks[st.index];leaf.caveVb=st.vb;leaf.caveIb=st.ib;leaf.caveIndices=st.count;leaf.caveCut=true;leaf.caveRegion=st.region;
        for(auto& c:b.chunks)if(c.child>=0&&c.face==leaf.face&&c.x0<=leaf.x0&&c.y0<=leaf.y0&&
            c.x0+c.size>=leaf.x0+leaf.size&&c.y0+c.size>=leaf.y0+leaf.size)c.caveDescendant=true;
    }
    b.caveCutEpoch=plan.surfaceEpoch;b.caveCutWatermark=plan.surfaceEpoch;b.caveCutAggregate=true;return true;
}

void PlanetRenderer::clearSnowFineBuffers(gfx::Device& dev){
    for(auto& b:bodies_){
        for(auto& leaf:b.snowLeaves){
            if(leaf.vb.valid())dev.destroyBuffer(leaf.vb);
            if(leaf.ib.valid())dev.destroyBuffer(leaf.ib);
        }
        b.snowLeaves.clear();
    }
    snowFine_.reset();snowSubstrate_.reset();snowFineDirty_=false;
}

bool PlanetRenderer::bindFineSnowMesh(std::shared_ptr<const terraweave::PlanetSnowFineMeshSet> fine,
        std::shared_ptr<const Surface> substrate,const std::function<bool()>& exclusive){
    namespace tw=terraweave;
    if(!dev_||!exclusive||!exclusive())return false;
    if(fine&&(!substrate||!world_.sim||fine->geometry!=world_.sim||substrate->tab!=world_.sim->tab))return false;
    if(!snowFineDirty_&&fine==snowFine_&&(!fine||substrate==snowSubstrate_))return true;
    if((fine&&!fine->valid())||caveSurfaceRevision_==UINT64_MAX)return false;
    if(!dev_->waitForResourceIdle()||!exclusive())return false;
    if(!fine){clearSnowFineBuffers(*dev_);++caveSurfaceRevision_;return true;}
    // No parent fallback on affected bodies: stage their entire complete
    // physical leaf cover. Reject unsupported trees and heavy requests.
    std::vector<std::vector<SnowLeaf>> staged(bodies_.size());
    const auto discard=[&]{
        for(auto& body:staged)for(auto& leaf:body){
            if(leaf.vb.valid())dev_->destroyBuffer(leaf.vb);
            if(leaf.ib.valid())dev_->destroyBuffer(leaf.ib);
        }
    };
    const auto fail=[&]{discard();return false;};
    size_t totalLeaves=0,totalTriangles=0,totalBytes=0;
    try{
        for(const auto& [body,cells]:fine->bodies){
            (void)cells;
            if(body<0||size_t(body)>=bodies_.size()||size_t(body)>=world_.bodies.size())return fail();
            const auto& b=bodies_[size_t(body)];const auto& pb=world_.bodies[size_t(body)];
            if(!b.surf||b.surf->detailScale()||b.caveCutEpoch||!pb.detail.empty())return fail();
            const auto& s=*b.surf;const int n=s.faceSize();
            if(n!=fine->geometry->bodies[size_t(body)].faceSize||pb.id!=fine->geometry->bodies[size_t(body)].id)return fail();
            std::vector<tw::PlanetSnowRegionRect> regions;
            for(const auto& c:b.chunks)if(c.child<0)
                regions.push_back({c.face,c.x0,c.y0,std::min(c.size,n-c.x0),std::min(c.size,n-c.y0)});
            if(regions.size()>tw::planetSnowRenderMaxLeaves-totalLeaves||!tw::validPlanetSnowRegionCover(n,regions))return fail();
            totalLeaves+=regions.size();auto& leaves=staged[size_t(body)];leaves.reserve(regions.size());
            // Compare actual boundary segments, including rotated cube
            // aliases. Pending unmatched edges are bounded independently.
            using Edge=std::pair<tw::PlanetSnowPoint,tw::PlanetSnowPoint>;
            using Endpoints=std::pair<tw::PlanetSnowRegionSample,tw::PlanetSnowRegionSample>;
            std::map<Edge,Endpoints> pending;
            const auto chartKey=[&](int face,const tw::PlanetSnowRegionVertex& v){
                const int64_t extent=int64_t(n)*tw::planetSnowMeshOne;
                const int64_t a=2*int64_t(v.aRaw)-extent,bb=2*int64_t(v.bRaw)-extent;
                const auto& f=spatial::kSphereFaces[face];
                return tw::PlanetSnowPoint{f.n.x*extent+f.u.x*a+f.v.x*bb,
                    f.n.y*extent+f.u.y*a+f.v.y*bb,f.n.z*extent+f.u.z*a+f.v.z*bb};
            };
            for(const auto region:regions){
                auto mesh=tw::buildPlanetSnowSurfaceRegion(*fine,*substrate,body,region);
                if(!mesh||mesh->vertices.empty()||mesh->indices.empty())return fail();
                const size_t count=mesh->indices.size()/3;
                const size_t bytes=mesh->vertices.size()*sizeof(PV)+mesh->indices.size()*sizeof(uint32_t);
                if(count>tw::planetSnowMeshMaxTriangles-totalTriangles||
                   bytes>tw::planetSnowRenderMaxBytes-totalBytes)return fail();
                totalTriangles+=count;totalBytes+=bytes;
                std::vector<PV> vertices(mesh->vertices.size());
                struct Attr{float3 color;uint32_t splat=0;};
                const int width=region.width+1,height=region.height+1;
                std::vector<Attr> attrs(size_t(width)*height);
                for(int y=0;y<height;++y)for(int x=0;x<width;++x){
                    auto& a=attrs[size_t(y)*width+x];
                    a.color=cornerColor(pb,s,region.face,region.x+x,region.y+y,a.splat);
                }
                const auto attr=[&](int x,int y)->const Attr&{return attrs[size_t(y-region.y)*width+(x-region.x)];};
                float3 lo{1e9f,1e9f,1e9f},hi{-1e9f,-1e9f,-1e9f};
                for(size_t i=0;i<vertices.size();++i){
                    const auto& v=mesh->vertices[i];auto& pv=vertices[i];
                    const auto p=tw::planetSnowVec3(v.sample.position);
                    // Exact same Q16 -> float conversion as Box3D; use
                    // body-local positions (no per-leaf origin rounding).
                    pv.pos={float(p.x.toDouble()),float(p.y.toDouble()),float(p.z.toDouble())};
                    pv.morph=pv.pos;pv.nrm={};
                    const int x=std::min(int(v.aRaw/tw::planetSnowMeshOne),region.x+region.width-1),
                              y=std::min(int(v.bRaw/tw::planetSnowMeshOne),region.y+region.height-1);
                    const float u=float(v.aRaw-uint32_t(x)*tw::planetSnowMeshOne)/tw::planetSnowMeshOne,
                                w=float(v.bRaw-uint32_t(y)*tw::planetSnowMeshOne)/tw::planetSnowMeshOne;
                    const float weight[4]={1.f-std::max(u,w),std::max(0.f,u-w),std::max(0.f,w-u),std::min(u,w)};
                    const Attr* a[4]={&attr(x,y),&attr(x+1,y),&attr(x,y+1),&attr(x+1,y+1)};
                    float3 col{};for(size_t k=0;k<4;++k)col+=a[k]->color*weight[k];
                    uint8_t snow=0;
                    if(!render::macro::snowOpticalByteFromDepth(float(v.sample.depthRaw)/tw::planetSnowMeshOne,{},snow))return fail();
                    // Alpha is unused by ordinary terrain shading. Fine
                    // bodies interpret it as the shared coating opacity.
                    pv.rgba=(rgbaf({col.x,col.y,col.z,1})&0x00ffffffu)|(uint32_t(snow)<<24);
                    pv.splat=0;
                    for(unsigned shift=0;shift<32;shift+=8){
                        float value=0;for(size_t k=0;k<4;++k)value+=float((a[k]->splat>>shift)&255)*weight[k];
                        pv.splat|=uint32_t(std::clamp(value,0.f,255.f)+.5f)<<shift;
                    }
                    const float fa=float(v.aRaw)/tw::planetSnowMeshOne,fb=float(v.bRaw)/tw::planetSnowMeshOne;
                    pv.uv[0]=(float(region.face%3)*n+fa)/float(3*n);
                    pv.uv[1]=(float(region.face/3)*n+fb)/float(2*n);
                    pv.duv[0]=pv.duv[1]=0;
                    lo={std::min(lo.x,pv.pos.x),std::min(lo.y,pv.pos.y),std::min(lo.z,pv.pos.z)};
                    hi={std::max(hi.x,pv.pos.x),std::max(hi.y,pv.pos.y),std::max(hi.z,pv.pos.z)};
                }
                const uint32_t ax=uint32_t(region.x)*tw::planetSnowMeshOne,bx=uint32_t(region.x+region.width)*tw::planetSnowMeshOne;
                const uint32_t ay=uint32_t(region.y)*tw::planetSnowMeshOne,by=uint32_t(region.y+region.height)*tw::planetSnowMeshOne;
                const auto boundary=[&](const tw::PlanetSnowRegionVertex& a,const tw::PlanetSnowRegionVertex& b){
                    if(!((a.aRaw==b.aRaw&&(a.aRaw==ax||a.aRaw==bx))||
                         (a.bRaw==b.bRaw&&(a.bRaw==ay||a.bRaw==by))))return true;
                    auto p=chartKey(region.face,a),q=chartKey(region.face,b);
                    Endpoints endpoints{a.sample,b.sample};
                    if(q<p){std::swap(p,q);std::swap(endpoints.first,endpoints.second);}
                    const Edge key{p,q};
                    const auto it=pending.find(key);
                    if(it!=pending.end()){
                        if(it->second!=endpoints)return false;
                        pending.erase(it);return true;
                    }
                    if(pending.size()>=262144)return false;
                    pending.emplace(key,endpoints);return true;
                };
                for(size_t i=0;i<mesh->indices.size();i+=3){
                    const auto a=mesh->indices[i],bb=mesh->indices[i+1],cc=mesh->indices[i+2];
                    const auto normal=cross(vertices[bb].pos-vertices[a].pos,vertices[cc].pos-vertices[a].pos);
                    const float outward=dot(normal,vertices[a].pos);
                    if(!std::isfinite(outward)||outward<=0.f)return fail();
                    for(auto index:{a,bb,cc})vertices[index].nrm+=normal;
                    if(!boundary(mesh->vertices[a],mesh->vertices[bb])||
                       !boundary(mesh->vertices[bb],mesh->vertices[cc])||
                       !boundary(mesh->vertices[cc],mesh->vertices[a]))return fail();
                }
                for(auto& v:vertices){
                    const float l=length(v.nrm);if(!std::isfinite(l)||l<=0.f)return fail();
                    v.nrm=v.nrm*(1.f/l);
                }
                SnowLeaf leaf;leaf.center=(lo+hi)*.5f;leaf.boundR=length(hi-leaf.center)+.01f;
                const float radial=length(leaf.center);
                leaf.minR=std::max(0.f,radial-leaf.boundR);leaf.maxR=radial+leaf.boundR;
                leaf.indexCount=uint32_t(mesh->indices.size());
                leaves.push_back(leaf);auto& st=leaves.back();
                gfx::BufferDesc vb;vb.type=gfx::BufferType::Vertex;vb.size=vertices.size()*sizeof(PV);vb.data=vertices.data();vb.label="planet physical snow";
                gfx::BufferDesc ib;ib.type=gfx::BufferType::Index;ib.size=mesh->indices.size()*sizeof(uint32_t);ib.data=mesh->indices.data();ib.label="planet physical snow";
                st.vb=dev_->createBuffer(vb);if(!st.vb.valid())return fail();
                st.ib=dev_->createBuffer(ib);if(!st.ib.valid())return fail();
            }
            if(!pending.empty())return fail();
        }
        if(!exclusive())return fail();
    }catch(...){discard();throw;}
    clearSnowFineBuffers(*dev_);
    for(size_t i=0;i<bodies_.size();++i)bodies_[i].snowLeaves=std::move(staged[i]);
    snowFine_=std::move(fine);snowSubstrate_=std::move(substrate);snowFineDirty_=false;
    ++caveSurfaceRevision_;return true;
}

void PlanetRenderer::freeChunk(gfx::Device& dev, Chunk& c) {
    dev.destroyBuffer(c.vb); dev.destroyBuffer(c.ib);
    c.vb = {}; c.ib = {}; c.indexCount = 0; c.built = false;
}

void PlanetRenderer::setWorld(const PlanetWorld& w) {
    for(const auto& b:bodies_)if(b.caveCutEpoch)throw std::logic_error("Retire planetary cave cut before replacing world");
    if(dev_){
        if(snowFine_&&!dev_->waitForResourceIdle())throw std::logic_error("Planet snow buffers still in use");
        clearSnowFineBuffers(*dev_);
    }
    if(caveSurfaceRevision_==UINT64_MAX)throw std::overflow_error("Planet surface revision");
    ++caveSurfaceRevision_;
    if (dev_) for (auto& b : bodies_) {
        for (auto& c : b.chunks) freeChunk(*dev_, c);
        if (b.vision.valid()) dev_->destroyTexture(b.vision);
        if (b.detailTex.valid()) dev_->destroyTexture(b.detailTex);
    }
    bodies_.clear();
    world_ = w;
    bodies_.resize(world_.bodies.size());
    for (size_t i = 0; i < world_.bodies.size(); ++i) {
        const PlanetBody& pb = world_.bodies[i];
        if (!pb.surface()) continue;
        Body& b = bodies_[i];
        b.surf = std::make_unique<PlanetSurface>();
        b.surf->init(pb);
        setupDetail(pb, b);
        const int N = b.surf->gridSize();   // cells, or detail samples
        // levels: root chunk covers the face; leaf chunks are kGrid cells / samples (one quad each)
        b.levels = 1;
        while ((kGrid << (b.levels - 1)) < N) ++b.levels;
        for (int f = 0; f < 6; ++f) { Chunk c; c.face = f; c.size = N; c.level = b.levels - 1; b.chunks.push_back(c); }
        for (int f = 0; f < 6; ++f) buildTree(b, f);
    }
}

// Quadtree topology + bounds (cheap: corner samples only); meshes are built lazily.
void PlanetRenderer::buildTree(Body& b, int idx) {
    computeBounds(b, b.chunks[size_t(idx)]);
    {
        const Chunk& c = b.chunks[size_t(idx)];
        if (c.level == 0 || c.size <= kGrid) return;
    }
    const int first = int(b.chunks.size());
    const Chunk parent = b.chunks[size_t(idx)];
    const int half = parent.size / 2;
    for (int k = 0; k < 4; ++k) {
        Chunk ch;
        ch.face = parent.face; ch.size = half; ch.level = parent.level - 1;
        ch.x0 = parent.x0 + (k & 1) * half; ch.y0 = parent.y0 + (k >> 1) * half;
        b.chunks.push_back(ch);
    }
    b.chunks[size_t(idx)].child = first;
    for (int k = 0; k < 4; ++k) buildTree(b, first + k);
}

void PlanetRenderer::computeBounds(Body& b, Chunk& c) {
    const PlanetSurface& s = *b.surf;
    {
        const int x1 = std::min(c.x0 + c.size, s.gridSize()), y1 = std::min(c.y0 + c.size, s.gridSize());
        float3 sum{};
        float minR = 1e9f, maxR = -1e9f;
        const int step = std::max(1, (x1 - c.x0) / 8);
        for (int j = c.y0; j <= y1; j += step)
            for (int i = c.x0; i <= x1; i += step) {
                sum += s.gridDir(c.face, i, j);
            }
        // radial range over every corner (heights decide horizon culling)
        for (int j = c.y0; j <= y1; ++j)
            for (int i = c.x0; i <= x1; ++i) { float h = s.gridHeight(c.face, i, j); minR = std::min(minR, h); maxR = std::max(maxR, h); }
        c.dir = normalize(sum);
        float cosA = 1;
        for (int j : {c.y0, y1}) for (int i : {c.x0, x1}) cosA = std::min(cosA, dot(c.dir, s.gridDir(c.face, i, j)));
        for (int j = c.y0; j <= y1; j += step) for (int i = c.x0; i <= x1; i += step) cosA = std::min(cosA, dot(c.dir, s.gridDir(c.face, i, j)));
        c.cosAngle = cosA;
        c.minR = s.radius() + minR - 1.0f;   // skirts
        c.maxR = s.radius() + maxR;
        c.center = c.dir * (0.5f * (c.minR + c.maxR));
        const float sinA = std::sqrt(std::max(0.0f, 1 - cosA * cosA));
        c.boundR = std::max(c.maxR * sinA, 0.0f) + (c.maxR - c.minR * cosA) + 0.5f;
    }
}

float3 PlanetRenderer::cornerColor(const PlanetBody& pb, const PlanetSurface& s, int face, int i, int j, uint32_t& splat) const {
    const int N = s.faceSize();
    float3 sum{};
    float cnt = 0;
    float w[4] = {0, 0, 0, 0};
    for (int k = 0; k < 4; ++k) {
        const int x = i - 1 + (k & 1), y = j - 1 + (k >> 1);
        if (x < 0 || y < 0 || x >= N || y >= N) continue;
        const int kind = terrainCellKind(s.cellFlags(face, x, y));
        const float n = float(hashCell(face, x, y) & 255) / 255.0f;
        float3 c;
        if (look_.hasColor[kind]) c = look_.color[kind] * (0.96f + n * 0.08f);
        else switch (kind) {
            case kKindLakebed: c = {0.32f, 0.40f, 0.30f}; break;
            case kKindBlocked: c = {0.47f + n * 0.05f, 0.45f + n * 0.05f, 0.42f}; break;
            case kKindRock: c = {0.56f + n * 0.04f, 0.50f + n * 0.04f, 0.44f}; break;
            case kKindRamp: c = {0.55f + n * 0.03f, 0.50f, 0.36f}; break;
            case kKindShallows: c = {0.42f, 0.55f, 0.50f}; break;
            case kKindSand: c = {0.60f + n * 0.04f, 0.52f, 0.38f}; break;
            default: c = {0.33f + n * 0.05f, 0.52f + n * 0.06f, 0.24f + n * 0.03f}; break;
        }
        if (pb.kind == PlanetBody::Kind::Moon && !look_.hasColor[kind]) { float g = (c.x + c.y + c.z) / 3.0f; c = float3{g, g, g} * 1.05f; }
        sum += c; cnt += 1;
        w[std::clamp(look_.cellLayer[kind], 0, 3)] += 1;
    }
    if (cnt == 0) { // a cube corner seen from a face with no cell at (i, j): use the neighbour cell
        const int x = std::clamp(i, 0, N - 1), y = std::clamp(j, 0, N - 1);
        uint32_t sp;
        (void)sp;
        const int kind = terrainCellKind(s.cellFlags(face, x, y));
        sum = {0.4f, 0.48f, 0.3f}; cnt = 1; w[std::clamp(look_.cellLayer[kind], 0, 3)] = 1;
    }
    auto q = [&](float v) { return uint32_t(std::clamp(v / cnt, 0.0f, 1.0f) * 255.0f + 0.5f); };
    splat = q(w[0]) | (q(w[1]) << 8) | (q(w[2]) << 16) | (q(w[3]) << 24);
    return sum * (1.0f / cnt);
}

void PlanetRenderer::buildChunk(gfx::Device& dev, const PlanetBody& pb, Body& b, Chunk& c) {
    const PlanetSurface& s = *b.surf;
    const int N = s.faceSize(), G = s.gridSize(), K = std::max(1, s.detailScale());
    const int step = std::max(1, c.size / kGrid);
    const int x1 = std::min(c.x0 + c.size, G), y1 = std::min(c.y0 + c.size, G);
    std::vector<int> xs, ys;
    for (int x = c.x0; x < x1; x += step) xs.push_back(x);
    xs.push_back(x1);
    for (int y = c.y0; y < y1; y += step) ys.push_back(y);
    ys.push_back(y1);
    const int nx = int(xs.size()), ny = int(ys.size());
    const float3 origin = c.center;   // chunk-relative positions keep float precision on big bodies
    // fog-of-war atlas: faces in a 3 x 2 grid of N x N cells
    auto atlasUV = [&](int face, float a, float bb) { return std::array<float, 2>{(float(face % 3) * N + a) / float(3 * N), (float(face / 3) * N + bb) / float(2 * N)}; };
    auto morphPos = [&](int X, int Y) {
        // position on the next coarser grid (2 * step): odd vertices slide onto the coarse triangle
        const int S = 2 * step;
        const int X0 = c.x0 + ((X - c.x0) / S) * S, Y0 = c.y0 + ((Y - c.y0) / S) * S;
        if (X0 == X && Y0 == Y) return s.gridPos(c.face, X, Y);
        const int X1 = std::min(X0 + S, x1), Y1 = std::min(Y0 + S, y1);
        const float fx = X1 > X0 ? float(X - X0) / float(X1 - X0) : 0.0f, fz = Y1 > Y0 ? float(Y - Y0) / float(Y1 - Y0) : 0.0f;
        const float3 p00 = s.gridPos(c.face, X0, Y0), p10 = s.gridPos(c.face, X1, Y0), p01 = s.gridPos(c.face, X0, Y1), p11 = s.gridPos(c.face, X1, Y1);
        if (fx >= fz) return p00 + (p10 - p00) * fx + (p11 - p10) * fz;
        return p00 + (p11 - p01) * fx + (p01 - p00) * fz;
    };
    std::vector<PV> v;
    std::vector<uint32_t> idx;
    v.reserve(size_t(nx * ny) + size_t(nx + ny) * 8);
    bool sea = false;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int X = xs[size_t(i)], Y = ys[size_t(j)];
            uint32_t splat = 0;
            const float3 col = s.detailScale() ? sampleColor(pb, s, c.face, X, Y, splat) : cornerColor(pb, s, c.face, X, Y, splat);
            const float3 p = s.gridPos(c.face, X, Y);
            if (s.gridHeight(c.face, X, Y) < pb.seaLevel + 0.2f) sea = true;
            const auto uv = s.detailScale() ? atlasUV(c.face, float(X) / float(K), float(Y) / float(K)) : atlasUV(c.face, float(X), float(Y));
            PV pv;
            pv.pos = p - origin;
            pv.nrm = s.gridNormal(c.face, X, Y);
            pv.duv[0] = (float((c.face % 3) * (G + 1) + X) + 0.5f) / float(3 * (G + 1));
            pv.duv[1] = (float((c.face / 3) * (G + 1) + Y) + 0.5f) / float(2 * (G + 1));
            pv.rgba = rgbaf({col.x, col.y, col.z, 1});
            pv.morph = (step < c.size ? morphPos(X, Y) : p) - origin;
            pv.uv[0] = uv[0]; pv.uv[1] = uv[1];
            pv.splat = splat;
            v.push_back(pv);
        }
    auto vi = [&](int i, int j) { return uint32_t(j * nx + i); };
    // The same grid diagonal as the planar heightfield. The per-face
    // outward-facing correction immediately below remains unchanged.
    ::aiverse::view::appendQuadGridIndices(idx,nx,ny);
    // fix winding once from the first triangle against the outward direction
    if (idx.size() >= 3) {
        const float3 p0 = v[idx[0]].pos, p1 = v[idx[1]].pos, p2 = v[idx[2]].pos;
        if (::aiverse::view::orientTriangleTo(p0,p1,p2,c.dir).flip)
            for(size_t k=0;k+2<idx.size();k+=3)
                std::swap(idx[k+1],idx[k+2]);
    }
    // skirts: every chunk edge drops a strip towards the centre (cracks between LODs and across seams)
    const float depth = 0.4f + 0.35f * float(step) / float(K);   // step in cells
    auto skirt = [&](uint32_t ia, uint32_t ib) {
        PV a = v[ia], bb = v[ib];
        PV a2 = a, b2 = bb;
        const float3 da = normalize(a.pos + origin), db = normalize(bb.pos + origin);
        a2.pos = a.pos - da * depth; b2.pos = bb.pos - db * depth;
        a2.morph = a.morph - da * depth; b2.morph = bb.morph - db * depth;
        const uint32_t base = uint32_t(v.size());
        v.push_back(a); v.push_back(bb); v.push_back(a2); v.push_back(b2);
        // face away from the chunk centre (seen from outside the chunk's edge)
        const float3 mid = (a.pos + bb.pos) * 0.5f;
        const float3 out = mid - (c.dir * dot(mid, c.dir));
        const float3 n = cross(bb.pos - a.pos, a2.pos - a.pos);
        if (dot(n, out) >= 0) idx.insert(idx.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
        else idx.insert(idx.end(), {base, base + 2, base + 1, base + 1, base + 2, base + 3});
    };
    for (int i = 0; i + 1 < nx; ++i) { skirt(vi(i, 0), vi(i + 1, 0)); skirt(vi(i, ny - 1), vi(i + 1, ny - 1)); }
    for (int j = 0; j + 1 < ny; ++j) { skirt(vi(0, j), vi(0, j + 1)); skirt(vi(nx - 1, j), vi(nx - 1, j + 1)); }
    c.hasSea = sea && pb.seaLevel > -1e8f;
    dev.destroyBuffer(c.vb); dev.destroyBuffer(c.ib);
    gfx::BufferDesc vb; vb.type = gfx::BufferType::Vertex; vb.size = v.size() * sizeof(PV); vb.data = v.data(); vb.label = "planet";
    c.vb = dev.createBuffer(vb);
    gfx::BufferDesc ib; ib.type = gfx::BufferType::Index; ib.size = idx.size() * sizeof(uint32_t); ib.data = idx.data(); ib.label = "planet";
    c.ib = dev.createBuffer(ib);
    c.indexCount = uint32_t(idx.size());
    c.built = true;
    ++stats_.built;
}

void PlanetRenderer::updateHeights(int body, const std::vector<int16_t>& corners) {
    if (body < 0 || size_t(body) >= bodies_.size() || !bodies_[size_t(body)].surf || !dev_) return;
    PlanetBody& pb = world_.bodies[size_t(body)];
    if (corners.size() != pb.corners.size()) return;
    Body& b = bodies_[size_t(body)];
    const int N = pb.faceSize;
    PlanetSurface::Rect rect[6];
    bool any = false;
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= N; ++j)
            for (int i = 0; i <= N; ++i) {
                const size_t k = size_t((f * (N + 1) + j) * (N + 1) + i);
                if (corners[k] == pb.corners[k]) continue;
                PlanetSurface::Rect& r = rect[f];
                if (r.x1 < r.x0) r = {i, j, i, j};
                else { r.x0 = std::min(r.x0, i); r.y0 = std::min(r.y0, j); r.x1 = std::max(r.x1, i); r.y1 = std::max(r.y1, j); }
                any = true;
            }
    if (!any) return;
    if(b.caveCutEpoch)throw std::logic_error("Retire planetary cave cut before height edit");
    if(!b.snowLeaves.empty())snowFineDirty_=true;
    ++caveSurfaceRevision_;
    b.editedSinceLoad=true;
    pb.corners = corners;
    // seams: a changed corner on a face edge changes its duplicates on the neighbour faces too
    spatial::CubeSphere cs(N);
    PlanetSurface::Rect grown[6];
    for (int f = 0; f < 6; ++f) grown[f] = rect[f];
    for (int f = 0; f < 6; ++f) {
        const PlanetSurface::Rect r = rect[f];
        if (r.x1 < r.x0) continue;
        for (int j = r.y0; j <= r.y1; ++j)
            for (int i = r.x0; i <= r.x1; ++i) {
                if (i != 0 && j != 0 && i != N && j != N) continue;
                int dup[3];
                const int cnt = cs.cornerDuplicates(f, i, j, dup);
                for (int d = 0; d < cnt; ++d) {
                    const int g = dup[d] / ((N + 1) * (N + 1)), jj = (dup[d] % ((N + 1) * (N + 1))) / (N + 1), ii = dup[d] % (N + 1);
                    PlanetSurface::Rect& q = grown[g];
                    if (q.x1 < q.x0) q = {ii, jj, ii, jj};
                    else { q.x0 = std::min(q.x0, ii); q.y0 = std::min(q.y0, jj); q.x1 = std::max(q.x1, ii); q.y1 = std::max(q.y1, jj); }
                }
            }
    }
    b.surf->updateHeights(pb, grown);
    const int K = b.surf->detailScale();
    if (K) {
        // the synthesised detail follows the corners (explicit detail is edited on its own: updateDetail)
        if (pb.detail.empty() || pb.detailK <= 0) {
            // Catmull-Rom reads one corner past the seam: neighbour faces whose edge strip is within reach
            for (int f = 0; f < 6; ++f) {
                PlanetSurface::Rect r = grown[f];
                if (r.x1 < r.x0) continue;
                r.x0 -= 2; r.y0 -= 2; r.x1 += 2; r.y1 += 2;
                grown[f] = r;
            }
            b.surf->resynthDetail(pb, grown);
            PlanetSurface::Rect gr[6];
            const int m = 2 * K + 2;
            for (int f = 0; f < 6; ++f) if (grown[f].x1 >= grown[f].x0) gr[f] = {grown[f].x0 * K - m, grown[f].y0 * K - m, grown[f].x1 * K + m, grown[f].y1 * K + m};
            for (int f = 0; f < 6; ++f) if (gr[f].x1 >= gr[f].x0) fillAtlas(b, f, gr[f].x0, gr[f].y0, gr[f].x1, gr[f].y1);
            uploadAtlas(b);
            freeChunksOver(b, gr, 1);
        }
        return;
    }
    // chunks over the changed corners (+1 for normals) rebuild on demand; their bounds are refreshed
    freeChunksOver(b, grown, 1);
}

void PlanetRenderer::freeChunksOver(Body& b, const PlanetSurface::Rect (&gr)[6], int margin) {
    for (auto& c : b.chunks) {
        const PlanetSurface::Rect& r = gr[c.face];
        if (r.x1 < r.x0) continue;
        if (c.x0 > r.x1 + margin || c.y0 > r.y1 + margin || c.x0 + c.size < r.x0 - margin || c.y0 + c.size < r.y0 - margin) continue;
        if (dev_) freeChunk(*dev_, c);
        computeBounds(b, c);
    }
}

bool PlanetRenderer::updateDetail(int body, const std::vector<int16_t>& detail) {
    if (body < 0 || size_t(body) >= bodies_.size() || !bodies_[size_t(body)].surf || !dev_) return false;
    PlanetBody& pb = world_.bodies[size_t(body)];
    Body& b = bodies_[size_t(body)];
    const int K = b.surf->detailScale();
    if (!K || pb.detailK != K || detail.size() != size_t(6) * size_t(b.surf->gridSize() + 1) * size_t(b.surf->gridSize() + 1)) return false;
    if(pb.detail==detail)return true;
    if(b.caveCutEpoch||!b.snowLeaves.empty())throw std::logic_error("Retire planetary physical surface before detail edit");
    ++caveSurfaceRevision_;
    b.editedSinceLoad=true;
    pb.detail = detail;
    PlanetSurface::Rect gr[6];
    if (!b.surf->updateDetail(detail, gr)) return true;
    for (int f = 0; f < 6; ++f) if (gr[f].x1 >= gr[f].x0) fillAtlas(b, f, gr[f].x0 - 1, gr[f].y0 - 1, gr[f].x1 + 1, gr[f].y1 + 1);
    uploadAtlas(b);
    freeChunksOver(b, gr, 1);
    return true;
}

// ------------------------------------------------------------------ detail

int PlanetRenderer::detailScaleFor(const PlanetBody& pb) const {
    const bool smooth = pb.style == 1 || (pb.style < 0 && (look_.smooth || !pb.detail.empty()));
    if (!smooth || pb.faceSize <= 0) return 0;
    int want = pb.detailScale > 0 ? pb.detailScale : !pb.detail.empty() ? pb.detailK : look_.detailScale;
    want = std::clamp(want, 1, 16);
    bool low = false;
    if (const char* e = std::getenv("AIVERSE_TERRAIN")) low = std::string(e) == "low";
    else if (dev_) low = Renderer3D::defaultMaterialQualityFor(*dev_, platform::isTouchDevice()) == MaterialQuality::Low;
    if (low) want = std::min(want, 2);
    // budget: samples of one body (CPU ~32 B each + one atlas texel); the atlas side stays under the texture limit
    const size_t cap = platform::isTouchDevice() ? size_t(600000) : size_t(2400000);
    const int maxSide = platform::isTouchDevice() ? 2048 : 4096;
    auto fits = [&](int k) { const size_t M = size_t(pb.faceSize) * size_t(k); return 6 * (M + 1) * (M + 1) <= cap && int(3 * (M + 1)) <= maxSide; };
    while (want > 1 && !fits(want)) want /= 2;
    return fits(want) ? want : 0;
}

void PlanetRenderer::setupDetail(const PlanetBody& pb, Body& b) {
    const int k = detailScaleFor(pb);
    if (!k) return;
    PlanetDetailParams p;
    p.k = k;
    p.roughness = pb.roughness >= 0 ? pb.roughness : look_.roughness * 1.5f;
    p.craters = pb.craters >= 0 ? pb.craters : pb.kind == PlanetBody::Kind::Moon ? 0.6f : 0.0f;
    const uint32_t h = fnv1a32(pb.id);
    p.seed = h | 1u;
    const auto t0 = std::chrono::steady_clock::now();
    b.surf->initDetail(pb, p);
    if (!b.surf->detailScale()) return;
    const int G = b.surf->gridSize();
    b.atlasW = 3 * (G + 1); b.atlasH = 2 * (G + 1);
    b.detailPx.assign(size_t(b.atlasW) * size_t(b.atlasH) * 4, 0);
    for (int f = 0; f < 6; ++f) fillAtlas(b, f, 0, 0, G, G);
    if (dev_) {
        gfx::TextureDesc td; td.width = b.atlasW; td.height = b.atlasH; td.filter = gfx::Filter::Linear;
        td.data = b.detailPx.data(); td.label = "planet detail normals";
        b.detailTex = dev_->createTexture(td);
    }
    stats_.buildMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (std::getenv("AIVERSE_TERRAIN_STATS"))
        std::fprintf(stderr, "[terrain] planet '%s' detail k=%d (%s) samples=%zu atlas %dx%d in %.0f ms\n", pb.id.c_str(), k,
                     pb.detail.empty() ? "synthesised" : pb.detailK == k ? "explicit" : "explicit, resampled",
                     size_t(6) * size_t(G + 1) * size_t(G + 1), b.atlasW, b.atlasH,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

void PlanetRenderer::fillAtlas(Body& b, int face, int i0, int j0, int i1, int j1) {
    const PlanetSurface& s = *b.surf;
    const int G = s.gridSize();
    if (b.detailPx.empty()) return;
    i0 = std::max(i0, 0); j0 = std::max(j0, 0); i1 = std::min(i1, G); j1 = std::min(j1, G);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const float3 n = s.gridNormal(face, i, j);
            uint8_t* px = &b.detailPx[(size_t((face / 3) * (G + 1) + j) * size_t(b.atlasW) + size_t((face % 3) * (G + 1) + i)) * 4];
            px[0] = uint8_t(std::clamp(n.x * 127.5f + 127.5f, 0.0f, 255.0f));
            px[1] = uint8_t(std::clamp(n.y * 127.5f + 127.5f, 0.0f, 255.0f));
            px[2] = uint8_t(std::clamp(n.z * 127.5f + 127.5f, 0.0f, 255.0f));
            px[3] = uint8_t(s.gridCavity(face, i, j) * 255.0f + 0.5f);
        }
}

void PlanetRenderer::uploadAtlas(Body& b) {
    if (!dev_ || !b.detailTex.valid() || b.detailPx.empty()) return;
    dev_->updateTexture(b.detailTex, 0, 0, b.atlasW, b.atlasH, b.detailPx.data(), b.atlasW * 4);
}

// Colour / splat of a detail sample: bilinear between the corner colours of its cell.
float3 PlanetRenderer::sampleColor(const PlanetBody& pb, const PlanetSurface& s, int face, int i, int j, uint32_t& splat) const {
    const int K = s.detailScale(), N = s.faceSize();
    const int X = std::min(i / K, N - 1), Y = std::min(j / K, N - 1);
    const float fx = float(i - X * K) / float(K), fy = float(j - Y * K) / float(K);
    float3 col{};
    float w4[4] = {0, 0, 0, 0};
    for (int q = 0; q < 4; ++q) {
        const float w = ((q & 1) ? fx : 1 - fx) * ((q >> 1) ? fy : 1 - fy);
        if (w <= 0) continue;
        uint32_t sp = 0;
        col += cornerColor(pb, s, face, X + (q & 1), Y + (q >> 1), sp) * w;
        for (int l = 0; l < 4; ++l) w4[l] += float((sp >> (8 * l)) & 255u) * w;
    }
    splat = 0;
    for (int l = 0; l < 4; ++l) splat |= uint32_t(std::clamp(w4[l] + 0.5f, 0.0f, 255.0f)) << (8 * l);
    return col;
}

void PlanetRenderer::updateFlags(int body, const std::vector<uint8_t>& flags) {
    if (body < 0 || size_t(body) >= bodies_.size() || !bodies_[size_t(body)].surf || !dev_) return;
    PlanetBody& pb = world_.bodies[size_t(body)];
    if (flags == pb.flags) return;
    Body& b = bodies_[size_t(body)];
    if(b.caveCutEpoch)throw std::logic_error("Retire planetary cave cut before flag edit");
    if(!b.snowLeaves.empty())snowFineDirty_=true;
    ++caveSurfaceRevision_;
    b.editedSinceLoad=true;
    const int K = b.surf->detailScale(), N = pb.faceSize;
    if (K && flags.size() == pb.flags.size()) { // detail: only around the changed cells (fine noise follows the cell kinds)
        PlanetSurface::Rect rect[6];
        for (int f = 0; f < 6; ++f)
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x) {
                    const size_t i = (size_t(f) * size_t(N) + size_t(y)) * size_t(N) + size_t(x);
                    if (flags[i] == pb.flags[i]) continue;
                    PlanetSurface::Rect& r = rect[f];   // corners of the cell
                    if (r.x1 < r.x0) r = {x, y, x + 1, y + 1};
                    else { r.x0 = std::min(r.x0, x); r.y0 = std::min(r.y0, y); r.x1 = std::max(r.x1, x + 1); r.y1 = std::max(r.y1, y + 1); }
                }
        pb.flags = flags;
        b.surf->setFlags(flags);
        PlanetSurface::Rect gr[6];
        for (int f = 0; f < 6; ++f) if (rect[f].x1 >= rect[f].x0) gr[f] = {rect[f].x0 * K - 1, rect[f].y0 * K - 1, rect[f].x1 * K + 1, rect[f].y1 * K + 1};
        if (pb.detail.empty()) {
            b.surf->resynthDetail(pb, rect);
            for (int f = 0; f < 6; ++f) if (gr[f].x1 >= gr[f].x0) { const int m = 2 * K + 2; gr[f] = {gr[f].x0 - m, gr[f].y0 - m, gr[f].x1 + m, gr[f].y1 + m}; }
            for (int f = 0; f < 6; ++f) if (gr[f].x1 >= gr[f].x0) fillAtlas(b, f, gr[f].x0, gr[f].y0, gr[f].x1, gr[f].y1);
            uploadAtlas(b);
        }
        freeChunksOver(b, gr, K + 1);   // colours / splat of the cells (+ seams: neighbours rebuild through their own rects)
        // seam cells: the neighbour faces' chunks along the shared edges take the new colours too
        for (int f = 0; f < 6; ++f) if (rect[f].x1 >= rect[f].x0 && (rect[f].x0 == 0 || rect[f].y0 == 0 || rect[f].x1 == N || rect[f].y1 == N)) {
            for (auto& c : b.chunks) if (c.face != f) { freeChunk(*dev_, c); }
            break;
        }
        return;
    }
    pb.flags = flags;
    b.surf->init(pb);   // flags live in the surface (cheap compared to the mesh rebuild)
    for (auto& c : b.chunks) freeChunk(*dev_, c);
}

void PlanetRenderer::setVision(int body, const std::vector<uint8_t>* field, const FogLook& look) {
    if (body < 0 || size_t(body) >= bodies_.size() || !bodies_[size_t(body)].surf || !dev_) return;
    Body& b = bodies_[size_t(body)];
    b.fogLook = look;
    const int N = b.surf->faceSize();
    if (!field || field->size() != size_t(6 * N * N) || !look.show) { b.fog = false; return; }
    const int W = 3 * N, H = 2 * N;
    if (!b.vision.valid()) {
        gfx::TextureDesc td; td.width = W; td.height = H; td.format = gfx::PixelFormat::R8; td.filter = gfx::Filter::Linear; td.label = "planet vision";
        b.vision = dev_->createTexture(td);
    }
    b.visionPx.resize(size_t(W * H));
    for (int f = 0; f < 6; ++f)
        for (int y = 0; y < N; ++y)
            std::memcpy(&b.visionPx[size_t((f / 3 * N + y) * W + f % 3 * N)], &(*field)[size_t((f * N + y) * N)], size_t(N));
    dev_->updateTexture(b.vision, 0, 0, W, H, b.visionPx.data(), W);
    b.fog = true;
}

int PlanetRenderer::tierFor(const Renderer3D& r) const {
    if (!look_.materials()) return 0;
    if (const char* e = std::getenv("AIVERSE_TERRAIN")) { std::string v = e; return v == "low" ? 0 : 1; }
    auto tier = [](MaterialQuality q) { return q == MaterialQuality::Low ? 0 : 1; };
    static const int deviceTier = dev_ ? tier(Renderer3D::defaultMaterialQualityFor(*dev_, platform::isTouchDevice())) : 1;
    return std::min(tier(r.materialQuality()), deviceTier);
}

gfx::PipelineHandle PlanetRenderer::terrainPipe(gfx::Device& dev, int tier, bool ocean, bool detail) {
    const int dt = detail && !ocean ? 1 : 0;   // the ocean never reads the detail
    for (; tier >= 0; --tier) {
        if (pipes_[tier][dt][ocean].valid()) return pipes_[tier][dt][ocean];
        if (shaderFailed_[tier][dt]) continue;
        if (!shaders_[tier][dt].valid()) {
            std::string def = "#define PLANET_TIER " + std::to_string(tier) + "\n";
            def += dt ? "#define PLANET_DETAIL 1\n" : "#define PLANET_DETAIL 0\n";
            const std::string vs = def + shaders::kPlanetVS, fs = def + shaders::kPlanetFS, msl = def + shaders::kPlanetMSL;
            gfx::ShaderDesc sd;
            sd.glslVertex = vs.c_str(); sd.glslFragment = fs.c_str(); sd.msl = msl.c_str();
            sd.uniformSlots = 3; sd.textureSlots = 14; sd.label = dt ? "planet detail" : "planet";
            shaders_[tier][dt] = dev.createShader(sd);
            if (!shaders_[tier][dt].valid()) {
                std::fprintf(stderr, "[planet] tier %d%s shader: %s\n", tier, dt ? " detail" : "", dev.lastError().c_str());
                shaderFailed_[tier][dt] = true;
                continue;
            }
        }
        gfx::PipelineDesc p;
        p.shader = shaders_[tier][dt];
        p.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
        p.attrs[1] = {1, gfx::VertexFormat::Float3, 12};
        p.attrs[2] = {2, gfx::VertexFormat::UByte4N, 24};
        p.attrs[3] = {3, gfx::VertexFormat::Float3, 28};
        p.attrs[4] = {4, gfx::VertexFormat::Float2, 40};
        p.attrs[5] = {5, gfx::VertexFormat::UByte4N, 48};
        p.attrs[6] = {6, gfx::VertexFormat::Float2, 52};
        p.attrCount = dt ? 7 : 6; p.stride = sizeof(PV);
        p.indexType = gfx::IndexType::UInt32;
        if (ocean) { p.blend = gfx::BlendMode::Alpha; p.depthWrite = false; }
        p.label = ocean ? "planet ocean" : dt ? "planet detail" : "planet";
        pipes_[tier][dt][ocean] = dev.createPipeline(p);
        if (pipes_[tier][dt][ocean].valid()) return pipes_[tier][dt][ocean];
        shaderFailed_[tier][dt] = true;
    }
    return {};
}

gfx::PipelineHandle PlanetRenderer::terrainAoReplayPipe(gfx::Device& dev,int tier,bool detail){
    if(tier<0||tier>=3||!dev.supportsExactDepthReplay())return {};
    const int dt=detail?1:0;
    auto& pipe=aoReplayPipes_[tier][dt];auto& shader=aoReplayShaders_[tier][dt];
    if(pipe.valid()||aoReplayFailed_[tier][dt])return pipe;
    const std::string def="#define PLANET_AO_REPLAY 1\n#define PLANET_TIER "+std::to_string(tier)+
        "\n#define PLANET_DETAIL "+std::to_string(dt)+"\n";
    const auto vs=def+shaders::kPlanetVS,fs=def+shaders::kPlanetFS,msl=def+shaders::kPlanetMSL;
    gfx::ShaderDesc sd{};sd.glslVertex=vs.c_str();sd.glslFragment=fs.c_str();sd.msl=msl.c_str();
    sd.uniformSlots=3;sd.textureSlots=14;sd.linearTarget=true;sd.label="planet exact AO diffuse";
    shader=dev.createShader(sd);
    if(shader.valid()){
        gfx::PipelineDesc p{};p.shader=shader;
        p.attrs[0]={0,gfx::VertexFormat::Float3,0};p.attrs[1]={1,gfx::VertexFormat::Float3,12};
        p.attrs[2]={2,gfx::VertexFormat::UByte4N,24};p.attrs[3]={3,gfx::VertexFormat::Float3,28};
        p.attrs[4]={4,gfx::VertexFormat::Float2,40};p.attrs[5]={5,gfx::VertexFormat::UByte4N,48};
        p.attrs[6]={6,gfx::VertexFormat::Float2,52};p.attrCount=dt?7:6;p.stride=sizeof(PV);
        p.indexType=gfx::IndexType::UInt32;p.depthTest=true;p.depthWrite=false;p.depthEqualOnly=true;
        p.colorAttachmentCount=3;
        p.colorFormat=p.additionalColorFormats[0]=p.additionalColorFormats[1]=gfx::PixelFormat::RGBA16F;
        p.label="planet exact AO diffuse replay";
        pipe=dev.createPipeline(p);
    }
    if(!pipe.valid()){
        std::fprintf(stderr,"[planet hybrid-ao] replay shader/pipeline: %s\n",dev.lastError().c_str());
        aoReplayFailed_[tier][dt]=true;
    }
    return pipe;
}

bool PlanetRenderer::completeHybridAoCoverage(uint32_t primitiveBudget,uint32_t triangleBudget,bool requireResident)const{
    // Initial bounded domain: one actual dry, non-vegetated surface body,
    // no cave-cut replacement. Other bodies/atmosphere/ocean remain on
    // the legacy CDLOD path. This is full geometry, not a local proxy.
    if(!dev_||!dev_->gpuHealthy()||!dev_->supportsExactDepthReplay()||
       world_.bodies.size()!=1||bodies_.size()!=1||!primitiveBudget||primitiveBudget>1024||
       !triangleBudget||triangleBudget>4000000)return false;
    const auto& pb=world_.bodies[0];const auto& b=bodies_[0];
    if(!pb.surface()||!b.surf||b.caveCutEpoch||pb.floraDensity!=0||pb.seaLevel> -1e8f||
       pb.atmosphere||!std::isfinite(pb.radius)||pb.radius<=0||pb.radius>100000.f)return false;
    const int G=b.surf->gridSize();
    if(G<=0||G>512||(G>kGrid&&(G&(G-1))))return false;
    uint64_t area[6]{},triangles=0;uint32_t leaves=0;
    for(const auto& c:b.chunks){
        if(c.child>=0)continue;
        if(c.face<0||c.face>=6||c.level!=0||c.x0<0||c.y0<0||
           c.x0>=G||c.y0>=G||c.size<=0||c.size>kGrid||c.caveCut||c.caveDescendant)return false;
        const int nx=std::min(c.size,G-c.x0),ny=std::min(c.size,G-c.y0);
        area[c.face]+=uint64_t(nx)*ny;
        // Exact finest grid including the existing visual skirts.
        const uint64_t count=2ull*nx*ny+4ull*(nx+ny);
        if(++leaves>primitiveBudget||(triangles+=count)>triangleBudget)return false;
        if(requireResident&&(!c.built||!c.vb.valid()||!c.ib.valid()||c.indexCount!=count*3))return false;
    }
    for(auto count:area)if(count!=uint64_t(G)*G)return false;
    return leaves!=0;
}
bool PlanetRenderer::prepareHybridAoCoverage(uint32_t primitiveBudget,uint32_t triangleBudget){
    if(!completeHybridAoCoverage(primitiveBudget,triangleBudget,false))return false;
    auto& b=bodies_[0];int uploads=24;
    for(auto& c:b.chunks){
        if(c.child>=0||(c.built&&c.vb.valid()&&c.ib.valid()))continue;
        if(uploads--<=0)break;
        buildChunk(*dev_,world_.bodies[0],b,c);
        if(!c.vb.valid()||!c.ib.valid())return false;
    }
    return completeHybridAoCoverage(primitiveBudget,triangleBudget,true);
}

void PlanetRenderer::initSpace(gfx::Device& dev) {
    if (!skyShader_.valid()) {
        gfx::ShaderDesc sd; sd.glslVertex = shaders::kSkyVS; sd.glslFragment = shaders::kSkyFS; sd.msl = shaders::kSkyMSL;
        sd.uniformSlots = 1; sd.label = "planet sky";
        skyShader_ = dev.createShader(sd);
        if (skyShader_.valid()) {
            // one unused attribute over the bound sphere buffer: Metal wants a valid vertex layout (stride > 0)
            gfx::PipelineDesc p; p.shader = skyShader_; p.attrs[0] = {0, gfx::VertexFormat::Float3, 0}; p.attrCount = 1;
            p.stride = sizeof(MeshVertex); p.indexType = gfx::IndexType::None;
            p.cull = gfx::CullMode::None; p.depthWrite = false; p.label = "planet sky";
            skyPipe_ = dev.createPipeline(p);
        } else std::fprintf(stderr, "[planet] sky shader: %s\n", dev.lastError().c_str());
    }
    if (!atmoShader_.valid()) {
        gfx::ShaderDesc sd; sd.glslVertex = shaders::kAtmoVS; sd.glslFragment = shaders::kAtmoFS; sd.msl = shaders::kAtmoMSL;
        sd.uniformSlots = 2; sd.label = "planet atmosphere";
        atmoShader_ = dev.createShader(sd);
        if (atmoShader_.valid()) {
            gfx::PipelineDesc p; p.shader = atmoShader_;
            p.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            p.attrCount = 1; p.stride = sizeof(MeshVertex); p.indexType = gfx::IndexType::UInt32;
            p.cull = gfx::CullMode::Front;   // back faces of the shell: also works from inside the atmosphere
            p.blend = gfx::BlendMode::Additive; p.depthWrite = false; p.depthTest = false; p.label = "planet atmosphere";
            atmoPipe_ = dev.createPipeline(p);
        } else std::fprintf(stderr, "[planet] atmosphere shader: %s\n", dev.lastError().c_str());
    }
}

void PlanetRenderer::draw(Renderer3D& r, const render::SphereViewFrame& fr, double seconds, int lightBody, float planetBlend,
                          const std::vector<lib::nereid::SwellFrame>& swells) {
    const auto amplitude = [&](size_t body) {
        return body < swells.size() ? swells[body].amplitude : 0.f;
    };
    if (!dev_ || world_.empty() || snowFineDirty_) return;
    gfx::Device& dev = *dev_;
    const auto t0 = std::chrono::steady_clock::now();
    if (!texturesLoaded_) {
        texturesLoaded_ = true;
        auto load = [&](const std::string& p) { return p.empty() ? TextureRef{} : textures_.resolve(p, false, base_, true); };
        for (size_t i = 0; i < look_.layers.size() && i < 4; ++i) layerTex_[i] = load(look_.layers[i].texture);
        cliffTex_ = load(look_.cliffTexture);
    }
    initSpace(dev);
    stats_.drawn = stats_.culledFrustum = stats_.culledHorizon = 0;
    stats_.triangles = 0;
    stats_.chunks = 0;
    const int built0 = stats_.built;
    // view-world positions of the bodies
    std::vector<float3> centers(world_.bodies.size());
    for (size_t i = 0; i < world_.bodies.size(); ++i) centers[i] = fr.toView(world_.center(int(i), seconds));
    const int star = world_.starOf(lightBody);
    const float3 eye = r.camera().eye();
    // the star lights the focused body: Renderer3D's sun (shadows, models) points to it
    float3 sunDirFocus = normalize(float3{0.55f, 1.0f, 0.35f});
    if (star >= 0 && lightBody >= 0 && lightBody != star) sunDirFocus = normalize(centers[size_t(star)] - centers[size_t(lightBody)]);
    r.lighting.sunDir = sunDirFocus;
    r.lighting.fogDensity = 0;   // distance fog would grey out the planet from orbit; the shader has its own haze
    if (star >= 0) r.lighting.sunColor = lerp(r.lighting.sunColor, world_.bodies[size_t(star)].color, 0.35f);
    // Shared side-plane frustum normalized for body/chunk sphere radii.
    const auto frustum=::aiverse::view::SideFrustum::fromViewProjection(
        r.viewProj(),true);
    const mat4 rot = [&] { mat4 m = fr.matrix(); m.at(0, 3) = m.at(1, 3) = m.at(2, 3) = 0; return m; }();
    const float pxScale = float(std::max(r.sceneHeight(), 1)) / (2.0f * std::tan(r.camera().fovY * 0.5f));

    struct Item { const Chunk* c; float morphStart, morphEnd; int body; const SnowLeaf* snow=nullptr; };
    auto items = std::make_shared<std::vector<Item>>();
    struct BodyDraw { int body; float3 center; float sea; bool fog; };
    auto bodyDraws = std::make_shared<std::vector<BodyDraw>>();
    struct Sphere { float3 center; float radius; float4 color; bool emissive; };
    std::vector<Sphere> spheres;
    int buildBudget = 24;   // lazily built chunks per frame (first frames / fast zoom), coarse parents stand in
    const bool wantsAo=r.wantsAutomaticOpaqueAoGeometry();
    const bool exactAo=wantsAo&&lightBody==0&&planetBlend<0.5f&&
        completeHybridAoCoverage(1024,4000000,true)&&!bodies_[0].fog;
    if(wantsAo&&!exactAo)r.rejectAutomaticOpaqueAoSource();

    for (size_t bi = 0; bi < world_.bodies.size(); ++bi) {
        const PlanetBody& pb = world_.bodies[bi];
        const float3 C = centers[bi];
        const float camD = length(eye - C);
        const float projR = pb.radius / std::max(camD, 1.0f) * pxScale;   // body radius in pixels
        Body& b = bodies_[bi];
        if (!exactAo&&b.snowLeaves.empty()&&!frustum.visibleSphere(C, std::max(pb.radius * 1.2f + 2, pb.radius + pb.seaLevel + amplitude(bi)))) continue;
        if (pb.star()) { spheres.push_back({C, pb.radius, {pb.color.x * 1.6f, pb.color.y * 1.6f, pb.color.z * 1.5f, 1}, true}); continue; }
        if(!b.snowLeaves.empty()){
            bodyDraws->push_back({int(bi),C,pb.radius+pb.seaLevel,b.fog});
            stats_.chunks+=int(b.snowLeaves.size());
            const float sea=pb.seaLevel>-1e8f?pb.radius+pb.seaLevel:0.f;
            for(const auto& leaf:b.snowLeaves){
                // No coarse parent/sphere/horizon fallback. Exact leaf
                // frustum bounds also enclose the projected ocean mesh.
                const bool water=sea>0.f&&leaf.minR<sea+amplitude(bi)+1.2f;
                const float extra=water?std::max(std::abs(sea-leaf.minR),std::abs(sea-leaf.maxR))+amplitude(bi):0.f;
                if(!exactAo&&!frustum.visibleSphere(C+rot.transformDir(leaf.center),leaf.boundR+extra)){
                    ++stats_.culledFrustum;continue;
                }
                items->push_back({nullptr,1e9f,2e9f,int(bi),&leaf});
                ++stats_.drawn;stats_.triangles+=leaf.indexCount/3;
            }
            continue;
        }
        if (!b.surf || (!exactAo&&projR < 3.0f&&!b.caveCutEpoch)) { // a few pixels: a plain sphere is enough
            spheres.push_back({C, pb.radius, {0.5f, 0.55f, 0.5f, 1}, false});
            continue;
        }
        stats_.chunks += int(b.chunks.size());
        bodyDraws->push_back({int(bi), C, pb.radius + pb.seaLevel, b.fog});
        if(exactAo){
            // Exact source is the very same visible terrain buffers. Never
            // omit a leaf due to horizon/frustum or apply a shader morph.
            for(auto& c:b.chunks)if(c.child<0){
                items->push_back({&c,1e9f,2e9f,int(bi)});
                ++stats_.drawn;stats_.triangles+=c.indexCount/3;
            }
            continue;
        }
        // eye in body-local coordinates (rotation of the frame)
        const float3 eyeL = fr.dirToWorld(eye - C);
        const float occR = pb.radius + std::min(b.surf->minHeight(), 0.0f) - 1.0f;
        const auto horizon=::aiverse::view::SphericalHorizon::fromLocalCamera(
            eyeL,occR);
        // CDLOD selection: leaf range lodRange, doubling per level. SPATIUM
        // owns the depth-first walk (face roots 0..5, last pushed first;
        // children pushed 0..3); the planet keeps its chunk tree and tests.
        static constexpr std::array<int,6> faceRoots{0,1,2,3,4,5};
        ::aiverse::spatial::refineQuadtreeDepthFirst<int>(faceRoots,
            [&](const int& ci,std::size_t,std::array<int,4>& children) {
            using ::aiverse::spatial::QuadRefine;
            Chunk& c = b.chunks[size_t(ci)];
            // Generic View geometry bounds now own spherical horizon math;
            // the planet module still owns its own local frame and LOD tree.
            const float seaRadius=pb.seaLevel>-1e8f?pb.radius+pb.seaLevel+amplitude(bi):0.f;
            const bool mayHaveSea=seaRadius>0.f&&c.minR<seaRadius+1.2f;
            const float outer=mayHaveSea?std::max(c.maxR,seaRadius):c.maxR;
            const float bounds=c.boundR+(mayHaveSea?std::max(0.f,seaRadius-c.minR):0.f);
            if(horizon.hidden(c.dir,c.cosAngle,outer)) {
                ++stats_.culledHorizon;return QuadRefine::Cull;
            }
            const float3 cv = C + rot.transformDir(c.center);
            if (!frustum.visibleSphere(cv, bounds)) { ++stats_.culledFrustum; return QuadRefine::Cull; }
            const float d = std::max(length(cv - eye) - c.boundR, 0.0f);
            // detail grids: leaves are 16 samples (16 / k cells); 1.5 / k keeps triangles ~1.5x smaller on screen
            const float range = options.lodRange * float(1 << c.level) * (b.surf->detailScale() ? 1.5f / float(b.surf->detailScale()) : 1.0f);
            const bool split = c.child >= 0 && (c.caveDescendant||d < range);
            if (split) {
                bool ready = true;
                for (int k = 0; k < 4; ++k) if (!b.chunks[size_t(c.child + k)].built) ready = false;
                if (!ready && buildBudget > 0) {
                    for (int k = 0; k < 4; ++k) { Chunk& ch = b.chunks[size_t(c.child + k)]; if (!ch.built) { buildChunk(dev, pb, b, ch); --buildBudget; } }
                    ready = true;
                }
                if (ready||c.caveDescendant) { for (int k = 0; k < 4; ++k) children[size_t(k)] = c.child + k; return QuadRefine::Split; }
            }
            if (!c.built) buildChunk(dev, pb, b, c);
            // morph towards the parent level over the last quarter of this level's range
            const float end = range * 2.0f, start = end * 0.75f;
            items->push_back({&c, !c.caveCut&&c.level + 1 < b.levels ? start : 1e9f, !c.caveCut&&c.level + 1 < b.levels ? end : 2e9f, int(bi)});
            ++stats_.drawn;
            stats_.triangles += (c.caveCut?c.caveIndices:c.indexCount) / 3;
            return QuadRefine::Select;
        });
    }
    const int tier = tierFor(r);
    gfx::PipelineHandle pipe = terrainPipe(dev, tier, false), ocean = terrainPipe(dev, tier, true);
    gfx::PipelineHandle pipeDetail;
    for (auto& b : bodies_) if (b.surf && b.surf->detailScale() && b.detailTex.valid()) { pipeDetail = terrainPipe(dev, tier, false, true); break; }
    // ---- uniforms per body
    PU0 base{};
    base.opts[0] = 0.05f;
    base.opts[1] = tier >= 1 && look_.materials() ? 1.0f : 0.0f;
    for (int i = 0; i < 4; ++i) {
        const TerrainLook::Layer* L = i < int(look_.layers.size()) ? &look_.layers[size_t(i)] : nullptr;
        base.scale[i] = L ? L->scale : 4.0f;
        put(base.tint[i], L ? L->tint : float3{1, 1, 1}, 1);
    }
    put(base.cliff, {look_.cliffScale, look_.splatStrength, cliffTex_.valid() ? look_.slopeStart : 2.0f}, cliffTex_.valid() ? look_.slopeEnd : 3.0f);
    put(base.cliffTint, look_.cliffTint, 1);
    // detail: cavity, and rock colour on steep slopes where no cliff texture is drawn (Low tier, no cliff texture)
    const bool cliffDrawn = tier >= 1 && look_.materials() && cliffTex_.valid();
    put(base.detail, {0.8f, cliffDrawn ? 0.0f : 1.0f, look_.slopeStart}, look_.slopeEnd);
    put(base.rock, look_.rockColor, 0);
    base.water[0] = look_.waterColor.x; base.water[1] = look_.waterColor.y; base.water[2] = look_.waterColor.z; base.water[3] = look_.waterColor.w;
    const bool shadows = r.shadowQuality() != ShadowQuality::Off && planetBlend < 0.5f;
    struct BodyU { PU0 u; int body; BakedLighting::Page page; };
    auto bodyU = std::make_shared<std::vector<BodyU>>();
    for (auto& bd : *bodyDraws) {
        const PlanetBody& pb = world_.bodies[size_t(bd.body)];
        const Body& b = bodies_[size_t(bd.body)];
        PU0 u = base;
        // The rock.xyz detail tint is unused on this explicitly no-detail
        // physical path. Its w enables the optical proxy; no uniform ABI change.
        if(!b.snowLeaves.empty())put(u.rock,{render::macro::snowOpticalTintR,
            render::macro::snowOpticalTintG,render::macro::snowOpticalTintB},1);
        std::memcpy(u.model, rot.m, sizeof u.model);
        put(u.body, bd.center, pb.radius);
        u.morph[2] = bd.sea;
        if (size_t(bd.body) < swells.size()) {
            const auto& wave = swells[size_t(bd.body)];
            put(u.wave, rot.transformDir({wave.x, wave.y, wave.z}), wave.phase);
            u.swell[0] = wave.amplitude;
        }
        const float3 L = star >= 0 && bd.body != star ? normalize(centers[size_t(star)] - bd.center) : sunDirFocus;
        put(u.sun, L, shadows && bd.body == lightBody ? 1.0f : 0.0f);
        // haze: atmosphere colour, thickness relative to the radius (none on airless moons)
        put(u.atmo, pb.atmosphere ? pb.atmoColor : float3{0, 0, 0}, 0.45f);   // w: ambient on the night side (gameplay stays readable)
        u.opts[3] = pb.atmosphere ? 0.6f / std::max(pb.radius * 6.0f, 1.0f) : 0.0f;
        if (bd.fog) {
            const FogLook& fl = b.fogLook;
            u.opts[2] = 1;
            u.fog[0] = fl.explored; u.fog[1] = fl.unexplored;
            u.fog[2] = float(3 * pb.faceSize); u.fog[3] = float(2 * pb.faceSize);
            put(u.fogColor, {fl.color[0], fl.color[1], fl.color[2]}, fl.style == FogLook::Cells || fl.style == FogLook::Grid ? 1.0f : 0.0f);
            u.fogStyle = view::packFogStyle(fl, view::fogStyleClock(), false);
        }
        BakedLighting::Page page{white_,white_};
        if (r.bakedActive() && !b.caveCutEpoch && !b.editedSinceLoad) {
            const auto& baked=*r.bakedLighting();
            if (const auto* region=baked.find("surface:planet/"+pb.id,1,mat4{})) {
                page=baked.pages()[region->page];
                if (!page.mask.valid()) page.mask=white_;
                std::copy_n(region->st,4,u.bakeST);
                u.bakeInfo[0]=float(baked.modeIndex());
                u.bakeInfo[1]=baked.data().rgbmRange*baked.data().intensity*baked.daylightScale(r.lighting);
            }
        }
        bodyU->push_back({u, bd.body, page});
    }
    // ---- terrain (opaque, before meshes and models)
    if (pipe.valid() && !items->empty()) {
        auto drawTerrain=[this,&r,items,bodyU](gfx::Device& d,gfx::PipelineHandle pipe,gfx::PipelineHandle pipeDetail) {
            d.setPipeline(pipe);
            bool detailBound = false;
            r.bindLitFrame();
            for (int i = 0; i < 4; ++i) d.setTexture(5 + i, layerTex_[i].valid() ? layerTex_[i].tex : white_);
            d.setTexture(13, cliffTex_.valid() ? cliffTex_.tex : gray_);
            int cur = -1;
            PU0 u{};
            for (auto& it : *items) {
                if (it.body != cur) {
                    cur = it.body;
                    BakedLighting::Page page{white_,white_};
                    for (const auto& bu : *bodyU) if (bu.body == cur) { u = bu.u; page = bu.page; }
                    d.setTexture(2, bodies_[size_t(cur)].vision.valid() ? bodies_[size_t(cur)].vision : white_);
                    const Body& bb = bodies_[size_t(cur)];
                    const bool det = pipeDetail.valid() && bb.surf && bb.surf->detailScale() && bb.detailTex.valid();
                    if (det != detailBound) {
                        d.setPipeline(det ? pipeDetail : pipe);
                        detailBound = det;
                        r.bindLitFrame();
                        for (int i = 0; i < 4; ++i) d.setTexture(5 + i, layerTex_[i].valid() ? layerTex_[i].tex : white_);
                        d.setTexture(13, cliffTex_.valid() ? cliffTex_.tex : gray_);
                        d.setTexture(2, bb.vision.valid() ? bb.vision : white_);
                    }
                    if (det) d.setTexture(3, bb.detailTex);
                    d.setTexture(4,page.lightmap);
                    d.setTexture(9,page.mask);
                }
                PU0 uu = u;
                if (u.bakeInfo[0]>0) {
                    const auto st=planetLightmapTransform(it.c->face);
                    uu.bakeST[0]*=st.x; uu.bakeST[1]*=st.y;
                    uu.bakeST[2]+=u.bakeST[0]*st.z; uu.bakeST[3]+=u.bakeST[1]*st.w;
                }
                // chunk-relative vertices: model = rotation * translate(chunk centre) + body centre
                const float3 cc = float3{u.body[0], u.body[1], u.body[2]};
                mat4 m;
                std::memcpy(m.m, u.model, sizeof m.m);
                const float3 off = it.snow?cc:cc + m.transformDir(it.c->center);
                m.at(0, 3) = off.x; m.at(1, 3) = off.y; m.at(2, 3) = off.z;
                std::memcpy(uu.model, m.m, sizeof uu.model);
                uu.morph[0] = it.morphStart; uu.morph[1] = it.morphEnd; uu.morph[3] = 0;
                d.setUniforms(0, &uu, sizeof uu);
                if(it.snow){
                    d.setVertexBuffer(it.snow->vb);d.setIndexBuffer(it.snow->ib);d.drawIndexed(it.snow->indexCount);
                }else if(it.c->caveCut){
                    if(it.c->caveIndices){d.setVertexBuffer(it.c->caveVb);d.setIndexBuffer(it.c->caveIb);d.drawIndexed(it.c->caveIndices);}
                }else{
                    d.setVertexBuffer(it.c->vb);d.setIndexBuffer(it.c->ib);d.drawIndexed(it.c->indexCount);
                }
            }
        };
        auto ordinary=[drawTerrain,pipe,pipeDetail](gfx::Device& d){drawTerrain(d,pipe,pipeDetail);};
        if(exactAo){
            std::vector<RtSourceItem> sources;sources.reserve(items->size());
            bool valid=pipe==pipes_[tier][0][false]&&bodyU->size()==1;
            const bool detail=bodies_[0].surf->detailScale()&&bodies_[0].detailTex.valid()&&pipeDetail.valid();
            if(detail&&pipeDetail!=pipes_[tier][1][false])valid=false;
            const auto replay=valid?terrainAoReplayPipe(dev,tier,false):gfx::PipelineHandle{};
            const auto replayDetail=valid&&detail?terrainAoReplayPipe(dev,tier,true):gfx::PipelineHandle{};
            valid=valid&&replay.valid()&&(!detail||replayDetail.valid());
            const uint64_t sourceRevision=caveSurfaceRevision_;
            for(const auto& it:*items){
                if(!valid)break;
                const auto& c=*it.c;gfx::BufferInfo info{};
                if(!dev.bufferInfo(c.vb,info)||info.logicalBytes%sizeof(PV)||
                   !info.logicalBytes||info.logicalBytes/sizeof(PV)>UINT32_MAX){valid=false;break;}
                RtSourceItem s{};s.owner=&c;s.ownerRevision=sourceRevision;
                s.primitive=(uint64_t(c.vb.id)<<32)|c.ib.id;
                s.geometry.vertexBuffer=c.vb;s.geometry.indexBuffer=c.ib;
                s.geometry.vertexStride=sizeof(PV);s.geometry.vertexCount=uint32_t(info.logicalBytes/sizeof(PV));
                s.geometry.indexCount=c.indexCount;s.geometry.opaque=true;s.mask=gfx::kAccelMaskOpaque;
                mat4 m=rot;const auto off=centers[0]+rot.transformDir(c.center);
                m.at(0,3)=off.x;m.at(1,3)=off.y;m.at(2,3)=off.z;
                std::memcpy(s.world,m.m,sizeof s.world);sources.push_back(s);
            }
            if(valid){
                r.drawCustomOpaqueAo(ordinary,sources,[this,drawTerrain,replay,replayDetail,sourceRevision](gfx::Device& d){
                    if(caveSurfaceRevision_!=sourceRevision)return false;
                    drawTerrain(d,replay,replayDetail);
                    return d.gpuHealthy();
                });
            }else{
                r.rejectAutomaticOpaqueAoSource();r.drawCustomOpaque(ordinary);
            }
        }else r.drawCustomOpaque(ordinary);
    }else if(wantsAo)r.rejectAutomaticOpaqueAoSource();
    // ---- space: sky first (behind), stars + far bodies as meshes, atmosphere + ocean blended
    const bool atmoTier = r.materialQuality() != MaterialQuality::Low && options.atmosphere;
    if (options.sky && skyPipe_.valid()) {
        SU0 su{};
        const float aspect = r.sceneHeight() > 0 ? float(r.sceneWidth()) / float(r.sceneHeight()) : 1.0f;
        Camera rc = r.camera();
        mat4 vpRot = rc.proj(aspect, dev.info().clipDepthZeroToOne) * rc.view();
        const mat4 inv = vpRot.inverse();
        std::memcpy(su.inv, inv.m, sizeof su.inv);
        put(su.eye, eye, 1.0f);
        const float3 sd = star >= 0 ? normalize(centers[size_t(star)] - eye) : sunDirFocus;
        const float sc = star >= 0 ? world_.bodies[size_t(star)].radius / std::max(length(centers[size_t(star)] - eye), 1.0f) : 0.02f;
        put(su.star, sd, std::clamp(2.0f / std::max(sc, 1e-4f), 8.0f, 4000.0f));
        put(su.starColor, star >= 0 ? world_.bodies[size_t(star)].color : float3{1, 0.9f, 0.7f}, 0.8f);
        // drawn first in the opaque list (depth 0.9999, no depth write): everything else covers it
        auto skyPipe = skyPipe_;
        const gfx::BufferHandle anyVb = sphere_.vb;   // GL: keep a buffer bound for the attribute-less draw
        auto drawSky=[su,skyPipe,anyVb](gfx::Device& d){d.setPipeline(skyPipe);d.setVertexBuffer(anyVb);d.setUniforms(0,&su,sizeof su);d.draw(3);};
        if(exactAo)r.drawCustomAoBackground(drawSky);else r.drawCustomOpaque(drawSky);
    }
    for (auto& s : spheres) r.drawMesh(sphere_, mat4::translate(s.center) * mat4::scale({s.radius, s.radius, s.radius}), s.color, s.emissive ? kDrawUnlit | kDrawNoCastShadow : kDrawNoCastShadow, 0.1f, s.emissive ? 1.5f : 0.0f);
    // ocean + atmosphere after the opaque scene (custom draws run after translucent meshes)
    struct OceanItem { const Chunk* c; float s, e; int body; const SnowLeaf* snow; };
    auto oceanItems = std::make_shared<std::vector<OceanItem>>();
    for (auto& it : *items) {
        const auto& pb=world_.bodies[size_t(it.body)];
        const float minimum=it.snow?it.snow->minR:it.c->minR;
        if(pb.seaLevel>-1e8f&&minimum<pb.radius+pb.seaLevel+amplitude(size_t(it.body))+1.2f)
            oceanItems->push_back({it.c,it.morphStart,it.morphEnd,it.body,it.snow});
    }
    if (ocean.valid() && !oceanItems->empty()) {
        r.drawCustom([this, &r, oceanItems, bodyU, ocean](gfx::Device& d) {
            d.setPipeline(ocean);
            r.bindLitFrame();
            for (int i = 0; i < 4; ++i) d.setTexture(5 + i, white_);
            d.setTexture(13, gray_);
            d.setTexture(4,white_); d.setTexture(9,white_);
            int cur = -1;
            PU0 u{};
            for (auto& it : *oceanItems) {
                if (it.body != cur) {
                    cur = it.body;
                    for (auto& bu : *bodyU) if (bu.body == cur) u = bu.u;
                    d.setTexture(2, bodies_[size_t(cur)].vision.valid() ? bodies_[size_t(cur)].vision : white_);
                }
                PU0 uu = u;
                const float3 cc{u.body[0], u.body[1], u.body[2]};
                mat4 m;
                std::memcpy(m.m, u.model, sizeof m.m);
                const float3 off = it.snow?cc:cc + m.transformDir(it.c->center);
                m.at(0, 3) = off.x; m.at(1, 3) = off.y; m.at(2, 3) = off.z;
                std::memcpy(uu.model, m.m, sizeof uu.model);
                uu.morph[0] = it.s; uu.morph[1] = it.e; uu.morph[3] = 1;
                d.setUniforms(0, &uu, sizeof uu);
                if(it.snow){
                    d.setVertexBuffer(it.snow->vb);d.setIndexBuffer(it.snow->ib);d.drawIndexed(it.snow->indexCount);
                }else{
                    d.setVertexBuffer(it.c->vb);d.setIndexBuffer(it.c->ib);d.drawIndexed(it.c->indexCount);
                }
            }
        });
    }
    if (atmoTier && atmoPipe_.valid()) {
        auto atmos = std::make_shared<std::vector<AU0>>();
        for (size_t bi = 0; bi < world_.bodies.size(); ++bi) {
            const PlanetBody& pb = world_.bodies[bi];
            if (!pb.atmosphere || pb.star()) continue;
            const float R = pb.radius * (1.0f + pb.atmoHeight) + std::max(0.0f, bodies_[bi].surf ? bodies_[bi].surf->maxHeight() * 0.5f : 0.0f);
            const float3 C = centers[bi];
            if (!frustum.visibleSphere(C, R)) continue;
            AU0 a{};
            const mat4 m = mat4::translate(C) * mat4::scale({R * 1.02f, R * 1.02f, R * 1.02f});
            std::memcpy(a.model, m.m, sizeof a.model);
            put(a.body, C, pb.radius + std::max(pb.seaLevel > -1e8f ? pb.seaLevel : 0.0f, 0.0f));
            const float k = std::clamp((length(eye - C) - R) / (pb.radius * 0.5f), 0.0f, 1.0f);  // fades in from orbit
            put(a.shell, {R, 0.55f + 0.45f * k, 0}, 0);
            put(a.color, mul(pb.atmoColor, pb.atmoColor), 1);
            put(a.sun, star >= 0 ? normalize(centers[size_t(star)] - C) : sunDirFocus, 0);
            atmos->push_back(a);
        }
        if (!atmos->empty()) {
            auto pipeA = atmoPipe_;
            const Mesh* sph = &sphere_;
            r.drawCustom([&r, atmos, pipeA, sph](gfx::Device& d) {
                d.setPipeline(pipeA);
                r.bindLitFrame();
                for (auto& a : *atmos) {
                    d.setUniforms(0, &a, sizeof a);
                    d.setVertexBuffer(sph->vb);
                    d.setIndexBuffer(sph->ib);
                    d.drawIndexed(sph->indexCount);
                }
            });
        }
    }
    // ---- orbit lines (system zoom)
    if (options.orbits && planetBlend > 0.3f) {
        const uint8_t alpha = uint8_t(std::clamp((planetBlend - 0.3f) * 1.6f, 0.0f, 1.0f) * 120.0f);
        for (size_t bi = 0; bi < world_.bodies.size(); ++bi) {
            const PlanetBody& pb = world_.bodies[bi];
            if (pb.parent < 0 || pb.orbitRadius <= 0) continue;
            const float3 pc = centers[size_t(pb.parent)];
            const int seg = 128;
            float3 prev;
            for (int i = 0; i <= seg; ++i) {
                const float a = 2 * kPi * float(i) / float(seg);
                const float3 p = pc + fr.dirToView(float3{std::cos(a), 0, std::sin(a)}) * pb.orbitRadius;
                if (i) r.line(prev, p, rgba(150, 180, 230, alpha));
                prev = p;
            }
        }
    }
    stats_.buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    static const bool printStats = std::getenv("AIVERSE_TERRAIN_STATS") != nullptr;
    if (printStats) {
        static int frames = 0;
        static auto last = std::chrono::steady_clock::now();
        if (++frames == 60) {
            const auto now = std::chrono::steady_clock::now();
            std::fprintf(stderr, "[planet] chunks %d drawn %d culled horizon %d frustum %d tris %llu built %d (+%d) cpu %.2f ms frame %.2f ms\n", stats_.chunks, stats_.drawn,
                         stats_.culledHorizon, stats_.culledFrustum, (unsigned long long)stats_.triangles, stats_.built, stats_.built - built0, stats_.buildMs,
                         std::chrono::duration<double, std::milli>(now - last).count() / frames);
            frames = 0; last = now;
        }
    }
}

} // namespace aiverse::game
