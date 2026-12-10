#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuCascadedShadowCull.h"
#include "engine/spatial/GpuOcclusionRaster.h"
#include "engine/spatial/GpuPortalVisibility.h"
#include <cmath>

namespace aiverse::spatial::test45 {
// Column-major perspective * look-at (GL clip convention).
inline std::array<float,16> viewProjection(std::array<float,3> eye,std::array<float,3> at,float fovY,float aspect,float n,float f){
    auto sub=[](auto a,auto b){return std::array<double,3>{a[0]-b[0],a[1]-b[1],a[2]-b[2]};};
    auto norm=[](std::array<double,3> a){double l=std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);for(auto& x:a)x/=l;return a;};
    auto cr=[](auto a,auto b){return std::array<double,3>{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};};
    auto dt=[](auto a,auto b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];};
    const auto fw=norm(sub(at,eye)),r=norm(cr(fw,std::array<double,3>{0,1,0})),u=cr(r,fw);
    double V[16]={r[0],u[0],-fw[0],0, r[1],u[1],-fw[1],0, r[2],u[2],-fw[2],0, 0,0,0,1};
    const std::array<double,3> e{eye[0],eye[1],eye[2]};
    V[12]=-dt(r,e);V[13]=-dt(u,e);V[14]=dt(fw,e);
    const double t=1/std::tan(fovY/2);
    double P[16]={t/aspect,0,0,0, 0,t,0,0, 0,0,(f+n)/(n-f),-1, 0,0,2*f*n/(n-f),0};
    std::array<float,16> M{};
    for(int c=0;c<4;++c)for(int r2=0;r2<4;++r2){double s=0;for(int k=0;k<4;++k)s+=P[k*4+r2]*V[c*4+k];M[size_t(c*4+r2)]=float(s);}
    return M;
}
inline void runOcclusionRaster(gfx::Device& d){
    if(!GpuOcclusionRaster::supported(d)){std::cout<<"SPATIUM GPU occluder raster SKIP\n";return;}
    GpuOcclusionRaster gr;require(gr.initialize(d),"compile occluder raster",d);
    for(uint32_t sc=0;sc<3;++sc){
        Rng r(100+sc);
        const uint32_t W=sc==0?64:256,H=sc==0?48:144;
        const auto M=viewProjection({0,5,30},{0,2,0},1.0f,float(W)/H,0.5f,200);
        std::vector<std::array<float,4>> pos;std::vector<GpuOcclusionTriangle> tris;std::vector<GpuOccluder> occ;
        CpuOcclusionRaster cpu(W,H);
        const uint32_t count=sc==2?60:12;
        for(uint32_t o=0;o<count;++o){
            const float cx=(r.unit()*2-1)*20,cy=r.unit()*6,cz=(r.unit()*2-1)*20-(sc==1?40:0),ex=0.5f+r.unit()*4,ey=0.5f+r.unit()*4,ez=0.3f+r.unit()*2;
            std::vector<std::array<float,3>> p;std::vector<uint32_t> idx;
            for(int k=0;k<8;++k)p.push_back({cx+((k&1)?ex:-ex),cy+((k&2)?ey:-ey),cz+((k&4)?ez:-ez)});
            const uint32_t faces[6][4]={{0,2,3,1},{4,5,7,6},{0,1,5,4},{2,6,7,3},{0,4,6,2},{1,3,7,5}};
            for(auto& f:faces){idx.insert(idx.end(),{f[0],f[1],f[2],f[0],f[2],f[3]});}
            cpu.addOccluder(p,idx,M);
            GpuOccluder g;g.clipFromObject=M;g.info={uint32_t(tris.size()),12,0,0};
            const uint32_t base=uint32_t(pos.size());
            for(auto& q:p)pos.push_back({q[0],q[1],q[2],0});
            for(size_t t=0;t<idx.size();t+=3)tris.push_back({{base+idx[t],base+idx[t+1],base+idx[t+2],o}});
            occ.push_back(g);
        }
        Buffers b(d);
        GpuOcclusionBuffers gb{b.upload(pos),b.upload(tris),b.upload(occ),b.make(tris.size()*48),
                               b.make(GpuOcclusionRaster::cornerBytes(W,H,count)),b.make(size_t(W)*H*4)};
        GpuOcclusionParams p{};p.info={W,H,count,uint32_t(tris.size())};p.extra={uint32_t(pos.size()),0,0,0};
        submit(d,[&]{return gr.dispatch(d,gb,p);});
        const auto got=b.read<float>(gb.depth,size_t(W)*H);
        size_t equal=0,covered=0;
        for(size_t k=0;k<got.size();++k){
            const float c=cpu.depth()[k];
            require(got[k]>=c,"GPU occluder depth never nearer than CPU, pixel "+std::to_string(k)+" gpu "+std::to_string(got[k])+" cpu "+std::to_string(c),d);
            if(c<1.f)++covered;
            if(got[k]==c||(c<1.f&&got[k]<1.f&&got[k]-c<=1e-5f))++equal;
        }
        require(equal*100>=got.size()*97,"GPU occluder raster matches CPU on >= 97% of pixels",d);
        std::cout<<"  occluder raster "<<W<<"x"<<H<<" occluders="<<count<<": "<<equal<<"/"<<got.size()<<" pixels equal, "<<covered<<" covered on CPU\n";
    }
    gr.shutdown(d);
    std::cout<<"SPATIUM GPU occluder raster parity PASS (conservative twin of CpuOcclusionRaster)\n";
}
inline void runPortals(gfx::Device& d){
    if(!GpuPortalVisibility::supported(d)){std::cout<<"SPATIUM GPU portals SKIP\n";return;}
    GpuPortalVisibility gv;require(gv.initialize(d),"compile portal kernel",d);
    Rng r(7);
    const uint32_t N=12;   // N x N rooms of 10 x 10, doors between neighbours
    PortalGraph g(N*N);
    for(uint32_t y=0;y<N;++y)for(uint32_t x=0;x<N;++x){
        const uint32_t c=y*N+x;
        if(x+1<N&&r.next()%4){const double wx=10.0*(x+1),z0=10.0*y+1+r.unit()*4,z1=z0+1+r.unit()*4;
            g.addPortal(c,c+1,{{wx,0,z0},{wx,3,z0},{wx,3,z1},{wx,0,z1}});}
        if(y+1<N&&r.next()%4){const double wz=10.0*(y+1),x0=10.0*x+1+r.unit()*4,x1=x0+1+r.unit()*4;
            g.addPortal(c,c+N,{{x0,0,wz},{x1,0,wz},{x1,3,wz},{x0,3,wz}});}
    }
    GpuPortalGraph pg;require(packGpuPortalGraph(g,pg),"pack portal graph",d);
    const uint32_t eyesN=600;
    std::vector<GpuPortalEye> eyes(eyesN);std::vector<std::vector<uint32_t>> want(eyesN);
    for(uint32_t e=0;e<eyesN;++e){
        const uint32_t x=r.next()%N,y=r.next()%N;
        const double ex=10.0*x+1+r.unit()*8,ez=10.0*y+1+r.unit()*8,ey=1.5;
        std::vector<PortalGraph::Plane> view;
        if(e%2){   // 90 degree wedge looking along a random heading (two side planes)
            const double h=r.unit()*6.283,c=std::cos(h),s=std::sin(h);
            const double n1[3]={-s+c,0,c+s},n2[3]={s+c,0,-c+s};
            for(auto n:{n1,n2}){PortalGraph::Plane p;p.n={n[0],n[1],n[2]};p.d=-(n[0]*ex+n[2]*ez);view.push_back(p);}
        }
        want[e]=g.visibleCells(y*N+x,{ex,ey,ez},view);
        auto& ge=eyes[e];ge.eye={float(ex),float(ey),float(ez),0};ge.info={y*N+x,uint32_t(view.size()),0,0};
        for(size_t k=0;k<view.size();++k)ge.planes[k]={float(view[k].n[0]),float(view[k].n[1]),float(view[k].n[2]),float(view[k].d)};
    }
    Buffers b(d);
    const uint32_t words=gpuPortalRowWords(N*N);
    const auto eb=b.upload(eyes),cr=b.upload(pg.cellRanges),lb=b.upload(pg.links),vb=b.upload(pg.vertices),rb=b.make(size_t(eyesN)*words*4);
    GpuPortalParams p{};p.info={eyesN,N*N,100000,words};p.tolerance={1e-3f,0,0,0};
    submit(d,[&]{return gv.dispatch(d,eb,cr,lb,vb,rb,p,uint32_t(pg.links.size()),uint32_t(pg.vertices.size()));});
    const auto rows=b.read<uint32_t>(rb,size_t(eyesN)*words);
    uint32_t same=0,overflow=0,extra=0;
    for(uint32_t e=0;e<eyesN;++e){
        const uint32_t* row=&rows[size_t(e)*words];
        if(row[0]&1u){++overflow;continue;}
        std::vector<uint32_t> got;
        for(uint32_t c=0;c<N*N;++c)if(row[1+c/32]&(1u<<(c%32)))got.push_back(c);
        for(uint32_t c:want[e])require(std::binary_search(got.begin(),got.end(),c),"GPU portal set contains CPU cell "+std::to_string(c)+" eye "+std::to_string(e),d);
        if(got==want[e])++same;else extra+=uint32_t(got.size()-want[e].size());
    }
    require(same*100>=(eyesN-overflow)*95&&overflow*20<eyesN,"GPU portal sets equal CPU for >= 95% of eyes",d);
    gv.shutdown(d);
    std::cout<<"SPATIUM GPU portal visibility parity PASS ("<<same<<"/"<<eyesN<<" identical, "<<extra<<" extra cells (superset), "<<overflow<<" CPU fallbacks)\n";
}
inline void runCascades(gfx::Device& d){
    if(!GpuCascadedShadowCull::supported(d)){std::cout<<"SPATIUM GPU cascades SKIP\n";return;}
    GpuCascadedShadowCull gc;require(gc.initialize(d),"compile cascade kernel",d);
    Rng r(9);
    ShadowCamera cam;cam.eye={3,10,5};cam.forward={0.3f,-0.25f,-1};cam.nearZ=0.3f;cam.farZ=300;cam.aspect=16.f/9;
    const CascadedShadowCull csm(cam,{0.4f,-1,0.25f},4,0.75f);
    const auto packed=packGpuCascades(csm);
    const uint32_t n=50000;
    std::vector<GpuBounds> boxes(n);
    for(auto& bx:boxes)for(int a=0;a<3;++a){const float c=(r.unit()*2-1)*320,e=0.1f+r.unit()*6;bx.lo[a]=c-e;bx.hi[a]=c+e;}
    Buffers b(d);
    const auto bb=b.upload(boxes),cb=b.upload(packed),mb=b.make(size_t(n)*4);
    GpuCascadeParams p{};p.info={n,uint32_t(packed.size()),0,0};
    submit(d,[&]{return gc.dispatch(d,bb,cb,mb,p);});
    const auto masks=b.read<uint32_t>(mb,n);
    uint32_t same=0,any=0;
    for(uint32_t k=0;k<n;++k){
        const uint32_t want=csm.casterMask({boxes[k].lo[0],boxes[k].lo[1],boxes[k].lo[2]},{boxes[k].hi[0],boxes[k].hi[1],boxes[k].hi[2]});
        require((masks[k]&want)==want,"GPU cascade mask is a superset, caster "+std::to_string(k),d);
        same+=masks[k]==want;any+=want!=0;
    }
    require(same*1000>=uint64_t(n)*995,"GPU cascade masks equal CPU on >= 99.5%",d);
    gc.shutdown(d);
    std::cout<<"SPATIUM GPU cascaded shadow cull parity PASS ("<<same<<"/"<<n<<" identical masks, "<<any<<" casters needed)\n";
}
} // namespace aiverse::spatial::test45
