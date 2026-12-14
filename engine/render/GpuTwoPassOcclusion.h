#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuSceneDrawCommands.h"
#include "../gfx/metal/MetalIndirectInstances.h"
#include "GpuOcclusionVulkan.h"
#include "LumaWeaveHybridDepthPass.h"
#include "../spatial/HzbOcclusion.h"
#include <algorithm>
#include <cstddef>
#include <span>

namespace aiverse::render {

// One owner can require two indirect commands (near and far). Each bit
// represents an offset from slot. Replay only the slots that actually used
// the partition. A failed submission retries the same unpartitioned command,
// retaining its GPU-generated LOD mask. Never submit a successful slot twice.
struct GpuOcclusionSpan {
    static constexpr uint32_t batchMask=UINT32_MAX,batchSize=32,orderedMask=UINT32_MAX-1;
    uint32_t item=0, slot=0, mask=1;
    struct Result { uint32_t issued=0, partitioned=0; };
    template<class Draw>
    Result submit(gfx::BufferHandle partition, gfx::BufferHandle original, Draw draw) const {
        Result result{};
        for (uint32_t n=0;n<2;++n) {
            const uint32_t bit=1u<<n;
            if (!(mask&bit)) continue;
            const size_t offset=(size_t(slot)+n)*sizeof(gfx::DrawIndexedIndirectCommand);
            if (partition.valid() && draw(partition,offset)) result.partitioned|=bit;
            else if (!original.valid() || !draw(original,offset)) continue;
            result.issued|=bit;
        }
        return result;
    }
    static uint32_t count(uint32_t mask) { return (mask&1u)+((mask>>1)&1u); }
};

// Renderer-local history. A previous depth test can only delay a command.
// Only the current view's depth can discard one. The three command lists
// stay on the GPU and preserve the source order, base vertex and LOD.
class GpuTwoPassOcclusion {
    static constexpr uint32_t maxRecords=65536;
    static constexpr uint64_t maxDepthBytes=96ull<<20;
    static_assert(offsetof(GpuPrimitiveDrawRecord,boundsMin)==64);
    static_assert(offsetof(GpuPrimitiveDrawRecord,boundsMax)==80);
    static_assert(sizeof(GpuPrimitiveDrawRecord)%16==0);
    // Farthest-depth reduction and the box test are SPATIUM's HZB
    // (engine/spatial/HzbOcclusion.h, metalTiled convention: 4x4 levels,
    // [0,w] clip). A clear sample or invalid depth makes the cell visible.
    static const std::string& depthMax(){
        static const std::string s=spatial::hzbReduceTextureMsl(spatial::HzbConvention::metalTiled().levelShift);
        return s;
    }
    static const std::string& filter(){
        static const std::string s=std::string(AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Args { uint count,instances,first; int base; uint firstInstance; };
struct Params { float4x4 vp; uint count,levels,stride,late; uint2 extent; };
using Pyramid=array<texture2d<float,access::read>,4>;
)MSL"))+
            "#define HZB_PARAMS ,Pyramid pyramid\n#define HZB_DEPTH(l,q) pyramid[l].read(q).r\n"+
            spatial::hzbHiddenMsl(spatial::HzbConvention::metalTiled())+AIVERSE_MSL_SOURCE(R"MSL(
static bool hidden(device const float4* r, constant Params& u, Pyramid pyramid) {
    return hzbHidden(u.vp*float4x4(r[0],r[1],r[2],r[3]),r[4].xyz,r[5].xyz,u.extent,u.levels,pyramid);
}
kernel void cs_main(device const float4* records [[buffer(0)]],
                    device const Args* original [[buffer(1)]],
                    device Args* early [[buffer(2)]],
                    device Args* late [[buffer(3)]],
                    constant Params& u [[buffer(8)]],
                    Pyramid pyramid [[texture(0)]],
                    uint i [[thread_position_in_grid]],
                    uint tid [[thread_index_in_threadgroup]]) {
    const uint packed=u.late>>1;
    const bool retest=(u.late&1u)!=0;
    const bool active=i<u.count;
    const bool candidate=active && (!retest || late[i].instances!=0);
    Args args=active?original[i]:Args{};
    bool occluded=candidate && args.instances && hidden(records+i*u.stride,u,pyramid);
    const bool front=!retest && args.instances && !occluded;
    const bool back=candidate && args.instances && (retest?!occluded:occluded);
    if(active && !retest) {
        early[i]=args;
        if(!front)early[i].instances=0;
        late[i]=args;
        if(!back)late[i].instances=0;
    } else if(candidate && occluded)late[i].instances=0;

    // Every 64-thread dispatch group reaches the barrier together, including
    // the padded tail. Two independent 32-slot scans preserve raster order.
    if(i-tid>=packed)return;
    threadgroup uint flags[64];
    flags[tid]=uint(front)+(uint(back)<<16);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if(i>=packed)return;
    const uint lane=i&31u, base=i-lane;
    uint prefix=0;
    for(uint k=tid-lane;k<tid;++k)prefix+=flags[k];
    const uint at=((u.count*20u+15u)&~15u)+(base/32u)*(32u+32u*144u);
    device uchar* e=(device uchar*)early+at;
    device uchar* l=(device uchar*)late+at;
    if(lane==31u) {
        uint sums=prefix+flags[tid];
        args.firstInstance=0;
        if(!retest){args.instances=sums&65535u;*(device Args*)e=args;}
        args.instances=sums>>16;*(device Args*)l=args;
    }
    if(front||back) {
        device const float4* src=(device const float4*)((device uchar*)early+65536u*20u)-(packed-i)*9u;
        device float4* dst=(device float4*)((front?e:l)+32u)+(front?(prefix&65535u):(prefix>>16))*9u;
        for(uint k=0;k<9;++k)dst[k]=src[k];
    }
}
)MSL");
        return s;
    }
    hybrid::DepthResources levels_;
    LumaWeaveTextureRetirement retired_;
    gfx::ComputeHandle normalize_{},reduce_{},filter_{};
    gfx::BufferHandle early_{},late_{},input_{},original_{};
    uint64_t fence_=0,history_=0,frame_=0;
    mat4 previous_{},current_{};
    uint32_t count_=0;
    bool split_=false;
    // Reuse unused tails of the two command buffers. No extra allocation or
    // frame-ring lifetime. The early tail also holds the upload for retest.
    uint16_t packed_=0;
    static_assert(sizeof(gfx::DrawIndexedIndirectCommand)==20);
    static constexpr size_t capacity=maxRecords*sizeof(gfx::DrawIndexedIndirectCommand);
    static constexpr size_t block=32+GpuOcclusionSpan::batchSize*144;
    static size_t start(size_t count){return (count*sizeof(gfx::DrawIndexedIndirectCommand)+15)&~size_t(15);}

    bool classify(gfx::Device& d,bool late) {
        if (!d.beginCompute(filter_))return false;
        d.setComputeBuffer(0,input_);d.setComputeBuffer(1,original_);
        d.setComputeBuffer(2,early_);d.setComputeBuffer(3,late_);
        const bool vk=d.info().backend==gfx::Backend::Vulkan||d.info().backend==gfx::Backend::WebGPU;   // WebGPU: same GLSL, WGSL from the pack
        const uint32_t slots=vk?8u:4u;
        for(uint32_t i=0;i<slots;++i)d.setComputeTexture(i,levels_.level(std::min(i,levels_.count()-1)));
        struct Params { mat4 vp; uint32_t count,levels,stride,late,width,height,pad[2]; };
        static_assert(offsetof(Params,width)==80 && sizeof(Params)==96);
        const Params u{late?current_:previous_,count_,levels_.count(),sizeof(GpuPrimitiveDrawRecord)/16,(uint32_t(packed_)<<1)|(late?1u:0u),
                       levels_.sourceKey().width,levels_.sourceKey().height,{}};
        d.setComputeUniforms(&u,vk?offsetof(Params,width):sizeof u);
        bool ok=d.dispatchChecked(count_,1);
        d.endCompute();
        return ok;
    }
public:
    static uint32_t packable(size_t count){
        if(count>maxRecords)return 0;
        return uint32_t(std::min(count/32,(capacity-start(count))/(block+32*144))*32);
    }
    bool packed(uint32_t slot)const{return slot<packed_ && !(slot%32);}
    bool drawPacked(gfx::Device& d,gfx::BufferHandle args,uint32_t slot)const{
        const size_t at=start(count_)+(slot/32)*block;
        return packed(slot)&&gfx::drawMetalIndirectInstances(d,args,at,at+32,32*144);
    }
    // The ordered queue completes earlier draws before the upload blit and
    // compute writes. No mapped CPU writes to in-flight storage.
    bool begin(gfx::Device& d,const GpuSceneDrawCommands& commands,size_t submission,
               size_t count,const mat4& vp,uint32_t width,uint32_t height,std::span<const float> instances={}) {
        auto frame=d.frameSerial();
        if(!frame||frame==frame_||!count||count>maxRecords||!d.gpuHealthy()||
           (d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan&&d.info().backend!=gfx::Backend::WebGPU)||
           !d.supportsResidentCompute()||!d.gpuSubmissionFence())return false;
        split_=false;
        input_=commands.input(frame,submission,count);
        original_=commands.output(frame,submission);
        if(!input_.valid()||!original_.valid())return false;
        retired_.collect(d.gpuCompletedFence(),[&](auto h){d.destroyTexture(h);});
        const bool vk=d.info().backend==gfx::Backend::Vulkan||d.info().backend==gfx::Backend::WebGPU;   // WebGPU: same GLSL, WGSL from the pack
        if(!d.supportsStorageTexture(gfx::PixelFormat::R32F,gfx::TextureDimension::Texture2D))return false;
        const hybrid::ViewResourceKey key{0,0,0,width,height,false};
        if(!levels_.matches(key)){
            history_=0;
            if(!levels_.retire(retired_,fence_)||!levels_.allocate(d,key,maxDepthBytes,true,!vk))return false;
        }
        if(!normalize_.valid()){
            const auto source=std::string("#define READ_DEPTH 1\n")+depthMax();
            normalize_=d.createCompute({source.c_str(),occlusion_vk::depth().c_str(),"Hi-Z depth max",gfx::VulkanComputeLayout::TextureResources,8,8});
        }
        if(!reduce_.valid())
            reduce_=d.createCompute({depthMax().c_str(),occlusion_vk::depth().c_str(),"Hi-Z reduction",gfx::VulkanComputeLayout::TextureResources,8,8});
        if(!filter_.valid())filter_=d.createCompute({filter().c_str(),occlusion_vk::filter().c_str(),"Hi-Z indirect partition"});
        if(!filter_.valid()||!normalize_.valid()||!reduce_.valid())return false;
        gfx::BufferDesc desc{};
        desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
        desc.size=maxRecords*sizeof(gfx::DrawIndexedIndirectCommand);
        desc.label="Hi-Z early";if(!early_.valid())early_=d.createBuffer(desc);
        desc.label="Hi-Z deferred";if(!late_.valid())late_=d.createBuffer(desc);
        if(!early_.valid()||!late_.valid())return false;
        frame_=frame;count_=uint32_t(count);current_=vp;fence_=d.gpuSubmissionFence();
        packed_=0;
        if(!vk && !instances.empty() && history_ && history_+1==frame){
            const uint32_t n=packable(count);
            if(n && instances.size_bytes()==n*144 &&
               d.updateStorageBufferChecked(early_,instances.data(),n*144,capacity-n*144))
                packed_=uint16_t(n);
        }
        split_=history_ && history_+1==frame && classify(d,false);
        history_=0;
        return true;
    }
    gfx::BufferHandle early()const{return split_?early_:gfx::BufferHandle{};}
    // Diagnostics (tests, Studio): the last partition's command buffers and their length. Read them only with
    // readBufferAsync after the frame; instances == 0 marks a command the depth test held back.
    struct Debug { gfx::BufferHandle early, late; uint32_t count=0; uint64_t frame=0; };
    Debug debug()const{return {early_,late_,count_,frame_};}
    // Build from the early opaque pass. If this fails, late_ still contains
    // every postponed command, so the caller must still submit it.
    gfx::BufferHandle finish(gfx::Device& d,gfx::TextureHandle depth) {
        const auto result=split_?late_:gfx::BufferHandle{};
        split_=false;
        gfx::TextureInfo info{};
        if(!depth.valid()||!d.textureInfo(depth,info)||!info.depthReplay||info.sampleCount!=1||info.format!=gfx::PixelFormat::Depth||
           !levels_.matches({0,0,0,uint32_t(info.width),uint32_t(info.height),false}))return result;
        const bool tiled=d.info().backend==gfx::Backend::Metal;
        const auto next=[tiled](uint32_t n){return tiled?(n+3)/4:(n+1)/2;};
        uint32_t w=info.width,h=info.height;
        if(tiled){w=next(w);h=next(h);}
        if(!hybrid::dispatchDepthLevel(d,normalize_,depth,levels_.level(0),w,h,false,false))return result;
        for(uint32_t i=1;i<levels_.count();++i){
            w=next(w);h=next(h);
            if(!hybrid::dispatchDepthLevel(d,reduce_,levels_.level(i-1),levels_.level(i),w,h,false,true))return result;
        }
        history_=frame_;previous_=current_;
        if(result.valid())classify(d,true);
        return result;
    }
    GpuOwnedMemoryStats memory(const gfx::Device& d)const{
        GpuOwnedMemoryCounter stats(d);
        stats.buffer(early_);stats.buffer(late_);
        for(uint32_t i=0;i<levels_.count();++i)stats.texture(levels_.level(i));
        return stats.stats();
    }
    void releaseAfterIdle(gfx::Device& d) {
        levels_.releaseAfterCompletion(d);
        retired_.drainAfterGpuIdle([&](auto h){d.destroyTexture(h);});
        for(auto* h:{&early_,&late_}){if(h->valid())d.destroyBuffer(*h);*h={};}
        for(auto* p:{&normalize_,&reduce_,&filter_}){if(p->valid())d.destroyCompute(*p);*p={};}
        history_=frame_=fence_=0;split_=false;
    }
};
}
