#pragma once
#include "Math3D.h"
#include "StaticPointShadows.h"
#include "StaticDiffuseField.h"
#include "engine/spatial/SphereCellBins.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace aiverse::render {
// Immutable point lights, binned conservatively in world space. No view-dependent selection.
struct StaticLightGrid {
    std::vector<float4> texels;
    float4 origin{}, size{};
    int maxCellLights=0;
    // Runtime relighting without a rebake (light switches, dimmers): indexLights() finds, for every
    // source light, the texel of each radiance record (one per overlapped cell) and keeps the baked
    // radiance; setLightScale() rewrites only those texels (RGB multiplier of the baked radiance, so
    // intensity and tint). Layout, cell lists and baked shadow maps never change, so a light that is
    // scaled to zero keeps its record and its shadow map. Works on built and on cache-decoded grids.
    std::vector<std::vector<uint32_t>> lightRecords;
    std::vector<float3> bakedRadiance;
    template<class Lights> size_t indexLights(const Lights& lights) {
        lightRecords.assign(lights.size(),{});bakedRadiance.assign(lights.size(),float3{});
        const size_t cells=size_t(size.x)*size_t(size.y)*size_t(size.z);
        if(texels.empty()||cells>texels.size())return 0;
        size_t found=0;
        for(size_t c=0;c<cells;++c){
            const auto header=texels[c];
            if(!(header.x>=0)||!(header.y>0))continue;
            const size_t offset=size_t(header.x),count=size_t(header.y);
            if(offset+2*count>texels.size())continue;
            for(size_t k=0;k<count;++k){
                const auto record=texels[offset+2*k];
                for(size_t i=0;i<lights.size();++i){
                    const auto& l=lights[i];
                    if(record.x!=l.pos.x||record.y!=l.pos.y||record.z!=l.pos.z||record.w!=l.radius)continue;
                    const auto radiance=texels[offset+2*k+1];
                    if(lightRecords[i].empty())bakedRadiance[i]={radiance.x,radiance.y,radiance.z};
                    lightRecords[i].push_back(uint32_t(offset+2*k+1));++found;break;
                }
            }
        }
        return found;
    }
    // Returns false for an unknown light or a nonfinite/negative scale. Appends changed texel indices.
    bool setLightScale(size_t light,float3 scale,std::vector<uint32_t>* changed=nullptr) {
        if(light>=lightRecords.size())return false;
        for(float c:{scale.x,scale.y,scale.z})if(!std::isfinite(c)||c<0||c>1000)return false;
        const float3 r{bakedRadiance[light].x*scale.x,bakedRadiance[light].y*scale.y,bakedRadiance[light].z*scale.z};
        for(uint32_t t:lightRecords[light]){
            auto& texel=texels.at(t);
            if(texel.x==r.x&&texel.y==r.y&&texel.z==r.z)continue;
            texel.x=r.x;texel.y=r.y;texel.z=r.z;      // w: baked shadow offset, unchanged
            if(changed)changed->push_back(t);
        }
        return true;
    }
    // Prepare a fixed-radiance upload copy. Keep the original for later relighting;
    // bind sun=(1,1,1), sky=(0,0,0) afterwards. Point lights remain independently scaled.
    void combineEnvironment(float3 sun,float3 sky) {
        for(auto v:{sun,sky})for(float c:{v.x,v.y,v.z})if(!std::isfinite(c)||c<0||c>10000)throw std::runtime_error("invalid environment radiance");
        if(texels.empty())return;
        const size_t cells=size_t(size.x)*size_t(size.y)*size_t(size.z);
        std::vector<std::pair<size_t,int>> probes;probes.reserve(cells);
        for(size_t i=0;i<cells;++i){auto& header=texels.at(i);int mask=int(header.w);
            if(header.z<=0||(mask&6)==0)continue;
            probes.emplace_back(size_t(header.z),mask);header.w=float((mask&~6)|2);
        }
        std::sort(probes.begin(),probes.end());probes.erase(std::unique(probes.begin(),probes.end()),probes.end());
        const float sunlight[3]={sun.x,sun.y,sun.z},skylight[3]={sky.x,sky.y,sky.z};
        for(auto [offset,mask]:probes)for(size_t c=0;c<3;++c){
            auto a=(mask&2)?texels.at(offset+100+c):float4{};
            auto b=(mask&4)?texels.at(offset+103+c):float4{};
            texels.at(offset+100+c)={a.x*sunlight[c]+b.x*skylight[c],a.y*sunlight[c]+b.y*skylight[c],a.z*sunlight[c]+b.z*skylight[c],a.w*sunlight[c]+b.w*skylight[c]};
        }
    }
    template<class Lights> void build(const Lights& lights,float cellSize,const std::vector<StaticPointShadow>* shadows=nullptr,const StaticDiffuseField* diffuse=nullptr) {
        texels.clear();maxCellLights=0;origin={};size={};lightRecords.clear();bakedRadiance.clear();
        if(lights.empty()&&!diffuse)return;
        if(lights.size()>100000)throw std::runtime_error("too many static point lights");
        if(!std::isfinite(cellSize)||cellSize<.25f)throw std::runtime_error("invalid static light cell size");
        float3 lo{1e9f,1e9f,1e9f},hi{-1e9f,-1e9f,-1e9f};
        for(const auto& l:lights){
            if(l.spot()||!std::isfinite(l.radius)||l.radius<=0||!std::isfinite(l.intensity)||l.intensity<0)throw std::runtime_error("invalid static point light");
            for(float x:{l.pos.x,l.pos.y,l.pos.z,l.color.x,l.color.y,l.color.z})if(!std::isfinite(x))throw std::runtime_error("nonfinite static point light");
            if(l.color.x<0||l.color.y<0||l.color.z<0||l.color.x>1||l.color.y>1||l.color.z>1||l.intensity>1e6f)throw std::runtime_error("static light radiance out of range");
            lo={std::min(lo.x,l.pos.x-l.radius),std::min(lo.y,l.pos.y-l.radius),std::min(lo.z,l.pos.z-l.radius)};
            hi={std::max(hi.x,l.pos.x+l.radius),std::max(hi.y,l.pos.y+l.radius),std::max(hi.z,l.pos.z+l.radius)};
        }
        if(diffuse){
            if(!std::isfinite(diffuse->spacing)||diffuse->spacing<.5f||diffuse->nx<1||diffuse->ny<1||diffuse->nz<1||diffuse->nx>256||diffuse->ny>256||diffuse->nz>256||diffuse->probes.size()!=size_t(diffuse->nx*diffuse->ny*diffuse->nz))throw std::runtime_error("invalid diffuse field");
            for(float component:{diffuse->origin.x,diffuse->origin.y,diffuse->origin.z})if(!std::isfinite(component))throw std::runtime_error("invalid diffuse origin");
            cellSize=diffuse->spacing;lo=diffuse->origin;
            hi=lo+float3{float(diffuse->nx-1),float(diffuse->ny-1),float(diffuse->nz-1)}*cellSize;
        }
        const auto extent=(hi-lo)*(1.0f/cellSize);
        if(extent.x>256||extent.y>256||extent.z>256)throw std::runtime_error("static light grid extent too large");
        int nx=int(std::ceil(extent.x))+1,ny=int(std::ceil(extent.y))+1,nz=int(std::ceil(extent.z))+1;
        if(diffuse){nx=diffuse->nx;ny=diffuse->ny;nz=diffuse->nz;}
        const int cells=nx*ny*nz;if(cells>262144)throw std::runtime_error("static light grid has too many cells");
        std::vector<std::vector<size_t>> bins(size_t(cells),std::vector<size_t>{});
        // SPATIUM dense sphere binning (exact sphere-box test per candidate cell).
        spatial::binSpheresInDenseGrid(lights.size(),[&](size_t i,std::array<float,3>& p,float& r){
            const auto& l=lights[i];p={l.pos.x,l.pos.y,l.pos.z};r=l.radius;
        },{lo.x,lo.y,lo.z},cellSize,{nx,ny,nz},bins);
        std::vector<size_t> shadowOffsets(lights.size());
        size_t end=size_t(cells);for(const auto& bin:bins)end+=2*bin.size();
        if(shadows){
            if(shadows->size()!=lights.size())throw std::runtime_error("point shadow count mismatch");
            for(size_t i=0;i<shadows->size();++i){const auto& shadow=(*shadows)[i];
                if(!shadow.resolution)continue;
                if(shadow.resolution<16||shadow.resolution>256||shadow.distances.size()!=size_t(6*shadow.resolution*shadow.resolution)||!std::isfinite(shadow.bias)||shadow.bias<0)
                    throw std::runtime_error("invalid point shadow map");
                if(!shadow.normals.empty()&&shadow.normals.size()!=shadow.distances.size())throw std::runtime_error("point shadow normal count mismatch");
                for(auto normal:shadow.normals)for(float component:{normal.x,normal.y,normal.z})if(!std::isfinite(component))throw std::runtime_error("invalid shadow normal");
                for(float d:shadow.distances)if(!std::isfinite(d)||d<0)throw std::runtime_error("invalid point shadow distance");
                const float emitterLength=dot(shadow.emitterNormal,shadow.emitterNormal);
                if(!std::isfinite(emitterLength)||(emitterLength>0&&std::abs(emitterLength-1)>1e-3f))throw std::runtime_error("invalid bounce emitter normal");
                shadowOffsets[i]=end;end+=1+shadow.distances.size()+(emitterLength>0?1:0);
            }
        }
        const size_t diffuseOffset=end;
        if(diffuse){
            for(const auto& probe:diffuse->probes){
                const bool moments=!probe.visibility.squares.empty();
                if(probe.visibility.resolution!=4||probe.visibility.distances.size()!=96||(moments?probe.visibility.squares.size()!=96||!probe.visibility.normals.empty():probe.visibility.normals.size()!=96))throw std::runtime_error("invalid diffuse visibility map");
                for(float square:probe.visibility.squares)if(!std::isfinite(square)||square<0)throw std::runtime_error("invalid probe visibility moment");
                for(float c:{probe.skyVisibility.x,probe.skyVisibility.y,probe.skyVisibility.z,probe.skyVisibility.w})if(!std::isfinite(c))throw std::runtime_error("invalid sky visibility");
                for(float distance:probe.visibility.distances)if(!std::isfinite(distance)||distance<0)throw std::runtime_error("invalid probe visibility");
                for(auto n:probe.visibility.normals)for(float c:{n.x,n.y,n.z})if(!std::isfinite(c))throw std::runtime_error("invalid probe plane");
                for(const auto* basis:{&probe.irradiance,&probe.sun,&probe.sky})for(const auto& coefficient:*basis)for(float c:{coefficient.x,coefficient.y,coefficient.z,coefficient.w})if(!std::isfinite(c))throw std::runtime_error("invalid diffuse coefficient");
            }
            end+=size_t(cells)*107;
        }
        if(end>4194304)throw std::runtime_error("static shadow atlas budget exceeded");
        texels.reserve(end);texels.resize(size_t(cells));
        auto decode=[](float c){return c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f);};
        for(int c=0;c<cells;++c){auto& bin=bins[size_t(c)];maxCellLights=std::max(maxCellLights,int(bin.size()));
            if(bin.size()>512||texels.size()+2*bin.size()>4194304)throw std::runtime_error("static light grid budget exceeded: cell="+std::to_string(bin.size())+", texels="+std::to_string(texels.size()));
            int basisMask=diffuse&&diffuse->occludeAmbient?8:0;
            if(diffuse){const auto& p=diffuse->probes[size_t(c)];int bit=1;
                for(const auto* basis:{&p.irradiance,&p.sun,&p.sky}){bool nonzero=false;for(auto v:*basis)nonzero|=v.x!=0||v.y!=0||v.z!=0||v.w!=0;if(nonzero)basisMask|=bit;bit*=2;}
                if(!p.visibility.squares.empty())basisMask|=16;} // 16: moment visibility (otherwise hit planes)
            texels[size_t(c)]={float(texels.size()),float(bin.size()),diffuse?float(diffuseOffset+size_t(c)*107):0,float(basisMask)};
            for(auto i:bin){const auto& l=lights[i];texels.push_back({l.pos.x,l.pos.y,l.pos.z,l.radius});texels.push_back({decode(l.color.x)*l.intensity,decode(l.color.y)*l.intensity,decode(l.color.z)*l.intensity,float(shadowOffsets[i])});}
        }
        if(shadows)for(size_t i=0;i<shadows->size();++i)if(shadowOffsets[i]){
            const auto& shadow=(*shadows)[i];bool emitter=dot(shadow.emitterNormal,shadow.emitterNormal)>0;
            // x: resolution + area source radius in the fraction (metres, < 1; LightShaders.h gridVisibility PCSS).
            const float sourceRadius=i<lights.size()?std::clamp(lights[i].sourceRadius,0.0f,0.99f):0.0f;
            // y: bias; negative (-(bias+1e-6)) requests the fast receiver filter (StaticPointShadow::fastFilter).
            texels.push_back({float(shadow.resolution)+sourceRadius,shadow.fastFilter?-(shadow.bias+1e-6f):shadow.bias,emitter?1.0f:0.0f,emitter?float(texels.size()+1+shadow.distances.size()):0.0f});
            for(size_t j=0;j<shadow.distances.size();++j){auto normal=shadow.normals.empty()?float3{}:shadow.normals[j];texels.push_back({shadow.distances[j],normal.x,normal.y,normal.z});}
            if(emitter)texels.push_back({shadow.emitterNormal.x,shadow.emitterNormal.y,shadow.emitterNormal.z,0});
        }
        if(diffuse)for(const auto& probe:diffuse->probes){
            for(const auto& coefficient:probe.irradiance)texels.push_back(coefficient);
            texels.push_back({4,.03f,0,0});
            if(!probe.visibility.squares.empty())for(size_t i=0;i<96;++i)texels.push_back({probe.visibility.distances[i],probe.visibility.squares[i],0,0});
            else for(size_t i=0;i<96;++i){auto n=probe.visibility.normals[i];float depth=probe.visibility.distances[i];
                int pixel=int(i%16);auto ray=StaticShadowGeometry::cubeDirection(int(i/16),2*((pixel%4)+.5f)/4-1,2*((pixel/4)+.5f)/4-1);
                float plane=depth*dot(n,ray);n=std::abs(plane)>1e-8f?n*(1/plane):float3{};
                texels.push_back({depth,n.x,n.y,n.z});}
            for(const auto& c:probe.sun)texels.push_back(c);
            for(const auto& c:probe.sky)texels.push_back(c);
            texels.push_back(probe.skyVisibility);
        }
        constexpr int width=2048;texels.resize((texels.size()+width-1)/width*width);
        origin={lo.x,lo.y,lo.z,1*(1.0f/cellSize)};size={float(nx),float(ny),float(nz),float(width)};
    }
};
}
