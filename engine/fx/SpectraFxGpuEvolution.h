// SpectraFX particle evolution stage: GPU compute or its CPU twin.
//
// GPU mode (Metal, explicitly selected Vulkan, or OpenGL ES 3.1): positions
// and velocities live in storage buffers, the compute kernel writes an RGBA32F
// position texture that the billboard renderer samples directly (GLES: the
// kernel writes a storage buffer that is copied into that texture on the GPU,
// because portable GLES compute has no RGBA32F image writes). All three
// backends run the same kernel body (SpectraFxComputeShaders.h). Regular
// frames never read particle state back to the CPU.
//
// CPU twin mode (init(..., cpuTwin=true), chosen automatically by
// SpectraFxHybridEmitter when compute is unavailable or the asset asks for
// "cpu"): the SAME seeds are integrated by spectraFxEvolveParticle (the C++
// copy of the compute kernel) and the live particles are uploaded into a
// plain RGBA32F texture ring that the SAME billboard renderer samples. The
// upload is packed (live particles only, back-to-front when a sort view is
// set), so the twin needs neither GPU compaction nor GPU sorting.
// Never execute both simulators for the same emitter in the same frame.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <string>
#include <vector>
#include "../gfx/Gfx.h"
#include "../render/Math3D.h"
#include "SpectraFxComputeShaders.h"
#include "SpectraFxEvolutionKernel.h"
#include "SpectraFxCrystalIdentity.h"

namespace aiverse::fx {

struct SpectraFxGpuSeed {
    render::float3 position{};
    render::float3 velocity{};
    float age = 0;
    float lifetime = 1;
};
struct SpectraFxGpuEnvironment {
    render::float3 acceleration{0,-9.81f,0};
    float damping = 1;
    // World-space horizontal ground plane only; arbitrary terrain, signed
    // distance fields and depth-buffer collision require other modules.
    bool collideGround = false;
    // Best-effort GPU impact notifications (Metal async readback, <=4096
    // slots); the CPU twin reports them directly without readback.
    bool reportImpacts = false;
    float groundHeight = 0;
    float restitution = 0.35f; // vertical bounce [0,1]
    float tangentRetention = 0.8f; // horizontal velocity multiplier [0,1]
};

class SpectraFxGpuEvolution {
public:
    static constexpr uint32_t kMaxParticles = 65536;
    static constexpr uint32_t kTextureWidth = 256;
    // CPU twin texture ring: a texture is rewritten only after the two frames
    // that may still sample it have been submitted (3 frames in flight).
    static constexpr size_t kTwinRing = 3;
    SpectraFxGpuEvolution() = default;
    ~SpectraFxGpuEvolution() = default; // shutdown(device) before Device teardown
    SpectraFxGpuEvolution(const SpectraFxGpuEvolution&) = delete;
    SpectraFxGpuEvolution& operator=(const SpectraFxGpuEvolution&) = delete;

    bool initCapacity(gfx::Device& device,uint32_t capacity,
                      bool enableImpactEvents=false,
                      gfx::ComputeHandle sharedCompute={},
                      bool cpuTwin=false,bool crystalIdentity=false) {
        if(capacity==0 || capacity>kMaxParticles) {
            error_="SpectraFX GPU capacity must be 1..65536";return false;
        }
        std::vector<SpectraFxGpuSeed> dormant(capacity);
        for(auto& seed:dormant) seed.lifetime=0;
        return init(device,dormant,enableImpactEvents,sharedCompute,cpuTwin,crystalIdentity);
    }

    bool init(gfx::Device& device, const std::vector<SpectraFxGpuSeed>& seeds,
              bool enableImpactEvents=false,
              gfx::ComputeHandle sharedCompute={},
              bool cpuTwin=false,bool crystalIdentity=false) {
        shutdown();
        error_.clear();
        if(!cpuTwin && !device.supportsCompute()) {
            error_="SpectraFX GPU compute unsupported; use the CPU twin";
            return false;
        }
        const bool vulkan=!cpuTwin && device.info().backend==gfx::Backend::Vulkan;
        const bool gles=!cpuTwin && device.info().backend==gfx::Backend::GLES3;
        if(vulkan && (enableImpactEvents ||
           !device.supportsStorageTexture(gfx::PixelFormat::RGBA32F,gfx::TextureDimension::Texture2D))) {
            error_="Vulkan evolution requires writable RGBA32F and no impact readback";
            return false;
        }
        if(seeds.empty() || seeds.size()>kMaxParticles) {
            error_="SpectraFX GPU particle count must be 1..65536";
            return false;
        }
        if(!device.supports(gfx::PixelFormat::RGBA32F)) {
            error_="SpectraFX RGBA32F texture unsupported";
            return false;
        }
        std::vector<render::float4> positions, velocities;
        positions.reserve(seeds.size());
        velocities.reserve(seeds.size());
        for(const auto& seed:seeds) {
            if(!validSeed(seed)) {
                error_="SpectraFX GPU seeds must be finite with valid lifetimes";
                return false;
            }
            positions.push_back({seed.position.x,seed.position.y,seed.position.z,seed.age});
            velocities.push_back({seed.velocity.x,seed.velocity.y,seed.velocity.z,seed.lifetime});
        }
        device_=&device;
        count_=uint32_t(seeds.size());
        feedbackEnabled_=enableImpactEvents;
        twin_=cpuTwin;
        gfx::TextureDesc texture;
        texture.width=int(kTextureWidth);
        texture.height=int((count_+kTextureWidth-1)/kTextureWidth);
        texture.format=gfx::PixelFormat::RGBA32F;
        texture.filter=gfx::Filter::Nearest;
        if(crystalIdentity){
            identityEnabled_=true;
            const size_t cells=size_t(kTextureWidth)*size_t(texture.height);
            identitySlots_.assign(cells,{});
            for(uint32_t i=0;i<count_;++i)
                if(seeds[i].lifetime>seeds[i].age)
                    identitySlots_[i]=packCrystalIdentity(nextCrystalIdentity(identitySerial_));
            gfx::TextureDesc ids=texture;
            ids.format=gfx::PixelFormat::RGBA8;
            ids.data=identitySlots_.data();
            ids.label="SpectraFX crystal birth identity";
            identityTexture_=device.createTexture(ids);
            if(!identityTexture_.valid()){
                error_="SpectraFX crystal identity texture allocation failed: "+device.lastError();
                shutdown();return false;
            }
            identityDirty_=true;
            if(twin_){
                identityPacked_.assign(cells,{});
                backupPosition_.reserve(count_);backupVelocity_.reserve(count_);
            }
        }
        if(twin_) {
            cpuPosition_=std::move(positions);
            cpuVelocity_=std::move(velocities);
            upload_.assign(size_t(kTextureWidth)*size_t(texture.height),{});
            texture.label="SpectraFX CPU twin position texture";
            for(auto& t:ring_) {
                texture.data=upload_.data();
                t=device.createTexture(texture);
                if(!t.valid()) {
                    error_="SpectraFX CPU twin texture allocation failed: "+device.lastError();
                    shutdown();
                    return false;
                }
            }
            ringIndex_=0;
            output_=ring_[0];
            drawCount_=0;
            return true;
        }
        // Shared compute program is borrowed, not owned by this batch.
        // Its owner must outlive every emitter and release after their
        // storage resources have been destroyed.
        gles_=gles;
        if(gles){
            // A shared program built for another backend layout cannot be bound here.
            gfx::ComputeDesc cd{kSpectraFxComputeMetal,kSpectraFxComputeGLES,"SpectraFX GPU evolution (GLES)",
                                gfx::VulkanComputeLayout::StorageUniforms,64,1,8,9};
            cd.glesPortable=true;cd.glesBufferMask=0xfu;
            ownsShader_=true;
            shader_=device.createCompute(cd);
        }else{
        ownsShader_=!sharedCompute.valid();
        shader_=sharedCompute.valid()?sharedCompute:
                 device.createCompute({kSpectraFxComputeMetal,
                                       kSpectraFxComputeGLSL,
                                       "SpectraFX GPU evolution"});
        }
        if(!shader_.valid()) {
            error_=device.lastError();
            shutdown();
            return false;
        }
        // Vulkan persistent state uses device-local storage. Slot births are
        // copied into the current command buffer before the next dispatch.
        const auto usage=vulkan?gfx::Usage::Immutable:gfx::Usage::Dynamic;
        position_=device.createBuffer({gfx::BufferType::Storage,usage,
                                       positions.size()*sizeof(render::float4),
                                       positions.data(),"SpectraFX positions"});
        velocity_=device.createBuffer({gfx::BufferType::Storage,usage,
                                       velocities.size()*sizeof(render::float4),
                                       velocities.data(),"SpectraFX velocities"});
        // xyz=impact position, w=1 if this particle hit the ground this dispatch.
        // Readback is opt-in/asynchronous; evolution never waits on the CPU.
        // Metal validates every declared compute binding, so keep one
        // dummy float4 slot when feedback is off. Shader guards all writes
        // with Params.pad. This saves 16*(capacity-1) GPU buffer bytes.
        impacts_=device.createBuffer({gfx::BufferType::Storage,gfx::Usage::Immutable,
                                      size_t(enableImpactEvents?count_:1) *
                                          sizeof(render::float4),
                                      nullptr,"SpectraFX impact events"});
        texture.storage=!gles;
        texture.label="SpectraFX GPU position texture";
        output_=device.createTexture(texture);
        if(gles){
            // One vec4 per texel, 256 texels per row: the copy layout is tight.
            const auto layout=gfx::rgbaCopyLayout(int(kTextureWidth),texture.height,sizeof(render::float4));
            if(!layout||layout.rowPitchBytes!=kTextureWidth*sizeof(render::float4)){
                error_="SpectraFX GLES render buffer layout unsupported";shutdown();return false;
            }
            renderOut_=device.createBuffer({gfx::BufferType::Storage,gfx::Usage::Immutable,layout.bytes,
                                            nullptr,"SpectraFX GLES render positions"});
            if(!renderOut_.valid()){
                error_="SpectraFX GLES render buffer allocation failed: "+device.lastError();shutdown();return false;
            }
        }
        if(!position_.valid() || !velocity_.valid() || !impacts_.valid() || !output_.valid()) {
            error_="SpectraFX GPU buffer/texture allocation failed: "+device.lastError();
            shutdown();
            return false;
        }
        drawCount_=count_;
        return true;
    }

    // Write/recycle one slot. GPU mode: at a GPU-buffer update safe point,
    // before compute dispatch and with no render/compute pass open.
    // Lifetime zero marks the slot dormant (billboard alpha zero).
    // Writes are queued and uploaded at the start of the next step(): only
    // the compute kernel reads these buffers (drawing samples the texture it
    // writes), so deferring them is invisible. Runs of consecutive written
    // slots go up as one range per buffer; a range never spans a slot that
    // was not written this frame, so GPU-evolved state is never overwritten.
    bool writeSlot(uint32_t slot,const SpectraFxGpuSeed& seed) {
        if(!ready() || slot>=count_ || !validSeed(seed)) return false;
        const render::float4 a{seed.position.x,seed.position.y,seed.position.z,seed.age};
        const render::float4 v{seed.velocity.x,seed.velocity.y,seed.velocity.z,seed.lifetime};
        // This API writes/recycles a slot; a live write is a new visual
        // birth, not a velocity-only edit. Keep the ID unchanged between
        // writes and publish it only with the corresponding positions.
        if(identityEnabled_){
            identitySlots_[slot]=packCrystalIdentity(seed.lifetime>seed.age?
                nextCrystalIdentity(identitySerial_):0u);
            identityDirty_=true;
        }
        if(twin_) {
            cpuPosition_[slot]=a;
            cpuVelocity_[slot]=v;
            return true;
        }
        if(pendingIndex_.size()!=count_) pendingIndex_.assign(count_,kNoPending);
        uint32_t& at=pendingIndex_[slot];
        if(at==kNoPending) {          // last write of a slot in a frame wins
            at=uint32_t(pending_.size());
            pending_.push_back({slot,a,v});
        } else {
            pending_[at].position=a;pending_[at].velocity=v;
        }
        return true;
    }
    // Uploads queued slot writes now (step() does this itself). False when
    // the RHI cannot update shared buffers yet; the queue is kept.
    bool flushWrites() {
        if(pending_.empty()) return true;
        if(!ready() || !device_->canUpdateSharedBuffers()) return false;
        std::sort(pending_.begin(),pending_.end(),
                  [](const PendingWrite& x,const PendingWrite& y){return x.slot<y.slot;});
        // A checked partial failure leaves the entire queue pending. Repair
        // the slot -> index map now, so new writes before retry remain safe.
        const bool checked=identityEnabled_ || device_->info().backend==gfx::Backend::Vulkan;
        if(checked)for(size_t k=0;k<pending_.size();++k)
            pendingIndex_[pending_[k].slot]=uint32_t(k);
        for(size_t i=0;i<pending_.size();) {
            size_t j=i+1;
            while(j<pending_.size() && pending_[j].slot==pending_[j-1].slot+1) ++j;
            runPosition_.clear();runVelocity_.clear();
            for(size_t k=i;k<j;++k) {
                runPosition_.push_back(pending_[k].position);
                runVelocity_.push_back(pending_[k].velocity);
            }
            const size_t offset=size_t(pending_[i].slot)*sizeof(render::float4);
            const size_t bytes=runPosition_.size()*sizeof(render::float4);
            if(checked){
                // Do not publish a new birth if its paired storage writes
                // were rejected. Retain all ranges for an idempotent retry.
                if(!device_->updateStorageBufferChecked(position_,runPosition_.data(),bytes,offset)||
                   !device_->updateStorageBufferChecked(velocity_,runVelocity_.data(),bytes,offset))
                    return false;
            }else{
                device_->updateBuffer(position_,runPosition_.data(),bytes,offset);
                device_->updateBuffer(velocity_,runVelocity_.data(),bytes,offset);
            }
            ++uploadRanges_;
            i=j;
        }
        for(const auto& w:pending_) pendingIndex_[w.slot]=kNoPending;
        pending_.clear();
        return true;
    }
    uint32_t pendingWrites() const {return uint32_t(pending_.size());}
    // Buffer range uploads issued by flushWrites() since init (diagnostics).
    uint64_t uploadRanges() const {return uploadRanges_;}

    // Within beginFrame/endFrame, outside a render pass; dt is limited so that
    // a paused or stalled game cannot explode visual-only velocity integration.
    bool step(float dt,const SpectraFxGpuEnvironment& env={}) {
        if(!ready()) {error_="SpectraFX GPU stage not initialized";return false;}
        if(env.reportImpacts && !feedbackEnabled_) {
            error_="GPU impact feedback was not allocated at initialization";
            return false;
        }
        if(!std::isfinite(dt) || dt<0 || dt>0.1f || !finite(env.acceleration) ||
           !std::isfinite(env.damping) || env.damping<0 || env.damping>1 ||
           !std::isfinite(env.groundHeight) ||
           !std::isfinite(env.restitution) || env.restitution<0 || env.restitution>1 ||
           !std::isfinite(env.tangentRetention) ||
           env.tangentRetention<0 || env.tangentRetention>1) {
            error_="SpectraFX invalid GPU evolution parameters";
            return false;
        }
        if(twin_) return stepTwin(dt,env);
        struct alignas(16) Parameters {
            uint32_t count;
            float dt;
            float damping;
            float pad;
            render::float4 acceleration;
            // x=floorY, y=restitution, z=tangent retention, w=enabled
            render::float4 ground;
        };
        static_assert(sizeof(Parameters)==48);
        const Parameters params{count_,dt,env.damping,
                                env.reportImpacts?1.0f:0.0f,
                                {env.acceleration.x,env.acceleration.y,
                                 env.acceleration.z,0},
                                {env.groundHeight,env.restitution,
                                 env.tangentRetention,env.collideGround?1.0f:0.0f}};
        if(identityEnabled_){
            identityReady_=false;
            if(!device_->canUpdateSharedBuffers()){
                error_="SpectraFX crystal identity update requires a safe point";return false;
            }
        }
        if(!flushWrites()) {
            error_="SpectraFX GPU slot writes cannot be uploaded yet";
            return false;
        }
        if(identityEnabled_&&identityDirty_){
            if(!uploadIdentity(identitySlots_,identityRows())){
                error_="SpectraFX crystal identity upload failed: "+device_->lastError();return false;
            }
            identityDirty_=false;
        }
        if(!device_->beginCompute(shader_)) {
            error_="SpectraFX compute must run inside frame, outside render pass";
            return false;
        }
        device_->setComputeBuffer(0,position_);
        device_->setComputeBuffer(1,velocity_);
        device_->setComputeBuffer(2,impacts_);
        const bool vulkan=device_->info().backend==gfx::Backend::Vulkan;
        bool bound=true;
        if(gles_)device_->setComputeBuffer(3,renderOut_);
        else if(vulkan)bound=device_->bindComputeStorageTexture(0,output_);
        else device_->setComputeTexture(0,output_);
        device_->setComputeUniforms(&params,sizeof(params));
        const bool encoded=bound && device_->dispatchChecked(count_);
        device_->endCompute();
        if(!encoded) {
            error_="SpectraFX evolution dispatch failed: "+device_->lastError();
            return false;
        }
        if(gles_){
            gfx::BufferTextureCopy2D copy;
            copy.width=int(kTextureWidth);copy.height=identityRowsFor(count_);
            copy.rowPitchBytes=kTextureWidth*sizeof(render::float4);copy.bytesPerPixel=sizeof(render::float4);
            if(!device_->copyStorageBufferToTexture2D(renderOut_,output_,copy)){
                error_="SpectraFX GLES position copy failed: "+device_->lastError();
                return false;
            }
        }
        if(identityEnabled_)identityReady_=true;
        return true;
    }

    // CPU twin: back-to-front order for the next upload (alpha blending).
    // A zero forward vector keeps slot order. GPU mode ignores this; the
    // GPU alpha sort stage (SpectraFxGpuAlphaSort) handles it there.
    void setTwinSortView(render::float3 eye,render::float3 forward) {
        sortEye_=eye;
        sortForward_=forward;
    }
    // Re-pack the CPU twin texture for a new camera without advancing time.
    bool repackTwin() {
        if(!twin_ || !ready()) return false;
        return uploadTwin();
    }

    // Device-owned output is usable by compatible shaders after compute ends.
    // No synchronous CPU readback is required for regular rendering.
    gfx::TextureHandle positionTexture() const {return output_;}
    bool crystalIdentityAllocated() const {return identityEnabled_&&identityTexture_.valid();}
    bool crystalIdentityReady() const {return crystalIdentityAllocated()&&identityReady_;}
    gfx::TextureHandle crystalIdentityTexture() const {
        return crystalIdentityReady()?identityTexture_:gfx::TextureHandle{};
    }
    gfx::BufferHandle positionBuffer() const {return position_;}
    gfx::BufferHandle velocityBuffer() const {return velocity_;}
    // 16 bytes per particle, bounded to the RHI's 64-KiB async readback.
    gfx::BufferHandle impactBuffer() const {return impacts_;}
    // GLES only: the kernel's render output before the copy into positionTexture() (tests/diagnostics).
    gfx::BufferHandle renderBuffer() const {return renderOut_;}
    bool impactReadbackEligible() const {
        return ready() && !twin_ && feedbackEnabled_ && count_<=4096;
    }
    bool impactFeedbackAllocated() const {return feedbackEnabled_;}
    // CPU twin: ground hits of the last step as (slot, position), no readback.
    struct TwinImpact { uint32_t slot; render::float3 position; };
    const std::vector<TwinImpact>& twinImpacts() const {return twinImpacts_;}
    // Nominal RHI payload bytes only: excludes driver heaps, pipeline
    // caches, alignment, transient staging and GPU allocator overhead.
    uint64_t nominalGpuBytes() const {
        if(!ready()) return 0;
        const uint64_t cells=uint64_t(kTextureWidth)*
            ((uint64_t(count_)+kTextureWidth-1)/kTextureWidth);
        const uint64_t ids=identityEnabled_?cells*sizeof(SpectraFxCrystalIdentityTexel):0;
        if(twin_) return uint64_t(kTwinRing)*cells*sizeof(render::float4)+ids;
        return ids+uint64_t(gles_?cells:0)*sizeof(render::float4)+uint64_t(2)*count_*sizeof(render::float4) +
               uint64_t(feedbackEnabled_?count_:1)*sizeof(render::float4) +
               cells*sizeof(render::float4);
    }
    uint32_t count() const {return count_;}
    // Instances the billboard renderer must draw: the full slot range on the
    // GPU (dead slots have alpha 0), the packed live range for the CPU twin.
    uint32_t drawCount() const {return drawCount_;}
    bool cpuTwin() const {return twin_;}
    // CPU twin state for tests/diagnostics (empty in GPU mode).
    const std::vector<render::float4>& twinPositionAge() const {return cpuPosition_;}
    const std::vector<render::float4>& twinVelocityLife() const {return cpuVelocity_;}
    bool ready() const {
        if(twin_) return device_ && output_.valid() && !cpuPosition_.empty();
        return device_ && shader_.valid() && position_.valid() &&
               velocity_.valid() && impacts_.valid() && output_.valid();
    }
    const std::string& lastError() const {return error_;}

    void shutdown() {
        if(device_) {
            if(identityTexture_.valid())device_->destroyTexture(identityTexture_);
            if(impacts_.valid()) device_->destroyBuffer(impacts_);
            if(renderOut_.valid()) device_->destroyBuffer(renderOut_);
            if(twin_) {
                for(auto& t:ring_) if(t.valid()) device_->destroyTexture(t);
            } else if(output_.valid()) device_->destroyTexture(output_);
            if(position_.valid()) device_->destroyBuffer(position_);
            if(velocity_.valid()) device_->destroyBuffer(velocity_);
            if(ownsShader_ && shader_.valid()) device_->destroyCompute(shader_);
        }
        device_=nullptr;
        shader_={};position_={};velocity_={};impacts_={};renderOut_={};output_={};count_=0;gles_=false;
        ring_={};
        identityTexture_={};identityEnabled_=identityReady_=identityDirty_=false;
        identitySerial_=0;identitySlots_.clear();identityPacked_.clear();
        backupPosition_.clear();backupVelocity_.clear();
        drawCount_=0;
        cpuPosition_.clear();cpuVelocity_.clear();upload_.clear();
        order_.clear();twinImpacts_.clear();
        feedbackEnabled_=false;
        ownsShader_=false;
        twin_=false;
        pending_.clear();pendingIndex_.clear();uploadRanges_=0;
    }

private:
    static bool finite(render::float3 value) {
        return std::isfinite(value.x)&&std::isfinite(value.y)&&std::isfinite(value.z);
    }
    static bool validSeed(const SpectraFxGpuSeed& seed) {
        return finite(seed.position) && finite(seed.velocity) &&
               std::isfinite(seed.age) && std::isfinite(seed.lifetime) &&
               seed.age>=0 && seed.lifetime>=0 && seed.age<=seed.lifetime;
    }
    static int identityRowsFor(uint32_t count) {return int((count+kTextureWidth-1)/kTextureWidth);}
    int identityRows() const {return identityRowsFor(count_);}
    bool uploadIdentity(const std::vector<SpectraFxCrystalIdentityTexel>& texels,int rows){
        gfx::TextureUploadDesc u{};
        u.width=int(kTextureWidth);u.height=rows;
        u.rowPitchBytes=int(kTextureWidth*sizeof(SpectraFxCrystalIdentityTexel));
        u.data=texels.data();
        // Ordered checked texture writes rather than CPU replaceRegion:
        // same-frame camera repacks must not overwrite earlier GPU readers.
        return rows>0&&device_->canUpdateSharedBuffers()&&device_->updateTextureRegion(identityTexture_,u);
    }
    bool stepTwin(float dt,const SpectraFxGpuEnvironment& env) {
        if(identityEnabled_){
            if(!device_->canUpdateSharedBuffers())return false;
            backupPosition_=cpuPosition_;backupVelocity_=cpuVelocity_;
        }
        SpectraFxEvolutionParams p;
        p.dt=dt;p.damping=env.damping;p.acceleration=env.acceleration;
        p.collideGround=env.collideGround;p.groundHeight=env.groundHeight;
        p.restitution=env.restitution;p.tangentRetention=env.tangentRetention;
        twinImpacts_.clear();
        remaining_.resize(count_);
        for(uint32_t i=0;i<count_;++i) {
            float remaining=0;
            const bool hit=spectraFxEvolveParticle(cpuPosition_[i],cpuVelocity_[i],
                                                   p,remaining);
            remaining_[i]=remaining;
            if(hit && env.reportImpacts && twinImpacts_.size()<512)
                twinImpacts_.push_back({i,{cpuPosition_[i].x,cpuPosition_[i].y,
                                           cpuPosition_[i].z}});
        }
        if(uploadTwin())return true;
        if(identityEnabled_){
            // Slot allocator advances age only after a successful step.
            // Roll back the CPU twin's candidate state on failed upload.
            cpuPosition_.swap(backupPosition_);cpuVelocity_.swap(backupVelocity_);
            twinImpacts_.clear();
        }
        return false;
    }
    bool uploadTwin() {
        // Pack live particles (alpha > 0) first; dormant/expired slots are
        // not drawn at all, unlike the GPU full-range draw.
        if(identityEnabled_){
            identityReady_=false;
            if(!device_->canUpdateSharedBuffers())return false;
        }
        order_.clear();
        if(remaining_.size()!=count_) remaining_.assign(count_,0.0f);
        for(uint32_t i=0;i<count_;++i) {
            const auto& v=cpuVelocity_[i];
            const auto& a=cpuPosition_[i];
            if(v.w>0.0f && a.w<v.w) {
                remaining_[i]=std::clamp((v.w-a.w)/v.w,0.0f,1.0f);
                if(remaining_[i]>0.0f) order_.push_back(i);
            }
        }
        const float fl=render::length(sortForward_);
        if(fl>1e-6f && order_.size()>1) {
            const render::float3 f=sortForward_*(1.0f/fl);
            auto depth=[&](uint32_t i) {
                const auto& a=cpuPosition_[i];
                return (a.x-sortEye_.x)*f.x+(a.y-sortEye_.y)*f.y+(a.z-sortEye_.z)*f.z;
            };
            std::stable_sort(order_.begin(),order_.end(),[&](uint32_t l,uint32_t r) {
                return depth(l)>depth(r); // farthest first
            });
        }
        drawCount_=uint32_t(order_.size());
        if(drawCount_==0){
            if(identityEnabled_)identityReady_=true;
            return true;
        }
        for(uint32_t k=0;k<drawCount_;++k) {
            const uint32_t i=order_[k];
            const auto& a=cpuPosition_[i];
            upload_[k]={a.x,a.y,a.z,remaining_[i]};
            if(identityEnabled_)identityPacked_[k]=identitySlots_[i];
        }
        const size_t nextRing=(ringIndex_+1)%kTwinRing;
        const int rows=int((drawCount_+kTextureWidth-1)/kTextureWidth);
        if(identityEnabled_){
            gfx::TextureUploadDesc u{};
            u.width=int(kTextureWidth);u.height=rows;
            u.rowPitchBytes=int(kTextureWidth*sizeof(render::float4));u.data=upload_.data();
            // The position and ID uploads follow the same order_ map.
            // Never draw an incomplete pair if either checked upload fails.
            if(!device_->updateTextureRegion(ring_[nextRing],u)||
               !uploadIdentity(identityPacked_,rows)){
                error_="SpectraFX crystal twin publication failed: "+device_->lastError();return false;
            }
            identityReady_=true;
        }else device_->updateTexture(ring_[nextRing],0,0,int(kTextureWidth),rows,upload_.data(),
                                    int(kTextureWidth*sizeof(render::float4)));
        ringIndex_=nextRing;output_=ring_[ringIndex_];
        return true;
    }
    gfx::Device* device_=nullptr;
    gfx::ComputeHandle shader_;
    gfx::BufferHandle position_,velocity_,impacts_,renderOut_;
    bool gles_=false;
    gfx::TextureHandle output_,identityTexture_;
    bool identityEnabled_=false,identityReady_=false,identityDirty_=false;
    uint32_t identitySerial_=0;
    std::vector<SpectraFxCrystalIdentityTexel> identitySlots_,identityPacked_;
    std::vector<render::float4> backupPosition_,backupVelocity_;
    std::array<gfx::TextureHandle,kTwinRing> ring_{};
    size_t ringIndex_=0;
    uint32_t count_=0;
    uint32_t drawCount_=0;
    bool feedbackEnabled_=false;
    bool ownsShader_=false;
    bool twin_=false;
    std::vector<render::float4> cpuPosition_,cpuVelocity_,upload_;
    std::vector<float> remaining_;
    std::vector<uint32_t> order_;
    std::vector<TwinImpact> twinImpacts_;
    render::float3 sortEye_{},sortForward_{};
    std::string error_;
    struct PendingWrite {uint32_t slot;render::float4 position,velocity;};
    static constexpr uint32_t kNoPending=~0u;
    std::vector<PendingWrite> pending_;
    std::vector<uint32_t> pendingIndex_;      // slot -> index in pending_
    std::vector<render::float4> runPosition_,runVelocity_;
    uint64_t uploadRanges_=0;
};
} // namespace aiverse::fx
