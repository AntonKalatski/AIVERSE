#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuMeshSdf.h"
#include "engine/spatial/GpuSdfPrimitiveBvh.h"
#include "engine/spatial/GpuSparseVoxelOctree.h"
#include <cmath>

namespace aiverse::spatial::test45 {
// Closed UV sphere (CCW outward) plus a closed box, both watertight.
inline void testMesh(std::vector<std::array<float,3>>& pos,std::vector<uint32_t>& idx,uint32_t seg){
    const float pi=3.14159265f;
    const uint32_t base=uint32_t(pos.size());
    pos.push_back({0,0,1.5f});
    for(uint32_t r=1;r<seg;++r)for(uint32_t s=0;s<2*seg;++s){
        const float th=pi*float(r)/float(seg),ph=pi*float(s)/float(seg);
        pos.push_back({1.5f*std::sin(th)*std::cos(ph),1.5f*std::sin(th)*std::sin(ph),1.5f*std::cos(th)});
    }
    pos.push_back({0,0,-1.5f});
    const uint32_t ring=2*seg,south=uint32_t(pos.size()-1);
    auto at=[&](uint32_t r,uint32_t s){return base+1+(r-1)*ring+(s%ring);};
    for(uint32_t s=0;s<ring;++s)idx.insert(idx.end(),{base,at(1,s),at(1,s+1)});
    for(uint32_t r=1;r+1<seg;++r)for(uint32_t s=0;s<ring;++s){idx.insert(idx.end(),{at(r,s),at(r+1,s),at(r+1,s+1)});idx.insert(idx.end(),{at(r,s),at(r+1,s+1),at(r,s+1)});}
    for(uint32_t s=0;s<ring;++s)idx.insert(idx.end(),{south,at(seg-1,s+1),at(seg-1,s)});
    const uint32_t b=uint32_t(pos.size());
    for(int k=0;k<8;++k)pos.push_back({2.5f+((k&1)?1.0f:-1.0f),((k&2)?0.7f:-0.7f),((k&4)?1.2f:-1.2f)});
    const uint32_t f[12][3]={{0,2,3},{0,3,1},{4,5,7},{4,7,6},{0,1,5},{0,5,4},{2,6,7},{2,7,3},{0,4,6},{0,6,2},{1,3,7},{1,7,5}};
    for(auto& t:f)idx.insert(idx.end(),{b+t[0],b+t[1],b+t[2]});
}
inline void runMeshSdf(gfx::Device& d){
    if(!GpuMeshSdf::supported(d)){std::cout<<"SPATIUM GPU mesh SDF SKIP\n";return;}
    GpuMeshSdf gs;require(gs.initialize(d),"compile mesh SDF kernels",d);
    std::vector<std::array<float,3>> pos;std::vector<uint32_t> idx;testMesh(pos,idx,24);
    MeshSdf mesh;mesh.build(pos,idx);
    SdfVolume vol;vol.bake(mesh,{-2.5f,-2.5f,-2.5f},0.125f,56,40,40);
    Buffers b(d);
    GpuMeshSdfBuffers mb{b.upload(mesh.hierarchy().nodes),b.upload(mesh.hierarchy().order),b.upload(mesh.triangles()),b.make(vol.values.size()*4)};
    GpuSdfParams p{};p.dims={vol.nx,vol.ny,vol.nz,uint32_t(mesh.hierarchy().nodes.size())};p.origin={vol.origin[0],vol.origin[1],vol.origin[2],vol.h};
    submit(d,[&]{return gs.bake(d,mb,p,uint32_t(mesh.triangles().size()));});
    const auto got=b.read<float>(mb.values,vol.values.size());
    size_t exact=0;
    for(size_t k=0;k<got.size();++k){
        const float w=vol.values[k];
        require(std::fabs(got[k]-w)<=1e-5f*(1+std::fabs(w)),"GPU SDF value "+std::to_string(k)+" gpu "+std::to_string(got[k])+" cpu "+std::to_string(w),d);
        exact+=got[k]==w;
    }
    // Trilinear samples.
    Rng r(17);std::vector<std::array<float,4>> pts(5000);
    for(auto& q:pts)q={r.unit()*7-3,r.unit()*5.5f-3,r.unit()*5.5f-3,0};
    const auto vb=b.upload(vol.values),pb=b.upload(pts),ob=b.make(pts.size()*4);
    GpuSdfParams sp=p;sp.dims[3]=uint32_t(pts.size());
    submit(d,[&]{return gs.sample(d,vb,pb,ob,sp);});
    const auto s=b.read<float>(ob,pts.size());
    for(size_t k=0;k<pts.size();++k){
        const float w=vol.sample({pts[k][0],pts[k][1],pts[k][2]});
        require(std::fabs(s[k]-w)<=1e-5f*(1+std::fabs(w)),"GPU SDF sample "+std::to_string(k),d);
    }
    gs.shutdown(d);
    std::cout<<"SPATIUM GPU mesh SDF parity PASS ("<<got.size()<<" grid points, "<<exact<<" bit-identical, rest within 1e-5; 5000 trilinear samples)\n";
}
inline void runSvo(gfx::Device& d){
    if(!GpuSparseVoxelOctree::supported(d)){std::cout<<"SPATIUM GPU SVO SKIP\n";return;}
    GpuSparseVoxelOctree gv;require(gv.initialize(d),"compile SVO kernel",d);
    for(uint32_t L:{3u,6u,8u}){
        Rng r(300+L);
        const uint32_t side=1u<<L;
        std::vector<SvoVoxel> vox;
        // Terrain-like height field plus scattered blobs: large empty regions.
        for(uint32_t x=0;x<side;++x)for(uint32_t z=0;z<side;++z){
            const uint32_t h=uint32_t((std::sin(x*0.15f)+std::cos(z*0.11f)+2.2f)*side/12);
            for(uint32_t y=0;y<std::min(h,side);++y)if(y+3>=h)vox.push_back({{x,y,z},x*7+y*3+z});
        }
        for(int k=0;k<20;++k){const uint32_t x=r.next()%side,y=r.next()%side,z=r.next()%side;vox.push_back({{x,y,z},99});}
        SparseVoxelOctree svo;svo.build(L,vox);
        std::vector<GpuSvoRay> rays(4000);
        for(auto& ray:rays){
            ray.origin={r.unit()*side*1.6f-0.3f*side,r.unit()*side*1.6f-0.3f*side,r.unit()*side*1.6f-0.3f*side,0};
            ray.dir={r.unit()*2-1,r.unit()*2-1,r.unit()*2-1,side*4.0f};
            if(r.next()%9==0)ray.dir[1]=0;
        }
        Buffers b(d);
        const auto nb=b.upload(svo.nodes()),vb=b.upload(svo.values()),rb=b.upload(rays),ob=b.make(rays.size()*16);
        GpuSvoParams p{};p.info={uint32_t(rays.size()),L,uint32_t(svo.nodes().size()),uint32_t(svo.values().size())};
        submit(d,[&]{return gv.raycast(d,nb,vb,rb,ob,p);});
        const auto out=b.read<std::array<uint32_t,4>>(ob,rays.size());
        uint32_t hits=0,exactT=0;
        for(size_t k=0;k<rays.size();++k){
            const auto want=svo.raycast(rays[k]);const auto got=decodeGpuSvoHit(out[k]);
            // Same voxel and value; the entry time may differ by a few ulp because
            // Vulkan allows inexact float division (Adreno uses it).
            require(got.hit==want.hit&&(!got.hit||(got.voxel==want.voxel&&got.value==want.value&&
                    std::fabs(got.t-want.t)<=1e-5f*(1.f+std::fabs(want.t)))),
                    "GPU SVO ray "+std::to_string(k)+" L="+std::to_string(L),d);
            hits+=want.hit;exactT+=want.hit&&got.t==want.t;
        }
        std::cout<<"  SVO L="<<L<<" nodes="<<svo.nodes().size()<<" voxels="<<svo.values().size()<<": "<<hits<<"/"<<rays.size()
                 <<" rays hit the same voxel, "<<exactT<<" with bit-exact t\n";
    }
    gv.shutdown(d);
    std::cout<<"SPATIUM GPU sparse voxel octree parity PASS\n";
}
inline void runSdfBvh(gfx::Device& d){
    if(!GpuSdfPrimitiveBvh::supported(d)){std::cout<<"SPATIUM GPU SDF BVH SKIP\n";return;}
    GpuSdfPrimitiveBvh gb;require(gb.initialize(d),"compile SDF BVH kernel",d);
    Rng r(55);
    std::vector<GpuSdfPrimitive> prims(3000);
    for(uint32_t k=0;k<prims.size();++k){
        auto& s=prims[k];const float cx=r.unit()*200-100,cy=r.unit()*20,cz=r.unit()*200-100;
        s.a={cx,cy,cz,float(k%3)};
        s.b=k%3==1?std::array<float,4>{0.3f+r.unit()*2,0.3f+r.unit()*2,0.3f+r.unit()*2,0}:std::array<float,4>{cx+r.unit()*4-2,cy+r.unit()*4,cz+r.unit()*4-2,0};
        s.c={k%3==1?r.unit()*0.3f:0.2f+r.unit()*1.5f,0,0,0};
    }
    SdfPrimitiveBvh bvh;bvh.build(prims);
    const uint32_t nq=6000;
    std::vector<std::array<float,4>> q(2*nq);
    for(uint32_t k=0;k<nq;++k){
        q[2*k]={r.unit()*220-110,r.unit()*30-5,r.unit()*220-110,0};
        float dx=r.unit()*2-1,dy=r.unit()*0.6f-0.5f,dz=r.unit()*2-1;const float l=std::sqrt(dx*dx+dy*dy+dz*dz);
        q[2*k+1]={dx/l,dy/l,dz/l,300};
    }
    Buffers b(d);
    const auto nb=b.upload(bvh.hierarchy().nodes),ob=b.upload(bvh.hierarchy().order),pb=b.upload(prims),qb=b.upload(q),rb=b.make(size_t(nq)*16);
    for(uint32_t mode=0;mode<2;++mode){
        GpuSdfQueryParams p{};p.info={nq,uint32_t(bvh.hierarchy().nodes.size()),mode,256};p.trace={1e-3f,0,0,0};
        submit(d,[&]{return gb.dispatch(d,nb,ob,pb,qb,rb,p,uint32_t(prims.size()));});
        const auto res=b.read<std::array<float,4>>(rb,nq);
        uint32_t same=0,near=0;
        for(uint32_t k=0;k<nq;++k){
            const std::array<float,3> o{q[2*k][0],q[2*k][1],q[2*k][2]},dir{q[2*k+1][0],q[2*k+1][1],q[2*k+1][2]};
            if(mode==0){
                const auto w=bvh.distance(o);
                uint32_t id;std::memcpy(&id,&res[k][1],4);
                // Brute force agrees with the CPU BVH.
                if(k<500){float bf=INFINITY;for(const auto& s:prims)bf=std::min(bf,sdfPrimitiveDistance(s,o));require(bf==w.distance,"CPU SDF BVH equals brute force",d);}
                require(std::fabs(res[k][0]-w.distance)<=1e-5f*(1+std::fabs(w.distance)),"GPU SDF BVH distance "+std::to_string(k),d);
                if(id==w.primitive&&res[k][0]==w.distance)++same;else ++near;
            }else{
                const float w=bvh.sphereTrace(o,dir,300);
                const bool ok=res[k][0]==w||(w>=0&&res[k][0]>=0&&std::fabs(res[k][0]-w)<=2e-3f*(1+w));
                if(!ok){   // marches may diverge only where a step lands within float rounding of eps
                    require(++near<=nq/200,"GPU SDF trace "+std::to_string(k)+" gpu "+std::to_string(res[k][0])+" cpu "+std::to_string(w),d);
                }else ++same;
            }
        }
        std::cout<<"  SDF BVH "<<(mode?"trace":"distance")<<": "<<same<<"/"<<nq<<" identical, "<<near<<" within float rounding\n";
    }
    gb.shutdown(d);
    std::cout<<"SPATIUM GPU SDF primitive BVH parity PASS\n";
}
} // namespace aiverse::spatial::test45
