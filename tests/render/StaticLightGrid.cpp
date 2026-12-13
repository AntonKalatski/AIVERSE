#include <algorithm>
#include "engine/render/Lights.h"
#include "engine/render/StaticPointBounce.h"
#include "engine/render/ProbeEnvironment.h"
#include "engine/render/LightGridCache.h"
#include "engine/render/MeshOcclusionCache.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace aiverse::render;
int main(){
    std::vector<PointLight> lights;
    for(int i=0;i<30;++i){PointLight l;l.pos={float(i%5)-2,float((i/5)%3),float(i/15)};l.radius=.7f+float(i%3)*.3f;lights.push_back(l);}
    StaticLightGrid g;g.build(lights,1);
    for(float x=-4;x<4;x+=.17f)for(float y=-2;y<4;y+=.23f)for(float z=-2;z<3;z+=.29f){
        float3 p{x,y,z};int ix=int(std::floor((x-g.origin.x)*g.origin.w)),iy=int(std::floor((y-g.origin.y)*g.origin.w)),iz=int(std::floor((z-g.origin.z)*g.origin.w));
        if(ix<0||iy<0||iz<0||ix>=g.size.x||iy>=g.size.y||iz>=g.size.z)continue;
        auto header=g.texels[size_t(ix+int(g.size.x)*(iy+int(g.size.y)*iz))];
        for(const auto& l:lights)if(dot(p-l.pos,p-l.pos)<l.radius*l.radius){
            bool found=false;for(int i=0;i<int(header.y);++i){auto v=g.texels[size_t(int(header.x)+2*i)];found|=v.x==l.pos.x&&v.y==l.pos.y&&v.z==l.pos.z&&v.w==l.radius;}assert(found);
        }
    }
    {   // runtime relighting: every record of a light is found and rewritten, nothing else changes
        for(size_t i=0;i<lights.size();++i){lights[i].color={1,.5f,.25f};lights[i].intensity=1+float(i);}
        g.build(lights,1);const auto before=g.texels;
        assert(g.indexLights(lights)>=lights.size());
        for(const auto& records:g.lightRecords)assert(!records.empty());
        std::vector<uint32_t> changed;
        assert(g.setLightScale(7,{0,0,0},&changed)&&changed.size()==g.lightRecords[7].size());
        for(size_t t=0;t<g.texels.size();++t){
            const bool rec=std::find(changed.begin(),changed.end(),uint32_t(t))!=changed.end();
            if(rec)assert(g.texels[t].x==0&&g.texels[t].y==0&&g.texels[t].z==0&&g.texels[t].w==before[t].w);
            else assert(g.texels[t].x==before[t].x&&g.texels[t].y==before[t].y&&g.texels[t].z==before[t].z&&g.texels[t].w==before[t].w);
        }
        changed.clear();assert(g.setLightScale(7,{1,1,1},&changed)&&!changed.empty());
        for(size_t t=0;t<g.texels.size();++t)assert(g.texels[t].x==before[t].x&&g.texels[t].w==before[t].w);
        changed.clear();assert(g.setLightScale(7,{1,1,1},&changed)&&changed.empty());   // no-op: nothing to upload
        assert(!g.setLightScale(lights.size(),{1,1,1})&&!g.setLightScale(0,{-1,1,1}));
        for(auto& l:lights){l.color={1,1,1};l.intensity=1;}
        g.build(lights,1);assert(g.lightRecords.empty());
    }
    bool rejected=false;lights[0].radius=0;try{g.build(lights,1);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    g.build(std::vector<PointLight>{},1);assert(g.texels.empty()&&g.size.x==0);
    StaticShadowGeometry geometry;
    // A finite wall: rays through it are blocked, rays through the surrounding opening pass.
    geometry.triangles={{{-1,-1,2},{1,-1,2},{1,1,2}},{{-1,-1,2},{1,1,2},{-1,1,2}}};
    geometry.build();
    assert(std::abs(geometry.distance({0,0,0},{0,0,1},10)-2)<1e-5f);
    assert(std::abs(geometry.distance({0,0,4},{0,0,-1},10)-2)<1e-5f);
    assert(geometry.distance({2,0,0},{0,0,1},10)==10);
    assert(geometry.distance({0,0,0},{1,0,0},10)==10);
    assert(geometry.distance({0,0,0},{0,0,1},1)==1);
    // Exercise internal BVH nodes with walls at different distances.
    for(int i=0;i<20;++i)geometry.triangles.push_back({{-1,-1,float(3+i)},{1,-1,float(3+i)},{0,1,float(3+i)}});
    geometry.build();assert(std::abs(geometry.distance({0,0,0},{0,0,1},30)-2)<1e-5f);
    auto shadow=geometry.bake({0,0,0},10,16);
    assert(shadow.distances.size()==6*16*16);
    const int center=8*16+8;
    assert(shadow.distances[size_t(4*16*16+center)]>2 && shadow.distances[size_t(4*16*16+center)]<2.02f);
    assert(shadow.distances[size_t(5*16*16+center)]==10);
    std::vector<PointLight> one(1);one[0].radius=10;
    std::vector<StaticPointShadow> maps{shadow};g.build(one,2,&maps);
    int cells=int(g.size.x*g.size.y*g.size.z);bool checked=false;
    for(int cell=0;cell<cells;++cell)if(g.texels[size_t(cell)].y>0){
        int energy=int(g.texels[size_t(cell)].x)+1,offset=int(g.texels[size_t(energy)].w);
        assert(offset>cells&&g.texels[size_t(offset)].x==16);
        assert(g.texels[size_t(offset+1+4*16*16+center)].x==shadow.distances[size_t(4*16*16+center)]);checked=true;
    }
    assert(checked);
    {   // Per-light resolutions in one atlas (renderbench pointLights[].shadowResolution): each map keeps its own meta.
        std::vector<PointLight> two(2);two[0].radius=10;two[1].pos={.5f,0,0};two[1].radius=10;
        std::vector<StaticPointShadow> mixed{shadow,geometry.bake({.5f,0,0},10,32)};StaticLightGrid m;m.build(two,2,&mixed);
        int seen=0;
        for(int cell=0;cell<int(m.size.x*m.size.y*m.size.z)&&!seen;++cell)if(m.texels[size_t(cell)].y==2)for(int i=0;i<int(m.texels[size_t(cell)].y);++i){
            const auto& energy=m.texels[size_t(int(m.texels[size_t(cell)].x)+2*i+1)];const auto& meta=m.texels[size_t(int(energy.w))];
            const bool second=m.texels[size_t(int(m.texels[size_t(cell)].x)+2*i)].x==.5f;
            assert(meta.x==(second?32:16));
            assert(m.texels[size_t(int(energy.w)+1+4*(second?32*32:16*16)+(second?16*32+16:center))].x==mixed[second?1:0].distances[size_t(4*(second?32*32:16*16)+(second?16*32+16:center))]);
            ++seen;
        }
        assert(seen==2);
        // Area source radius rides in the fraction of meta.x (LightShaders.h gridVisibility PCSS); resolution intact.
        two[1].sourceRadius=.25f;StaticLightGrid area;area.build(two,2,&mixed);bool found=false;
        for(int cell=0;cell<int(area.size.x*area.size.y*area.size.z)&&!found;++cell)if(area.texels[size_t(cell)].y==2)for(int i=0;i<2;++i){
            const auto& energy=area.texels[size_t(int(area.texels[size_t(cell)].x)+2*i+1)];const auto& meta=area.texels[size_t(int(energy.w))];
            const bool second=area.texels[size_t(int(area.texels[size_t(cell)].x)+2*i)].x==.5f;
            assert(int(meta.x)==(second?32:16));
            assert(std::abs((meta.x-std::floor(meta.x))-(second?.25f:0.f))<1e-4f);
            found=true;
        }
        assert(found);
        // Fast receiver filter rides in the sign of the packed bias; the magnitude stays the bias.
        mixed[1].fastFilter=true;StaticLightGrid fast;fast.build(two,2,&mixed);int signs=0;
        for(int cell=0;cell<int(fast.size.x*fast.size.y*fast.size.z)&&!signs;++cell)if(fast.texels[size_t(cell)].y==2)for(int i=0;i<2;++i){
            const auto& energy=fast.texels[size_t(int(fast.texels[size_t(cell)].x)+2*i+1)];const auto& meta=fast.texels[size_t(int(energy.w))];
            const bool second=fast.texels[size_t(int(fast.texels[size_t(cell)].x)+2*i)].x==.5f;
            assert(second?meta.y<0&&std::abs(-meta.y-mixed[1].bias)<1e-5f:meta.y==mixed[0].bias);
            ++signs;
        }
        assert(signs==2);
    }
    maps[0].distances.pop_back();rejected=false;try{g.build(one,2,&maps);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    StaticShadowGeometry room;
    auto corner=[](int face,float u,float v){auto d=StaticShadowGeometry::cubeDirection(face,u,v);return d*(2/std::max({std::abs(d.x),std::abs(d.y),std::abs(d.z)}));};
    for(int face=0;face<6;++face){auto a=corner(face,-1,-1),b=corner(face,1,-1),c=corner(face,1,1),d=corner(face,-1,1);room.triangles.push_back({a,b,c});room.triangles.push_back({a,c,d});}
    room.build();auto roomMap=room.bake({0,0,0},10,16);
    for(int face=0;face<6;++face)for(int y=0;y<16;++y)for(int x=0;x<16;++x){
        auto ray=StaticShadowGeometry::cubeDirection(face,2*(x+.5f)/16-1,2*(y+.5f)/16-1);
        float expected=2/std::max({std::abs(ray.x),std::abs(ray.y),std::abs(ray.z)});
        assert(std::abs(roomMap.distances[size_t(face*256+y*16+x)]-expected)<1e-4f);
    }
    StaticShadowGeometry redWall;redWall.albedos={{.5f,0,0}};
    redWall.triangles={{{-10,-10,2},{10,-10,2},{10,10,2}},{{-10,-10,2},{10,10,2},{-10,10,2}}};redWall.build();
    PointLight white;white.pos={0,0,0};white.color={1,1,1};white.radius=5;
    auto bounce=bakePointBounce(redWall,{white},16,4,1);assert(!bounce.empty());
    for(const auto& source:bounce){assert(source.light.color.x>.99f&&source.light.color.y==0&&source.light.color.z==0);assert(source.light.pos.z<2&&source.normal.z<-.99f);assert(source.light.intensity>0);}
    auto repeated=bakePointBounce(redWall,{white},16,4,1);assert(repeated.size()==bounce.size());
    for(size_t i=0;i<bounce.size();++i)assert(repeated[i].light.pos.x==bounce[i].light.pos.x&&repeated[i].light.intensity==bounce[i].light.intensity);
    assert(bakePointBounce(redWall,{white},16,4,0).empty());
    StaticShadowGeometry empty;empty.build();assert(bakePointBounce(empty,{white}).empty());
    redWall.albedos[0]={0,0,0};assert(bakePointBounce(redWall,{white}).empty());
    maps={shadow};maps[0].emitterNormal={0,0,-1};g.build(one,2,&maps);
    for(int cell=0;cell<int(g.size.x*g.size.y*g.size.z);++cell)if(g.texels[size_t(cell)].y>0){
        auto meta=g.texels[size_t(int(g.texels[size_t(int(g.texels[size_t(cell)].x)+1)].w))];
        assert(meta.z==1&&g.texels[size_t(int(meta.w))].z==-1);break;
    }
    auto field=bakeDiffuseField(redWall,{white},bounce,2);
    assert(!field.probes.empty()&&field.probes.size()==size_t(field.nx*field.ny*field.nz));
    bool litProbe=false;for(const auto& probe:field.probes)litProbe|=probe.irradiance[0].x>0;
    assert(litProbe);g.build(std::vector<PointLight>{white},2,nullptr,&field);
    assert(g.texels[0].z>0);int probeOffset=int(g.texels[0].z);
    assert(g.texels[size_t(probeOffset+3)].x==4);
    auto cache=encodeLightGrid(g,123);auto cached=decodeLightGrid(cache,123);
    assert(cached.texels.size()==g.texels.size());
    for(size_t i=0;i<g.texels.size();++i){auto a=g.texels[i],b=cached.texels[i];assert(a.x==b.x&&a.y==b.y&&a.z==b.z&&a.w==b.w);}
    rejected=false;try{decodeLightGrid(cache,124);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    cache.back()^=1;rejected=false;try{decodeLightGrid(cache,123);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    rejected=false;try{decodeLightGrid(cache.substr(0,60),123);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    room.albedos={{.5f,.5f,.5f}};
    auto sealed=makeDiffuseVolume(room,{-.5f,-.5f,-.5f},{-.5f,-.5f,-.5f},1);
    bakeProbeEnvironment(room,sealed,{0,1,0},64,20);
    for(const auto& probe:sealed.probes)for(int c=0;c<3;++c)assert(probe.sun[size_t(c)].x==0&&probe.sky[size_t(c)].x==0&&probe.skyVisibility.x==0);
    bakeProbeEnvironment(room,sealed,{0,1,0},64,20,3);
    for(const auto& probe:sealed.probes)for(int c=0;c<3;++c)assert(probe.sun[size_t(c)].x==0&&probe.sky[size_t(c)].x==0);
    rejected=false;try{bakeProbeEnvironment(room,sealed,{0,1,0},64,20,5);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    StaticShadowGeometry floor;floor.albedos={{.8f,0,0}};
    floor.triangles={{{-20,0,-20},{20,0,-20},{20,0,20}},{{-20,0,-20},{20,0,20},{-20,0,20}}};floor.build();
    auto sunny=makeDiffuseVolume(floor,{-.5f,.5f,-.5f},{-.5f,.5f,-.5f},1);
    bakeProbeEnvironment(floor,sunny,{0,1,0},64,20);
    assert(sunny.probes[0].sun[0].x>0&&sunny.probes[0].sky[0].x>0&&sunny.probes[0].sun[1].x==0);
    assert(sunny.occludeAmbient&&sunny.probes[0].skyVisibility.x>0);
    auto open=makeDiffuseVolume(empty,{0,0,0},{0,0,0},1);bakeProbeEnvironment(empty,open,{0,1,0},128,20);
    auto visibility=open.probes[0].skyVisibility;
    assert(std::abs(visibility.x-.5f)<.001f&&std::abs(visibility.z-.5f)<.001f);
    g.build(std::vector<PointLight>{},1,nullptr,&sunny);assert(!g.texels.empty());
    {   // Runtime-consistent sky bounce: a lit floor reflects albedo * (probe sky visibility); sealed rooms stay black.
        auto runtimeSun=makeDiffuseVolume(floor,{-.5f,.5f,-.5f},{-.5f,.5f,-.5f},1);bakeProbeEnvironment(floor,runtimeSun,{0,1,0},64,20,1,true);
        const float vis=runtimeSkyIrradiance(floor,runtimeSun,{-.5f,.01f,-.5f},{0,1,0});
        assert(vis>.4f&&vis<=1.0f&&runtimeSun.probes[0].sky[0].x>0&&runtimeSun.probes[0].sky[1].x==0);
        // Below the probe the floor fills the lower hemisphere: about half the rays return albedo * vis.
        assert(std::abs(runtimeSun.probes[0].sky[0].x-.8f*vis*.5f)<.08f);
        auto runtimeRoom=makeDiffuseVolume(room,{-.5f,-.5f,-.5f},{-.5f,-.5f,-.5f},1);bakeProbeEnvironment(room,runtimeRoom,{0,1,0},64,20,3,true);
        for(const auto& probe:runtimeRoom.probes)for(int c=0;c<3;++c)assert(probe.sky[size_t(c)].x==0&&probe.skyVisibility.x==0);
    }
    std::cout<<"environment probes: open sun, colored bounce, sealed room and cache validation PASS\n";
    field.probes[0].visibility.distances.clear();rejected=false;
    try{g.build(std::vector<PointLight>{white},2,nullptr,&field);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    std::cout<<"one-bounce color transfer, orientation, determinism and black/empty controls PASS\n";
    std::cout<<"static point shadow BVH, cube faces, atlas layout and validation PASS\n";
    std::cout<<"static light grid conservative coverage and validation PASS\n";
    // Transport must move energy into an initially dark receiver without recounting old orders.
    StaticDiffuseField transportField;transportField.nx=2;transportField.ny=transportField.nz=1;transportField.spacing=1;transportField.probes.resize(2);
    for(auto& c:transportField.probes[0].sun)c={1,0,0,0};
    ProbeTransportLink forward;forward.receiver=1;forward.normal={0,1,0};forward.direction={0,0,1};forward.albedo={.5f,.25f,.1f};forward.count=1;forward.sources[0]=0;forward.weights[0]=1;
    std::vector<ProbeTransportLink> links(16,forward);
    auto once=transportField;propagateProbeTransport(once,links,16,1);assert(once.probes[1].sun[0].x==0);
    auto bounced=transportField;propagateProbeTransport(bounced,links,16,3);
    assert(std::abs(bounced.probes[1].sun[0].x-.5f)<1e-6f&&std::abs(bounced.probes[1].sun[1].x-.25f)<1e-6f);
    assert(bounced.probes[0].sun[0].x==1&&bounced.probes[1].sky[0].x==0);
    for(auto& link:links)link.albedo={};
    auto blackTransport=transportField;propagateProbeTransport(blackTransport,links,16,4);assert(blackTransport.probes[1].sun[0].x==0);
    StaticDiffuseField linkField;linkField.spacing=1;linkField.nx=linkField.ny=linkField.nz=1;
    StaticShadowGeometry barrier;barrier.build();links.clear();
    appendProbeTransport(links,barrier,linkField,0,{.25f,.5f,.5f},{1,0,0},{1,0,0},{1,1,1});assert(links.size()==1);
    barrier.triangles={{{.4f,-2,-2},{.4f,2,-2},{.4f,2,2}},{{.4f,-2,-2},{.4f,2,2},{.4f,-2,2}}};barrier.build();links.clear();
    appendProbeTransport(links,barrier,linkField,0,{.25f,.5f,.5f},{1,0,0},{1,0,0},{1,1,1});assert(links.empty());
    // Combining fixed sky/sun must preserve directional RGB and point-light data.
    StaticLightGrid separate;separate.build(std::vector<PointLight>{},1,nullptr,&sunny);
    separate.texels[size_t(separate.texels[0].z)]={.2f,.1f,.3f,.4f};
    auto combined=separate;combined.combineEnvironment({2,3,4},{5,6,7});
    size_t combinedOffset=size_t(combined.texels[0].z);
    for(size_t c=0;c<3;++c){auto a=separate.texels[combinedOffset+100+c],b=separate.texels[combinedOffset+103+c],v=combined.texels[combinedOffset+100+c];
        float x=float(c+2),y=float(c+5);assert(v.x==a.x*x+b.x*y&&v.y==a.y*x+b.y*y&&v.z==a.z*x+b.z*y&&v.w==a.w*x+b.w*y);
    }
    assert((int(combined.texels[0].w)&6)==2);
    rejected=false;try{combined.combineEnvironment({-1,0,0},{});}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    assert(combined.texels[combinedOffset].x==separate.texels[combinedOffset].x);
    std::cout<<"multibounce transport: dark receiver, albedo, bounce orders and wall visibility PASS\n";

    StaticShadowGeometry openAo;
    assert(localDiffuseVisibility(openAo,{0,0,0},{0,1,0},1,64)==1);
    StaticShadowGeometry lidAo;
    lidAo.triangles={{{-10,.1f,-10},{10,.1f,10},{10,.1f,-10}},{{-10,.1f,-10},{-10,.1f,10},{10,.1f,10}}};lidAo.build();
    float covered=localDiffuseVisibility(lidAo,{0,0,0},{0,1,0},1,64);
    assert(covered<.15f&&covered>=0);
    assert(localDiffuseVisibility(lidAo,{0,0,0},{0,-1,0},1,64)==1);
    assert(localDiffuseVisibility(lidAo,{0,0,0},{0,1,0},.05f,64)==1);
    assert(covered==localDiffuseVisibility(lidAo,{0,0,0},{0,1,0},1,64));
    std::cout<<"local AO: open, covered, opposite hemisphere, radius and repeatability PASS\n";

    Model aoModel;aoModel.vertices.resize(3);aoModel.vertices[0].pos={0,0,0};aoModel.vertices[1].pos={1,0,0};aoModel.vertices[2].pos={0,0,1};
    for(auto& v:aoModel.vertices)v.nrm={0,1,0};
    aoModel.indices={0,1,2};aoModel.materials.resize(1);aoModel.meshes.resize(1);
    Primitive aoPrimitive;aoPrimitive.indexCount=3;aoModel.meshes[0].primitives.push_back(aoPrimitive);
    auto sharedAo=aoModel;sharedAo.meshes.push_back(sharedAo.meshes[0]);
    rejected=false;try{bakeMeshOcclusion(sharedAo,1,64);}catch(const std::runtime_error&){rejected=true;}assert(rejected&&sharedAo.vertices[0].color==0xffffffffu);
    auto untouched=aoModel;auto pristine=aoModel;auto aoKey=meshOcclusionKey(aoModel,1,64);
    assert(bakeMeshOcclusion(aoModel,1,64)==3&&aoModel.materials[0].vertexOcclusion);
    auto aoBytes=encodeMeshOcclusion(aoModel,aoKey);decodeMeshOcclusion(untouched,aoBytes,aoKey);
    assert(untouched.materials[0].vertexOcclusion&&untouched.vertices[0].color==aoModel.vertices[0].color);
    rejected=false;try{decodeMeshOcclusion(untouched,aoBytes,aoKey+1);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    {   // Portable key: 1-ulp float noise (FMA contraction across compilers) is accepted, real edits are not.
        const auto cleanBytes=encodeMeshOcclusion(aoModel,aoKey);auto noisy=pristine;noisy.vertices[1].nrm.y=std::nextafter(noisy.vertices[1].nrm.y,2.0f);noisy.vertices[2].pos.x=std::nextafter(noisy.vertices[2].pos.x,-1.0f);
        decodeMeshOcclusion(noisy,cleanBytes,meshOcclusionKey(noisy,1,64));
        auto moved=pristine;moved.vertices[0].pos.y+=.5f;rejected=false;
        try{decodeMeshOcclusion(moved,cleanBytes,meshOcclusionKey(moved,1,64));}catch(const std::runtime_error&){rejected=true;}assert(rejected);
        auto legacy=cleanBytes;legacy[3]='O';rejected=false;
        try{auto again=pristine;decodeMeshOcclusion(again,legacy,aoKey);}catch(const std::runtime_error& e){rejected=std::string(e.what()).find("v1")!=std::string::npos;}assert(rejected);
    }
    aoBytes[28]^=1;rejected=false;try{decodeMeshOcclusion(untouched,aoBytes,aoKey);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    auto invalidAo=aoModel;invalidAo.materials[0].vertexOcclusion=false;invalidAo.vertices[0].color=0x80ffffff;
    rejected=false;try{bakeMeshOcclusion(invalidAo,1,64);}catch(const std::runtime_error&){rejected=true;}assert(rejected&&invalidAo.vertices[0].color==0x80ffffff);
    std::cout<<"mesh AO bake/cache: roundtrip, stale/corrupt rejection and alpha preservation PASS\n";
    {   // Double-sided cloth: front AO in alpha, back AO in red; coloured double-sided stays untouched.
        Model cloth;cloth.vertices.resize(6);
        const float3 p[6]={{0,0,0},{1,0,0},{0,0,1},{-20,.1f,-20},{20,.1f,20},{20,.1f,-20}};
        for(int i=0;i<6;++i){cloth.vertices[size_t(i)].pos=p[i];cloth.vertices[size_t(i)].nrm={0,i<3?1.0f:-1.0f,0};}
        cloth.indices={0,1,2,3,4,5};cloth.materials.resize(1);cloth.materials[0].doubleSided=true;cloth.meshes.resize(1);
        Primitive floorP;floorP.indexCount=3;Primitive lidP;lidP.firstIndex=3;lidP.indexCount=3;
        cloth.meshes[0].primitives={floorP,lidP};
        auto coloured=cloth;coloured.vertices[0].color=0xff8080ffu;
        auto pristineCloth=cloth;const auto clothKey=meshOcclusionKey(cloth,1,64);
        assert(bakeMeshOcclusion(cloth,1,64)==6&&cloth.materials[0].vertexOcclusion&&cloth.materials[0].backOcclusion&&!cloth.materials[0].vertexColors);
        const auto front=cloth.vertices[1].color>>24,back=cloth.vertices[1].color&0xffu;
        assert(front<64&&back==255&&(cloth.vertices[1].color&0xffff00u)==0xffff00u);
        auto clothBytes=encodeMeshOcclusion(cloth,clothKey);assert(clothBytes.substr(0,4)=="AVA3");
        decodeMeshOcclusion(pristineCloth,clothBytes,clothKey);
        assert(pristineCloth.vertices[0].color==cloth.vertices[0].color&&pristineCloth.materials[0].backOcclusion&&!pristineCloth.materials[0].vertexColors);
        assert(bakeMeshOcclusion(coloured,1,64)==0&&!coloured.materials[0].vertexOcclusion&&coloured.vertices[0].color==0xff8080ffu);
        // AVA2 files (no back-face byte) stay readable.
        auto single=pristine;const auto singleKey=meshOcclusionKey(single,1,64);auto baked=single;bakeMeshOcclusion(baked,1,64);
        auto v3=encodeMeshOcclusion(baked,singleKey);std::string v2="AVA2"+v3.substr(4,v3.size()-4-8-baked.materials.size()-baked.vertices.size());
        v2+=v3.substr(v3.size()-8-baked.materials.size(),baked.materials.size());aiverse::Hasher h;h.bytes(v2.data(),v2.size());
        for(int i=0;i<8;++i)v2.push_back(char(h.value()>>(8*i)));
        decodeMeshOcclusion(single,v2,singleKey);assert(single.vertices[0].color==baked.vertices[0].color&&single.materials[0].vertexOcclusion);
    }
    std::cout<<"two-sided mesh AO: front/back channels, AVA3 roundtrip, AVA2 compatibility PASS\n";

    // Probe visibility moments: open, blocked and partially blocked texels; grid flag and cache roundtrip.
    StaticShadowGeometry halfWall;halfWall.albedos={{.5f,.5f,.5f}};
    halfWall.triangles={{{1,-5,.25f},{1,5,.25f},{1,5,5}},{{1,-5,.25f},{1,5,5},{1,-5,5}}};halfWall.build();
    auto moments=halfWall.bakeMoments({0,0,0},3,4,4);
    assert(moments.distances.size()==96&&moments.squares.size()==96&&moments.normals.empty());
    auto texel=[](int face,int x,int y){return size_t(face*16+y*4+x);};
    for(size_t i=0;i<96;++i)assert(moments.squares[i]+1e-4f>=moments.distances[i]*moments.distances[i]);
    float blocked=moments.distances[texel(0,0,1)],partial=moments.distances[texel(0,1,1)],free=moments.distances[texel(0,3,1)];
    assert(blocked>1&&blocked<1.3f&&std::abs(free-3)<1e-5f&&moments.distances[texel(1,1,1)]==3);
    assert(partial>blocked+.5f&&partial<free-.5f&&moments.squares[texel(0,1,1)]-partial*partial>.5f);
    assert(halfWall.bakeMoments({0,0,0},3,4,4).squares==moments.squares);
    auto halfField=makeDiffuseVolume(halfWall,{-.5f,-.5f,-.5f},{-.5f,-.5f,-.5f},1);
    assert(!halfField.probes[0].visibility.squares.empty());
    StaticLightGrid momentGrid;momentGrid.build(std::vector<PointLight>{},1,nullptr,&halfField);
    auto momentHeader=momentGrid.texels[0];assert((int(momentHeader.w)&16)!=0);
    auto firstMoment=momentGrid.texels[size_t(momentHeader.z)+4];
    assert(firstMoment.x==halfField.probes[0].visibility.distances[0]&&firstMoment.y==halfField.probes[0].visibility.squares[0]&&firstMoment.z==0);
    auto momentBytes=encodeLightGrid(momentGrid,77);auto decoded=decodeLightGrid(momentBytes,77);
    assert(decoded.texels.size()==momentGrid.texels.size()&&decoded.texels[size_t(momentHeader.z)+4].y==firstMoment.y&&decoded.texels[0].w==momentHeader.w);
    halfField.probes[0].visibility.normals.resize(96);rejected=false;
    try{momentGrid.build(std::vector<PointLight>{},1,nullptr,&halfField);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    std::cout<<"probe visibility moments: open/blocked/partial texels, grid flag and cache roundtrip PASS\n";

}
