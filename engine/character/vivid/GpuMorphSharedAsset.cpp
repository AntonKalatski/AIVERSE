#include "GpuMorphSharedAsset.h"
#include "GpuMorphMeshShaders.h"
#include "VividComputeShaders.h"
#include "VividComputePipeline.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace aiverse::vivid {
namespace {
constexpr std::size_t kAssetBudget = 512ull*1024ull*1024ull;
bool addBytes(std::size_t count,std::size_t stride,std::size_t& total) noexcept {
    if(!stride || total>kAssetBudget || count>(kAssetBudget-total)/stride)
        return false;
    total+=count*stride;
    return true;
}
// Conservative interval over the exact uploaded CSR gather. For each
// vertex/axis, positive and negative contributions are bounded separately
// for weights in [0,1]. Allow for float products/additions (including
// reassociation/FMA) and round outward on conversion. Refusal disables only
// the optional certificate, not the existing morph asset.
bool positionEnvelope(const SparseMorphLibrary& lib,
        std::span<const render::ModelVertex> vertices,render::float3& lo,render::float3& hi) noexcept {
    const auto offsets=lib.gpuVertexOffsets();const auto links=lib.gpuVertexLinks();
    const auto deltas=lib.gpuDeltas();
    if(vertices.empty()||offsets.size()!=vertices.size()+1||offsets.front()!=0||offsets.back()!=links.size())return false;
    std::array<double,3> lower{1e100,1e100,1e100},upper{-1e100,-1e100,-1e100};
    for(size_t v=0;v<vertices.size();++v){
        const size_t begin=offsets[v],end=offsets[v+1];
        if(end<begin||end>links.size()||end-begin>65536)return false;
        const auto p=vertices[v].pos;
        std::array<double,3> low{p.x,p.y,p.z},high=low,absolute{std::abs(double(p.x)),std::abs(double(p.y)),std::abs(double(p.z))};
        for(size_t i=begin;i<end;++i){
            const auto link=links[i];
            if(link.target>=lib.targets()||link.delta>=deltas.size()||deltas[link.delta].vertex!=v)return false;
            for(size_t axis=0;axis<3;++axis){
                const double d=deltas[link.delta].position[axis];
                if(!std::isfinite(d))return false;
                low[axis]+=std::min(d,0.);high[axis]+=std::max(d,0.);absolute[axis]+=std::abs(d);
            }
        }
        for(size_t axis=0;axis<3;++axis){
            const double slack=2e-6*double(end-begin+1)*(absolute[axis]+1.);
            if(!std::isfinite(low[axis]-slack)||!std::isfinite(high[axis]+slack)||
                std::abs(low[axis]-slack)>1e8||std::abs(high[axis]+slack)>1e8)return false;
            lower[axis]=std::min(lower[axis],low[axis]-slack);
            upper[axis]=std::max(upper[axis],high[axis]+slack);
        }
    }
    const float inf=std::numeric_limits<float>::infinity();
    lo={std::nextafter(float(lower[0]),-inf),std::nextafter(float(lower[1]),-inf),std::nextafter(float(lower[2]),-inf)};
    hi={std::nextafter(float(upper[0]),inf),std::nextafter(float(upper[1]),inf),std::nextafter(float(upper[2]),inf)};
    return true;
}
bool finiteVertex(const render::ModelVertex& vertex) noexcept {
    for(float value : {vertex.pos.x,vertex.pos.y,vertex.pos.z,
                       vertex.nrm.x,vertex.nrm.y,vertex.nrm.z,
                       vertex.tangent.x,vertex.tangent.y,vertex.tangent.z})
        if(!std::isfinite(value) || std::fabs(value)>100000000.0f)return false;
    return true;
}
}

std::shared_ptr<GpuMorphSharedAsset> GpuMorphSharedAsset::create(
        gfx::Device& device,const SparseMorphLibrary& library,
        std::span<const render::ModelVertex> original,std::string* error) {
    // Private constructor prevents accidental stack lifetime bypasses when
    // borrowed by multiple character instances.
    auto asset=std::shared_ptr<GpuMorphSharedAsset>(new GpuMorphSharedAsset());
    if(!asset->initialize(device,library,original)) {
        if(error)*error=asset->lastError();
        return {};
    }
    if(error)error->clear();
    return asset;
}

bool GpuMorphSharedAsset::initialize(gfx::Device& device,
                                    const SparseMorphLibrary& library,
                                    std::span<const render::ModelVertex> vertices) {
    error_.clear();
    if(!device.supportsCompute() || !device.gpuHealthy()) {
        error_="VIVID shared morph: compute unavailable/unhealthy";
        return false;
    }
    if(vertices.empty() || vertices.size()!=library.vertices() ||
       vertices.size()>std::numeric_limits<std::uint32_t>::max() ||
       library.targets()>std::numeric_limits<std::uint32_t>::max() ||
       library.deltas()>std::numeric_limits<std::uint32_t>::max() ||
       library.gpuVertexLinks().size()>std::numeric_limits<std::uint32_t>::max()) {
        error_="VIVID shared morph: vertex/shape/CSR size mismatch";
        return false;
    }
    for(const auto& vertex:vertices)if(!finiteVertex(vertex)) {
        error_="VIVID shared morph: invalid original position/normal/tangent";
        return false;
    }
    std::size_t total=0;
    if(!addBytes(vertices.size(),sizeof(GpuMorphVertex),total) ||
       !addBytes(vertices.size(),sizeof(render::ModelVertex),total) ||
       !addBytes(library.gpuDeltas().size(),sizeof(GpuMorphDelta),total) ||
       !addBytes(library.gpuVertexOffsets().size(),sizeof(std::uint32_t),total) ||
       !addBytes(library.gpuVertexLinks().size(),sizeof(GpuMorphLink),total)) {
        error_="VIVID shared morph: exceeds 512 MiB shared asset budget";
        return false;
    }

    positionEnvelopeValid_=::aiverse::vivid::positionEnvelope(library,vertices,positionLo_,positionHi_);
    // Packing preserves joint/weight bytes; both shaders skip zero weights.
    requiredPaletteSlots_=0;
    for(const auto& v:vertices)for(size_t k=0;k<4;++k)
        if(v.weights[k])requiredPaletteSlots_=std::max(requiredPaletteSlots_,std::uint32_t(v.joints[k])+1u);
    device_=&device;
    morphKernel_=createVividCompute(device,kVividMorphMSL,kVividMorphGLSL,
                                        "VIVID shared morph CSR gather",6);
    if(!morphKernel_.valid()) {
        error_="VIVID shared morph: morph pipeline: "+device.lastError();
        release();return false;
    }
    packKernel_=createVividCompute(device,kVividMeshStreamMSL,kVividMeshStreamGLSL,
                                       "VIVID shared 60B mesh packing",4,true);
    if(!packKernel_.valid()) {
        error_="VIVID shared morph: mesh pipeline: "+device.lastError();
        release();return false;
    }

    std::vector<GpuMorphVertex> packed(vertices.size());
    for(std::size_t i=0;i<vertices.size();++i) {
        MorphVertex cpu{};
        cpu.position={vertices[i].pos.x,vertices[i].pos.y,vertices[i].pos.z};
        cpu.normal={vertices[i].nrm.x,vertices[i].nrm.y,vertices[i].nrm.z};
        cpu.tangent={vertices[i].tangent.x,vertices[i].tangent.y,
                     vertices[i].tangent.z};
        packed[i]=packMorphVertex(cpu);
    }

    auto make=[&](std::size_t slot,const void* source,
                  std::size_t count,std::size_t stride,const char* label) {
        gfx::BufferDesc desc{};
        desc.type=gfx::BufferType::Storage;
        desc.usage=gfx::Usage::Immutable;
        desc.size=count?count*stride:16;
        desc.data=count?source:nullptr;
        desc.label=label;
        data_[slot]=allocateVividComputeBuffer(device,desc);
        return data_[slot].valid();
    };
    if(!make(0,packed.data(),packed.size(),sizeof(GpuMorphVertex),
             "VIVID shared bind pose 48B") ||
       !make(1,library.gpuDeltas().data(),library.gpuDeltas().size(),
             sizeof(GpuMorphDelta),"VIVID shared morph deltas") ||
       !make(2,library.gpuVertexOffsets().data(),
             library.gpuVertexOffsets().size(),sizeof(std::uint32_t),
             "VIVID shared CSR offsets") ||
       !make(3,library.gpuVertexLinks().data(),
             library.gpuVertexLinks().size(),sizeof(GpuMorphLink),
             "VIVID shared CSR links") ||
       !make(4,vertices.data(),vertices.size(),
             sizeof(render::ModelVertex),"VIVID shared 60B original")) {
        error_="VIVID shared morph: GPU upload failed: "+device.lastError();
        release();return false;
    }

    vertexCount_=vertices.size();
    targetCount_=library.targets();
    gpuBytes_=total;
    params_.vertices=static_cast<std::uint32_t>(vertexCount_);
    params_.targets=static_cast<std::uint32_t>(targetCount_);
    params_.deltas=static_cast<std::uint32_t>(library.deltas());
    params_.links=static_cast<std::uint32_t>(library.gpuVertexLinks().size());
    return true;
}

bool GpuMorphSharedAsset::ready() const noexcept {
    if(!device_ || !morphKernel_.valid() || !packKernel_.valid() ||
       !vertexCount_)return false;
    for(const auto& handle:data_)if(!handle.valid())return false;
    return true;
}
GpuMorphUniforms GpuMorphSharedAsset::morphUniforms(bool normalize) const noexcept {
    auto result=params_;
    result.normalizeDirections=normalize?1u:0u;
    return result;
}
GpuMorphMeshParams GpuMorphSharedAsset::meshUniforms() const noexcept {
    GpuMorphMeshParams p{};
    p.vertexCount=static_cast<std::uint32_t>(vertexCount_);
    return p;
}
void GpuMorphSharedAsset::release() noexcept {
    if(device_) {
        for(auto& handle:data_) {
            if(handle.valid())device_->destroyBuffer(handle);
            handle={};
        }
        if(packKernel_.valid())device_->destroyCompute(packKernel_);
        if(morphKernel_.valid())device_->destroyCompute(morphKernel_);
    }
    device_=nullptr;
    morphKernel_={};
    packKernel_={};
    vertexCount_=targetCount_=gpuBytes_=0;
    params_={};positionEnvelopeValid_=false;positionLo_=positionHi_={};requiredPaletteSlots_=0;
}
} // namespace aiverse::vivid
