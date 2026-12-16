#pragma once
#include "GpuLiquaMesh.h"

namespace aiverse::fluid {

// Pad by the maximum support (2 radii) so the outer sample ring is dry.
// Keep the lattice stationary as the particles move inside the tank.
inline LiquaMeshGrid liquaSurfaceGrid(render::float3 lo, render::float3 hi, float spacing) {
    if (!(spacing > 0) || !std::isfinite(spacing)) return {};
    const float step = spacing * 0.75f;
    const float pad = 3.5f * spacing;
    auto samples = [&](float extent) -> uint32_t {
        const float cells = (extent + 2 * pad) / step;
        return extent > 0 && cells > 0 && cells <= 63 ? uint32_t(std::ceil(cells)) + 1 : 0;
    };
    return {samples(hi.x-lo.x),samples(hi.y-lo.y),samples(hi.z-lo.z),
            lo-render::float3{pad,pad,pad},step,0.42f};
}

inline constexpr uint32_t kLiquaSurfaceMaxNodes = 32768;

namespace mesh_detail {
// GPU layout conversion for the ordinary 28-byte MeshVertex and uint32 index
// streams. Fixed slots avoid a prefix scan or CPU count readback. The extractor
// zeros unused indices, so the remaining triangles have zero area.
inline std::string packSource(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4","edges"},{"uint","cells"},
        {"uint","vb",false},{"uint","ib",false}}, "uvec4 info;", "", R"S(
if (i>=p.info.x) return;
for (uint k=0u;k<3u;++k) {
    uint v=i*3u+k;
    vec3 pos=edges[v*2u].xyz;
    vec3 normal=edges[v*2u+1u].xyz;
    for (uint j=0u;j<3u;++j) {
        vb[7u*v+j]=floatBitsToUint(pos[j]);
        vb[7u*v+3u+j]=floatBitsToUint(normal[j]);
    }
    vb[7u*v+6u]=p.info.y;
}
for (uint j=0u;j<30u;++j) ib[30u*i+j]=cells[31u*i+1u+j];
)S");
}
} // namespace mesh_detail

// One resident output per view. Call outside passes. The host submits the
// returned buffers in the same frame and shuts down before the device.
class GpuLiquaSurface {
    GpuLiquaMesh mesh_;
    spatial::GpuKernelSet pack_;
    gfx::Device* device_ = nullptr;
    struct Buffer { gfx::BufferHandle handle{}; size_t bytes = 0; };
    Buffer points_, table_, field_, edges_, cells_, vb_, ib_;

    bool reserve(Buffer& b, size_t bytes, const void* data = nullptr) {
        if (b.bytes >= bytes) return true;
        gfx::BufferDesc desc;
        desc.type = gfx::BufferType::Storage;
        desc.size = data ? bytes : std::max(bytes, b.bytes + b.bytes/2);
        desc.data = data;
        auto h = device_->createBuffer(desc);
        if (!h.valid()) return false;
        if (b.handle.valid()) device_->destroyBuffer(b.handle);
        b = {h,desc.size};
        return true;
    }
public:
    ~GpuLiquaSurface() { shutdown(); }
    void shutdown() {
        if (!device_) return;
        for (auto* b : {&points_,&table_,&field_,&edges_,&cells_,&vb_,&ib_}) {
            if (b->handle.valid()) device_->destroyBuffer(b->handle);
            *b = {};
        }
        pack_.shutdown(*device_);
        mesh_.shutdown(*device_);
        device_ = nullptr;
    }
    struct Output { gfx::BufferHandle vb{}, ib{}; uint32_t indexCount = 0; };
    bool encode(gfx::Device& d, const LiquaMeshGrid& g, std::span<const LiquaMeshParticle> particles,
                uint32_t color, Output& out) {
        out = {};
        const auto n = liquaMeshNodes(g,particles.size());
        // WebGPU storage lacks Index usage. Do not request a missing pack shader.
        if (!n || n > kLiquaSurfaceMaxNodes || particles.empty() || !d.frameSerial() ||
            d.info().backend == gfx::Backend::WebGPU || !spatial::gpuKernelSupported(d,4)) return false;
        if (device_ && device_ != &d) return false;
        if (!device_) {
            device_ = &d;
            if (!mesh_.initialize(d) || !pack_.initialize(d,
                {{mesh_detail::packSource(true),mesh_detail::packSource(false),4}},"LIQUA surface")) {
                shutdown();
                return false;
            }
        }
        if (!reserve(points_,particles.size_bytes()) ||
            !reserve(table_,sizeof(liquaMeshCases()),liquaMeshCases().data()) ||
            !reserve(field_,n*sizeof(LiquaMeshSample)) || !reserve(edges_,3*n*sizeof(LiquaMeshVertex)) ||
            !reserve(cells_,n*sizeof(LiquaMeshTriangles)) || !reserve(vb_,3*n*28) || !reserve(ib_,30*n*4))
            return false;
        if (!d.updateStorageBufferChecked(points_.handle,particles.data(),particles.size_bytes()) ||
            !mesh_.encode(d,g,uint32_t(particles.size()),points_.handle,table_.handle,field_.handle,
                          edges_.handle,cells_.handle)) return false;
        const uint32_t params[4]{n,color,0,0};
        if (!pack_.encode(d,0,{edges_.handle,cells_.handle,vb_.handle,ib_.handle},params,sizeof params,n))
            return false;
        out = {vb_.handle,ib_.handle,30*n};
        return true;
    }
};
} // namespace aiverse::fluid
