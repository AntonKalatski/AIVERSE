// GPU path of the offline mesh SDF baker (bakeMeshDistanceGrid, MeshDistanceGrid.h), Vulkan / GLES 3.1 / Metal.
// GPU-TWIN: exempt — baked output, not sim state; tolerance-verified. The CPU bake measures distances in double
// and signs them with the solid-angle winding number; GPUs have no portable double, so the GPU path reuses
// SPATIUM's float mesh SDF kernel (engine/spatial/GpuMeshSdf.h: closest triangle over a FloatBoxHierarchy, sign
// from the closest feature's angle-weighted pseudonormal) instead of a second copy of the distance kernel. For the
// meshes the baker accepts (closed, consistently wound, welded) both signs agree away from the surface, so the
// check is: same validation and lattice, every sample within float rounding of the CPU value (test:
// compute_gpu_* "bake", max error <= 2e-6 x lattice extent, sign equal wherever |d| > that bound).
//
// Flow: prepare() validates on the CPU exactly like bakeMeshDistanceGrid (same errors, same lattice) and builds the
// SPATIUM mesh SDF; upload() creates the buffers; encode() records the bake in the current frame; finish() turns
// the read-back values into a MeshDistanceGrid (surface epsilon and distance checks as on the CPU).
#pragma once
#include "MeshDistanceGrid.h"
#include "engine/spatial/GpuMeshSdf.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::bake {

struct GpuMeshDistanceJob {
    MeshDistanceGrid grid;                 // origin, spacing, dimension (samples filled by finish)
    spatial::MeshSdf mesh;
    spatial::GpuSdfParams params{};
    uint32_t triangleCount=0;
    size_t sampleCount()const{return size_t(grid.dimension)*grid.dimension*grid.dimension;}
};

class GpuMeshDistanceGrid {
    spatial::GpuMeshSdf sdf_;
public:
    static bool supported(const gfx::Device& d){return spatial::GpuMeshSdf::supported(d);}
    bool initialize(gfx::Device& d){return sdf_.initialize(d);}
    void shutdown(gfx::Device& d){sdf_.shutdown(d);}

    // Same validation and lattice as bakeMeshDistanceGrid; returns false with error set on rejection.
    static bool prepare(const std::vector<render::float3>& positions,const std::vector<uint32_t>& indices,
                        uint32_t dimension,const render::mat4& transform,GpuMeshDistanceJob& job,std::string& error){
        MeshDistancePrepared prepared;
        if(const char* why=prepareMeshDistanceGrid(positions,indices,dimension,transform,prepared)){error=why;return false;}
        std::vector<std::array<float,3>> points(prepared.points.size());
        for(size_t i=0;i<points.size();++i)points[i]={prepared.points[i].x,prepared.points[i].y,prepared.points[i].z};
        job.mesh.build(points,prepared.indices);
        job.grid=std::move(prepared.grid);
        job.triangleCount=uint32_t(prepared.indices.size()/3);
        job.params.dims={job.grid.dimension,job.grid.dimension,job.grid.dimension,
                         uint32_t(job.mesh.hierarchy().nodes.size())};
        job.params.origin={job.grid.origin.x,job.grid.origin.y,job.grid.origin.z,job.grid.spacing};
        error.clear();
        return true;
    }
    // Buffers for the job: nodes, order, triangles uploaded; values sized for every lattice node.
    static spatial::GpuMeshSdfBuffers upload(gfx::Device& d,const GpuMeshDistanceJob& job){
        auto make=[&](size_t bytes,const void* data){
            gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=std::max<size_t>(bytes,16);bd.data=data;
            return d.createBuffer(bd);
        };
        const auto& h=job.mesh.hierarchy();
        spatial::GpuMeshSdfBuffers b;
        b.nodes=make(h.nodes.size()*sizeof(spatial::GpuBoxNode),h.nodes.data());
        b.order=make(h.order.size()*4,h.order.data());
        b.triangles=make(job.mesh.triangles().size()*sizeof(spatial::MeshSdfTriangle),job.mesh.triangles().data());
        b.values=make(job.sampleCount()*4,nullptr);
        return b;
    }
    static void release(gfx::Device& d,spatial::GpuMeshSdfBuffers& b){
        for(auto* h:{&b.nodes,&b.order,&b.triangles,&b.values})if(h->valid())d.destroyBuffer(*h);
        b={};
    }
    // The bake is split into passes of at most kPassSamples lattice nodes; submit each pass in its own frame
    // (encode(d, job, b, pass) then wait). One long dispatch over a large lattice (64^3 x 4096 triangles) runs
    // past the mobile GPU watchdog on Adreno and loses the device. Values are the same per node either way.
    static constexpr uint32_t kPassSamples=32768;
    static uint32_t passCount(const GpuMeshDistanceJob& job){
        return uint32_t((job.sampleCount()+kPassSamples-1)/kPassSamples);
    }
    bool encode(gfx::Device& d,const GpuMeshDistanceJob& job,const spatial::GpuMeshSdfBuffers& b,uint32_t pass){
        const uint64_t first=uint64_t(pass)*kPassSamples;
        if(first>=job.sampleCount())return false;
        spatial::GpuSdfParams p=job.params;
        p.range={uint32_t(first),uint32_t(std::min<uint64_t>(first+kPassSamples,job.sampleCount())),0u,0u};
        return sdf_.bake(d,b,p,job.triangleCount);
    }
    // Whole lattice in one dispatch: fine for small grids and desktop GPUs; prefer the passes above.
    bool encode(gfx::Device& d,const GpuMeshDistanceJob& job,const spatial::GpuMeshSdfBuffers& b){
        return sdf_.bake(d,b,job.params,job.triangleCount);
    }
    // values: the read-back float per node (x fastest). On error output stays untouched.
    static bool finish(GpuMeshDistanceJob& job,std::vector<float> values,MeshDistanceGrid& output,std::string& error){
        if(values.size()!=job.sampleCount()){error="GPU SDF bake read-back size";return false;}
        const double eps=meshDistanceSurfaceEpsilon(job.grid.spacing);
        for(float& v:values){
            if(!std::isfinite(v)||std::abs(v)>100000){error="invalid baked distance";return false;}
            if(std::abs(double(v))<=eps)v=0;
        }
        MeshDistanceGrid grid=job.grid;
        grid.samples=std::move(values);
        output=std::move(grid);error.clear();
        return true;
    }
};

} // namespace aiverse::bake
