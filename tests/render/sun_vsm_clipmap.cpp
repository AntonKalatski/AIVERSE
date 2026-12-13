#include "engine/render/SunShadowClipmap.h"
#include "engine/render/VirtualShadowLocalPages.h"
#include "engine/render/VirtualShadowLocalProjection.h"
#include "engine/render/VirtualShadowLocalSampling.h"
#include "engine/gfx/VirtualTexturePageTable.h"

#include <cstdio>
#include <stdexcept>

using namespace aiverse::render;
namespace {
void require(bool v, const char* why) { if (!v) throw std::runtime_error(why); }

void addressing() {
    const auto f = SunVsmFrame::at(0.0, 0.0, 1);
    require(f.valid(), "valid stable frame");
    require(!SunVsmFrame::at(0, 0, 0).valid() &&
            !SunVsmFrame::at(1e100, 0, 1).valid(), "invalid frame rejected");
    const auto p = f.pageAt(-0.1, -0.1, 0);
    require(p.valid() && p.x == -1 && p.y == -1 &&
            p.key().x == 127 && p.key().y == 127, "signed floor and torus");
    require(f.fromKey(p.key()) == p, "feedback round trip");
    for (int level = 0; level < kSunVsmLevels; ++level) {
        const auto w = f.windows[size_t(level)];
        for (int y = 0; y < kSunVsmPagesPerLevel; ++y)
            for (int x = 0; x < kSunVsmPagesPerLevel; ++x) {
                const SunVsmPage page{level, w.minX+x, w.minY+y};
                require(f.fromKey(page.key()) == page, "all toroidal keys invert");
            }
    }
    const auto near = sunVsmSelect(f, 50.0, 0, 50.0, 1.0);
    const auto far = sunVsmSelect(f, 400.0, 0, 400.0, 1.0);
    const auto detailed = sunVsmSelect(f, 0.0, 0, 2.0, 0.008);
    require(near.page.valid() && near.withinQualityLimit && near.texelMetres <= 0.02,
            "50 metre target");
    require(far.page.valid() && far.withinQualityLimit && far.texelMetres <= 0.06,
            "400 metre target");
    require(detailed.page.level == 0, "fine footprint selects fine level");
    require(!sunVsmSelect(f, 1e100, 0, 10, 0.1).page.valid(),
            "out-of-coverage receiver rejected");
}

void feedback() {
    using namespace aiverse::gfx;
    const auto f = SunVsmFrame::at(0, 0, 1);
    const auto page = f.pageAt(-0.1, 0.1, 0);
    const uint32_t id = encodeVirtualTextureFeedback(page.key());
    TextureReadbackResult image;
    image.width = 3; image.height = 1; image.format = PixelFormat::RGBA8;
    for (uint32_t word : {id, id, uint32_t(0)})
        for (int i = 0; i < 4; ++i) image.pixels.push_back(uint8_t(word >> (8*i)));
    VirtualTextureFeedbackDecoder decoder;
    require(decoder.initialize(sunVsmFeedbackConfig()), "reuse VT feedback decoder");
    std::vector<VirtualTextureVisibleRegion> regions;
    std::string error;
    require(decoder.decode(image, regions, error) && regions.size() == 1,
            "deduplicate actual encoded feedback");
    const auto shifted = SunVsmFrame::at(1, 0, 1);
    const auto r = sunVsmFeedbackRequest(regions[0], f, shifted);
    require(r.page == page && r.priority == 2, "pan keeps absolute feedback address");
    require(!sunVsmFeedbackRequest(regions[0], f, SunVsmFrame::at(0, 0, 2)).page.valid(),
            "stale sun/depth revision rejected");
    require(!sunVsmFeedbackRequest(regions[0], f, SunVsmFrame::at(200, 0, 1)).page.valid(),
            "stale window rejected instead of aliasing");
}

void cache() {
    using namespace aiverse::gfx;
    SunVsmPageCache c;
    require(c.initialize(2), "bounded two page pool");
    const auto f = SunVsmFrame::at(0, 0, 1);
    require(c.setFrame(f), "initial frame");
    const auto a = f.pageAt(0.1, 0.1, 0), b = f.pageAt(1.0, 0.1, 0);
    const auto d = f.pageAt(3.0, 0.1, 0);
    std::vector<SunVsmRequest> req{{a, 10}, {a, 1}, {b, 5}};
    std::vector<SunVsmJob> jobs;
    c.plan(req, 1, jobs);
    require(jobs.size() == 1 && jobs[0].page == a && !c.resolve(a).valid() &&
            c.planStats().requested == 2 && c.planStats().missingBeforePlan == 2,
            "priority/dedup/budget; pending cannot sample");
    const auto first = jobs[0];
    c.plan(req, 1, jobs);
    require(jobs.size() == 1 && jobs[0].page == b && c.stats().pending == 2,
            "pending page never double scheduled");
    require(c.finish(first, true) && c.finish(jobs[0], true), "publish completed depth");
    const auto resident = c.resolve(a);
    require(resident.valid() && c.stats().resident == 2, "resident slots");

    VirtualTexturePageTable table;
    require(table.initialize(kSunVsmPagesPerLevel, kSunVsmPagesPerLevel,
                             1, kSunVsmLevels), "reuse VT page table");
    table.rebuild(c.residency());
    require(table.entry(a.key().x, a.key().y, a.level)[3] == 255, "published mapping");

    c.plan(req, 2, jobs);
    require(jobs.empty() && c.planStats().readyBeforePlan == 2,
            "static frame schedules no writes");
    require(c.setFrame(SunVsmFrame::at(1, 0, 1)), "pan");
    require(c.resolve(a).generation == resident.generation, "pan preserves resident identity");
    req = {{a, 100}, {d, 90}, {b, 1}};
    c.plan(req, 1, jobs);
    require(jobs.size() == 1 && jobs[0].page == d && c.resolve(a).valid() &&
            !c.resolve(b).valid(), "pin high priority hit; evict lower priority");
    const auto pending = jobs[0];
    c.invalidateCaster({0.01,0.01,0.2,0.2}, {3.0,0.0,3.1,0.2});
    require(!c.resolve(a).valid() && c.stats().pending == 1, "old/new caster dirty");
    table.rebuild(c.residency());
    require(table.entry(a.key().x,a.key().y,a.level)[3] == 0, "invalid mapping removed");
    require(!c.finish(pending, true) && c.stats().free == 2,
            "dirty pending completion cannot publish");
    req = {{d, 1}};
    c.plan(req, 1, jobs);
    require(jobs.size() == 1 && jobs[0].allocation.generation != pending.allocation.generation,
            "rerender dirty page with new generation");
    require(!c.finish(pending, true) && c.finish(jobs[0], true), "reject stale token");
    require(c.setFrame(SunVsmFrame::at(0,0,2)) && !c.resolve(d).valid(),
            "new light space invalidates ready page");
}

void zeroBudget() {
    SunVsmPageCache c;
    require(c.initialize(2), "bounded two page pool");
    const auto f=SunVsmFrame::at(0,0,1);
    require(c.setFrame(f),"initial frame");
    const auto a=f.pageAt(.1,.1,0),b=f.pageAt(2.1,.1,0);
    std::vector<SunVsmRequest> req{{a,2},{b,1}};
    std::vector<SunVsmJob> jobs;
    c.plan(req,0,jobs);
    require(jobs.empty()&&c.planStats().missingBeforePlan==2,"zero cap schedules nothing");
    c.plan(req,2,jobs);
    require(jobs.size()==2&&c.finish(jobs[0],true)&&c.finish(jobs[1],true),"initial pages");
    const auto clean=c.resolve(b);
    c.invalidateCaster({.01,.01,.2,.2},{.01,.01,.2,.2});
    c.plan(req,0,jobs);
    require(jobs.empty()&&!c.resolve(a).valid()&&c.resolve(b).generation==clean.generation,
            "zero cap does not retain invalidated depth or discard clean pages");
    require(c.planStats().deferred==1,"dirty request deferred");
    c.plan(req,1,jobs);
    require(jobs.size()==1&&jobs[0].page==a&&c.finish(jobs[0],true),"resume dirty page");
}
void pendingAlias() {
    SunVsmPageCache c;
    require(c.initialize(1), "one page pool");
    const auto old = SunVsmFrame::at(0,0,1);
    require(c.setFrame(old), "old window");
    const auto p = old.pageAt(0,0,0);
    std::vector<SunVsmRequest> req{{p,1}};
    std::vector<SunVsmJob> jobs;
    c.plan(req,1,jobs);
    require(jobs.size()==1, "old pending page");
    const auto previous = jobs[0];
    const auto shifted = SunVsmFrame::at(120,0,1);
    const auto alias = shifted.pageAt(120,0,0);
    require(alias.valid() && alias != p && alias.key()==p.key(), "actual torus alias");
    require(c.setFrame(shifted), "rebase pending");
    req = {{alias,1}};
    c.plan(req,1,jobs);
    require(jobs.empty() && c.stats().pending==1, "alias cannot reuse pending write");
    require(!c.finish(previous,true) && c.stats().free==1, "retire old pending");
    c.plan(req,1,jobs);
    require(jobs.size()==1 && c.finish(jobs[0],true) && c.resolve(alias).valid() &&
            !c.resolve(p).valid(), "new alias safely published");
}
void localSharedPool(){
    using namespace aiverse::gfx;
    LocalShadowFrame f;
    const VirtualShadowMapIdentity spot{1,1,1,VirtualShadowLightKind::Spot,0};
    const VirtualShadowMapIdentity point0{2,1,1,VirtualShadowLightKind::Point,0};
    const VirtualShadowMapIdentity point1{2,1,1,VirtualShadowLightKind::Point,1};
    f.maps[0]=spot;f.maps[1]=point0;f.maps[2]=point1;
    require(f.valid(),"local light frame");
    auto duplicate=f;duplicate.maps[3]=spot;
    require(!duplicate.valid(),"duplicate light face rejected");
    const auto a=f.pageAt(0,.1,.2),b=f.pageAt(1,.1,.2),c=f.pageAt(2,.1,.2);
    require(a.valid()&&b.valid()&&c.valid()&&a.key()!=b.key()&&b.key()!=c.key(),
            "equal UVs from different lights and faces cannot alias");
    LocalShadowPageCache cache;
    require(cache.initialize(3)&&cache.setFrame(f),"shared local pool");
    std::vector<LocalShadowRequest> requests{{a,10},{b,5},{c,1}};
    std::vector<LocalShadowJob> jobs;
    cache.plan(requests,2,jobs);
    require(jobs.size()==2&&jobs[0].page==a&&jobs[1].page==b,"shared priority and page budget");
    require(cache.finish(jobs[0],true)&&cache.finish(jobs[1],true),"publish distinct local pages");
    const auto keep=cache.resolve(b);
    cache.plan(requests,1,jobs);
    require(jobs.size()==1&&jobs[0].page==c,"third local page pending");
    const auto pending=jobs[0];
    auto replacement=f;replacement.maps[2].projectionRevision=2;
    const auto next=replacement.pageAt(2,.1,.2);
    require(next.key()==c.key()&&next!=c,"layer reuses same key with changed identity");
    require(cache.setFrame(replacement),"advance one projection");
    require(cache.resolve(b).generation==keep.generation,"other light face unaffected");
    require(!localShadowFeedbackRequest(c.key(),1,f,replacement).page.valid(),
            "old feedback cannot address replaced face");
    require(localShadowFeedbackRequest(b.key(),1,f,replacement).page==b,"unaffected feedback retained");
    requests={{next,10}};
    cache.plan(requests,1,jobs);
    require(jobs.empty()&&cache.stats().pending==1,"reused layer waits for pending completion");
    require(!cache.finish(pending,true),"stale face write cannot publish");
    cache.plan(requests,1,jobs);
    require(jobs.size()==1&&cache.finish(jobs[0],true),"new local projection publishes");
    const auto before=cache.resolve(next);
    const auto rect=LocalShadowPagePolicy::rasterBounds(a);
    cache.invalidateCaster(rect,rect);
    require(!cache.resolve(a).valid()&&cache.resolve(b).generation==keep.generation&&
            cache.resolve(next).generation==before.generation,"caster changes scoped to one map");
    VirtualTexturePageTable table;
    require(table.initialize(kLocalShadowTiles,kLocalShadowTiles,1,kLocalShadowLayers),
            "shared local page table");
    table.rebuild(cache.residency());
    require(table.entry(a.x,a.y,a.layer)[3]==0&&table.entry(b.x,b.y,b.layer)[3]==255&&
            table.entry(next.x,next.y,next.layer)[3]==255,"no cross-light table alias");
    // Layer reuse after deletion must distinguish a recycled ECS identity.
    auto recycled=replacement;recycled.maps[1].lifetime=2;
    require(!recycled.valid(),"mixed lifetime cube rejected");
    recycled.maps[2].lifetime=2;
    require(cache.setFrame(recycled)&&!cache.resolve(b).valid()&&!cache.resolve(next).valid(),
            "light lifetime is part of every face cache identity");
}
void localProjection(){
    const VirtualShadowMapIdentity id{1,1,1,VirtualShadowLightKind::Spot,0};
    LocalShadowProjection spot;
    require(localShadowSpotProjection(id,{0,0,0},{0,0,-1},.70710678f,.1f,100,spot),
        "spot perspective");
    LocalShadowFrame frame;frame.maps[0]=id;
    float2 uv{};float depth=0;
    require(spot.receiver({0,0,-5},uv,depth)&&std::abs(uv.x-.5f)<1e-5f&&
        std::abs(uv.y-.5f)<1e-5f&&depth>0&&depth<1,"spot receiver center");
    require(!spot.receiver({0,0,5},uv,depth),"behind light refused");
    require(!spot.receiver({20,0,-5},uv,depth),"outside cone refused");
    require(!spot.receiver({0,0,-101},uv,depth),"outside far plane refused");
    const auto page=frame.pageAt(0,.63,.24);
    const auto rect=LocalShadowPagePolicy::rasterBounds(page);
    const float u=float((rect.minX+rect.maxX)*.5),v=float((rect.minY+rect.maxY)*.5);
    const float3 p=spot.position+spot.forward*5.f+
        spot.right*((2*u-1)*5*spot.halfTangent)+spot.up*((2*v-1)*5*spot.halfTangent);
    for(bool zeroToOne:{false,true}){
        mat4 full,crop;
        require(spot.matrix(zeroToOne,full)&&spot.pageMatrix(page,zeroToOne,crop),"page matrices");
        const auto a=full*float4{p.x,p.y,p.z,1},b=crop*float4{p.x,p.y,p.z,1};
        require(std::abs(b.x/b.w)<1e-4f&&std::abs(b.y/b.w)<1e-4f&&a.z==b.z&&a.w==b.w,
            "page crop preserves depth and maps center to origin");
        auto corner=spot.position+spot.forward*5.f+
            spot.right*((2*float(rect.minX)-1)*5*spot.halfTangent)+
            spot.up*((2*float(rect.minY)-1)*5*spot.halfTangent);
        const auto c=crop*float4{corner.x,corner.y,corner.z,1};
        require(std::abs(c.x/c.w+1)<1e-4f&&std::abs(c.y/c.w+1)<1e-4f,"page lower edge");
    }
    LocalShadowBounds bounds;
    require(spot.projectBounds({{-.01f,-.01f,-5.1f},{.01f,.01f,-5}},bounds)==
        LocalShadowCoverage::Intersects&&bounds.touches(frame.pageAt(0,.5,.5))&&
        !bounds.touches(frame.pageAt(0,.1,.1)),"small caster local coverage");
    require(spot.projectBounds({{-1,-1,-1},{1,1,1}},bounds)==LocalShadowCoverage::Intersects&&
        bounds.minX==0&&bounds.maxX==1&&bounds.minY==0&&bounds.maxY==1,"near crossing conservative");
    require(spot.projectBounds({{10,10,-2},{11,11,-1}},bounds)==LocalShadowCoverage::Outside,
        "outside common clip plane");
    require(spot.projectBounds({{1,0,0},{0,0,0}},bounds)==LocalShadowCoverage::Invalid,
        "invalid box not mistaken for outside");
    require(!localShadowSpotProjection(id,{},{0,0,-1},-.2f,.1f,100,spot),"unsupported wide cone refused");
    const float3 axes[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for(int face=0;face<6;++face){
        LocalShadowProjection cube;
        const VirtualShadowMapIdentity map{2,1,1,VirtualShadowLightKind::Point,uint8_t(face)};
        require(localShadowPointProjection(map,{1,2,3},.05f,20,cube),"cube face");
        require(localShadowPointFace(axes[face])==face,"canonical face");
        require(cube.receiver(cube.position+axes[face]*2.f,uv,depth)&&
            std::abs(uv.x-.5f)<1e-5f&&std::abs(uv.y-.5f)<1e-5f,"face center");
        require(!cube.receiver(cube.position-axes[face]*2.f,uv,depth),"opposite face rejected");
    }
    require(localShadowPointFace({1,1,1})==0&&localShadowPointFace({0,0,0})==-1,
        "deterministic seam tie and degenerate direction");
}
void localSampling(){
    LocalShadowProjectionSet set;
    for(int face=0;face<6;++face){
        set.frame.maps[size_t(face)]={17,3,1,VirtualShadowLightKind::Point,uint8_t(face)};
        require(localShadowPointProjection(set.frame.maps[size_t(face)],{},.1f,20,set.projections[size_t(face)]),
            "complete point projection set");
    }
    LocalShadowRasterBank::Binding binding;
    binding.atlas={1};binding.table={2};binding.layout=VirtualShadowAtlasLayout::make(4);
    binding.frame=set.frame;binding.frameFence=9;binding.renderTargetFlipY=true;
    LocalShadowSampleUniforms u;
    require(localShadowPackSampling(binding,set,17,3,9,u),"pack point sampling ABI");
    require(!localShadowPackSampling(binding,set,17,3,10,u),"stale fence refused");
    require(localShadowPackSampling(binding,set,17,3,9,u),"repack");
    // +X/+Y seam: positive weighted taps on both faces are mandatory.
    unsigned seen=0;
    auto fetch=[&](const LocalShadowTap& t,float& depth){
        seen|=1u<<t.layer;depth=t.layer==0?1.f:0.f;return true;
    };
    const float v=localShadowVisibility(u,{4,4,0},0,fetch);
    require((seen&1u)&&(seen&4u)&&v>0&&v<1,"cross-face PCF mixes actual taps");
    require(localShadowVisibility(u,{4,4,0},0,[](const LocalShadowTap& t,float& z){
        z=1;return t.layer!=2;})<0,"missing seam page refuses whole filter");
    seen=0;
    const auto full=localShadowVisibility(u,{4,0,0},0,[&](const LocalShadowTap& t,float& z){
        seen|=1u<<t.layer;z=1;return true;});
    require(full==1&&seen==1,"fully resident face lit");
    const auto addr=localShadowPhysicalAddress(binding,{0,130,131,.5f},{1,0,0,255});
    require(addr.valid()&&addr.x==130&&addr.y==124,"local physical atlas orientation");
    require(!localShadowPhysicalAddress(binding,{0,130,131,.5f},{1,0,0,0}).valid(),
        "missing mapping refused");
    // Spot coverage at the center crosses virtual page boundaries.
    LocalShadowProjectionSet spot;
    spot.frame.maps[0]={22,1,1,VirtualShadowLightKind::Spot,0};
    require(localShadowSpotProjection(spot.frame.maps[0],{},{0,0,-1},.70710678f,.1f,20,spot.projections[0]),
        "spot sample projection");
    binding.frame=spot.frame;
    require(localShadowPackSampling(binding,spot,22,1,9,u),"spot packet");
    unsigned pages=0;
    require(localShadowVisibility(u,{0,0,-4},0,[&](const LocalShadowTap& t,float& z){
        pages|=1u<<((t.x/128==64?1:0)+(t.y/128==64?2:0));z=1;return true;})==1&&
        pages==15,"spot PCF crosses four pages");
    require(localShadowVisibility(u,{0,0,-4},0,[](const LocalShadowTap& t,float& z){
        z=1;return t.x/128!=64;})<0,"missing spot neighbour refuses whole filter");
    require(localShadowVisibility(u,{0,0,4},0,[](const LocalShadowTap&,float& z){z=1;return true;})<0,
        "behind spot refused");
    // Sampling an incomplete cube is never admitted.
    set.frame.maps[5]={};set.projections[5]={};binding.frame=set.frame;
    require(!localShadowPackSampling(binding,set,17,3,9,u),"partial cube refused");
}
}
int main() {
    try {
        addressing();
        feedback();
        cache();
        pendingAlias();
        zeroBudget();
        localSharedPool();
        localProjection();
        localSampling();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Sun VSM clipmap test FAILED: %s\n", e.what());
        return 1;
    }
    std::puts("Sun VSM clipmap geometry, shared VT feedback/residency and invalidation: OK");
    return 0;
}
