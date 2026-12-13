// Actual PlanetRenderer buffer publication with a fault-injecting recording
// RHI. No hardware draw, shader or GameView acceptance claimed.
#include "engine/view/game/GamePlanetRender.h"
#include "engine/world/PlanetSnowFineMeshSet.h"
#include "engine/render/MacroSnowDepthCoating.h"
#include "../AlwaysCheck.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string_view>
using namespace aiverse;
namespace tw=aiverse::terraweave;
class RecordingDevice final : public gfx::Device {
public:
    gfx::DeviceInfo meta{gfx::Backend::Metal, true, false, "Planet snow recording RHI"};
    std::map<uint32_t, std::vector<uint8_t>> buffers;
    std::string last;
    bool idle=true;
    int failAfter=-1;
    std::set<uint32_t> snowLive;
    std::vector<uint32_t> snowUploads;
    bool waitForResourceIdle()override{return idle;}
    uint32_t id = 1;
    uint32_t rasterDraws = 0, indirectDraws = 0;
    const gfx::DeviceInfo& info() const override { return meta; }
    const std::string& lastError() const override { return last; }
    bool supportsMultiDrawIndirect() const override { return true; }
    uint64_t frameSerial() const override { return 101; }
    bool supportsCompute() const override { return true; }
    gfx::BufferHandle createBuffer(const gfx::BufferDesc& desc) override {
        const bool snow=desc.label&&std::string_view(desc.label)=="planet physical snow";
        if(snow&&failAfter==0)return {};
        if(snow&&failAfter>0)--failAfter;
        if (desc.size == 0 || desc.size > 8*1024*1024) return {};
        auto handle = gfx::BufferHandle{id++};
        buffers[handle.id].assign(desc.size, 0);
        if (desc.data)
            std::memcpy(buffers.at(handle.id).data(), desc.data, desc.size);
        if(snow){snowLive.insert(handle.id);snowUploads.push_back(handle.id);}
        return handle;
    }
    void updateBuffer(gfx::BufferHandle handle, const void* data, size_t bytes,
                      size_t offset = 0) override {
        auto& b = buffers.at(handle.id);
        AIVERSE_TEST_CHECK(data && offset <= b.size() && bytes <= b.size()-offset);
        std::memcpy(b.data()+offset, data, bytes);
    }
    bool updateSharedBufferChecked(gfx::BufferHandle handle,const void* data,
                                   size_t bytes,size_t offset=0) override {
        if (!buffers.count(handle.id) || !data || !bytes ||
            offset > buffers.at(handle.id).size() ||
            bytes > buffers.at(handle.id).size() - offset) return false;
        updateBuffer(handle,data,bytes,offset);
        return true;
    }
    void destroyBuffer(gfx::BufferHandle handle) override {
        snowLive.erase(handle.id);buffers.erase(handle.id);
    }
    gfx::TextureHandle createTexture(const gfx::TextureDesc&) override {return {};}
    void updateTexture(gfx::TextureHandle,int,int,int,int,const void*,int) override {}
    void destroyTexture(gfx::TextureHandle) override {}
    gfx::ShaderHandle createShader(const gfx::ShaderDesc&) override {return {};}
    void destroyShader(gfx::ShaderHandle) override {}
    gfx::PipelineHandle createPipeline(const gfx::PipelineDesc&) override {return {};}
    void destroyPipeline(gfx::PipelineHandle) override {}
    void beginFrame(int,int) override {}
    void endFrame() override {}
    void beginPass(const gfx::PassDesc&) override {}
    void endPass() override {}
    void setViewport(const gfx::Rect&) override {}
    void setScissor(const gfx::Rect&) override {}
    void setPipeline(gfx::PipelineHandle) override {}
    void setVertexBuffer(gfx::BufferHandle,size_t=0) override {}
    void setIndexBuffer(gfx::BufferHandle,size_t=0) override {}
    void setTexture(int,gfx::TextureHandle) override {}
    void setUniforms(int,const void*,size_t) override {}
    void draw(uint32_t,uint32_t=0) override {++rasterDraws;}
    void drawIndexed(uint32_t,uint32_t=0,int32_t=0,uint32_t=1) override {
        ++rasterDraws;
    }
    bool drawIndexedIndirect(gfx::BufferHandle,size_t,uint32_t,
                             uint32_t=sizeof(gfx::DrawIndexedIndirectCommand)) override {
        ++indirectDraws;
        return true;
    }
};


int aiverseMain(int, char**) {
    auto source=std::make_shared<game::Surface>();
    game::BodyDef def;def.id="planet";def.radius=100_fx;def.faceSize=8;
    source->bodies.push_back(def);source->build();
    auto geometry=std::make_shared<game::Surface>(*source);
    for(auto& h:geometry->corners)h=int16_t(h+1);
    const auto& cube=source->cubeOf(0);
    tw::PlanetSnowChord chord;
    for(int y=0;y<2;++y)for(int x=0;x<2;++x){
        const auto radius=def.radius+Real::fromRatio(geometry->corner(0,0,3+x,3+y),16);
        chord.top[size_t(y*2+x)]=tw::planetSnowPoint(cube.cornerDir(0,3+x,3+y)*radius);
        chord.depthRaw[size_t(y*2+x)]=tw::planetSnowMeshOne/16;
    }
    auto cell=tw::buildPlanetSnowCellMesh(8,0,[&](uint32_t u,uint32_t v){
        const auto up=cube.dirFromFace(0,3_fx+fromQ16(u),3_fx+fromQ16(v));
        const int64_t depth=(u&&v&&u<tw::planetSnowMeshOne&&v<tw::planetSnowMeshOne)?-q16(Real::fromRatio(9,160)):0;
        return chord.sample(u,v,tw::planetSnowPoint(up),depth);
    });AIVERSE_TEST_CHECK(cell);
    auto fine=std::make_shared<tw::PlanetSnowFineMeshSet>();fine->geometry=geometry;
    fine->triangleCount=cell->indices.size()/3;
    fine->bodies[0].emplace(tw::PlanetTrackKey{0,3,3},std::make_shared<const tw::PlanetSnowCellMesh>(std::move(*cell)));
    AIVERSE_TEST_CHECK(fine->valid());
    RecordingDevice dev;game::PlanetRenderer renderer;game::TerrainLook look;look.smooth=false;
    renderer.init(dev,look,[](const std::string&,std::string&){return false;},"");
    auto world=game::planetWorldFromSim(geometry,{},{});
    world.bodies[0].style=0;renderer.setWorld(world);
    const auto exclusive=[](){return true;};
    AIVERSE_TEST_CHECK(!renderer.bindFineSnowMesh(fine,source,[]{return false;})&&dev.snowLive.empty());
    AIVERSE_TEST_CHECK(renderer.bindFineSnowMesh(fine,source,exclusive)&&renderer.fineSnowMeshMatches(fine));
    AIVERSE_TEST_CHECK(dev.snowLive.size()==12&&dev.snowUploads.size()==12);
    size_t triangles=0;
    for(int f=0;f<6;++f){
        const auto mesh=tw::buildPlanetSnowSurfaceRegion(*fine,*source,0,{f,0,0,8,8});AIVERSE_TEST_CHECK(mesh);
        const auto& vb=dev.buffers.at(dev.snowUploads[size_t(2*f)]);
        const auto& ib=dev.buffers.at(dev.snowUploads[size_t(2*f+1)]);
        AIVERSE_TEST_CHECK(ib.size()==mesh->indices.size()*sizeof(uint32_t)&&
            std::memcmp(ib.data(),mesh->indices.data(),ib.size())==0);
        const size_t stride=vb.size()/mesh->vertices.size();AIVERSE_TEST_CHECK(stride>=12&&stride*mesh->vertices.size()==vb.size());
        for(size_t i=0;i<mesh->vertices.size();++i){
            float xyz[3];std::memcpy(xyz,vb.data()+i*stride,sizeof xyz);
            for(size_t d=0;d<3;++d)AIVERSE_TEST_CHECK(xyz[d]==float(fromQ16(mesh->vertices[i].sample.position[d]).toDouble()));
            uint32_t color=0;std::memcpy(&color,vb.data()+i*stride+2*sizeof(render::float3),sizeof color);
            uint8_t expected=0;
            AIVERSE_TEST_CHECK(render::macro::snowOpticalByteFromDepth(float(mesh->vertices[i].sample.depthRaw)/tw::planetSnowMeshOne,{},expected));
            AIVERSE_TEST_CHECK(uint8_t(color>>24)==expected);
        }
        triangles+=mesh->indices.size()/3;
    }
    AIVERSE_TEST_CHECK(triangles==6*8*8*2-2+fine->triangleCount);
    const auto old=dev.snowLive;const auto uploads=dev.snowUploads.size();
    AIVERSE_TEST_CHECK(renderer.bindFineSnowMesh(fine,source,exclusive)&&dev.snowUploads.size()==uploads);
    auto next=std::make_shared<tw::PlanetSnowFineMeshSet>(*fine);
    dev.failAfter=3;
    AIVERSE_TEST_CHECK(!renderer.bindFineSnowMesh(next,source,exclusive)&&dev.snowLive==old&&renderer.fineSnowMeshMatches(fine));
    dev.failAfter=-1;
    AIVERSE_TEST_CHECK(renderer.bindFineSnowMesh(next,source,exclusive)&&renderer.fineSnowMeshMatches(next)&&dev.snowLive.size()==12);
    for(auto id:old)AIVERSE_TEST_CHECK(!dev.snowLive.contains(id));
    renderer.bindSimSurface(source);
    AIVERSE_TEST_CHECK(!renderer.fineSnowMeshMatches(next)&&!renderer.bindFineSnowMesh(next,source,exclusive));
    renderer.bindSimSurface(geometry);
    AIVERSE_TEST_CHECK(renderer.bindFineSnowMesh(next,source,exclusive)&&renderer.fineSnowMeshMatches(next));
    dev.idle=false;
    AIVERSE_TEST_CHECK(!renderer.bindFineSnowMesh({},source,exclusive)&&dev.snowLive.size()==12);
    dev.idle=true;
    AIVERSE_TEST_CHECK(renderer.bindFineSnowMesh({},source,exclusive)&&renderer.fineSnowMeshMatches({})&&dev.snowLive.empty());
    renderer.shutdown(dev);AIVERSE_TEST_CHECK(dev.buffers.empty());
    std::printf("Planet snow leaf publication: PASS (%zu source triangles, recorded uploads only)\n",triangles);
    return 0;
}
