// RtScene: per-frame TLAS of what Renderer3D draws, BLAS cache, compaction, debug view.
// See RtScene.h for the contract with rt/materials.
#include "RtScene.h"
#include "RtDebugShaders.h"
#include "RtDebugShadersMetal.h"
#include "../gfx/RayTracing.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>

namespace aiverse::render {
namespace {

uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdull;
}

class DeviceRtBackend final : public RtAccelBackend {
public:
    explicit DeviceRtBackend(gfx::Device& d) : dev_(d), budget_(d.acquireGpuAllocationBudget()) {}
    bool supported() const override { return dev_.info().rayTracing; }
    gfx::AccelerationStructureHandle createBlas(const gfx::BottomLevelAccelDesc& d) override { return dev_.createBottomLevelAccel(d); }
    gfx::AccelerationStructureHandle createTlas(const gfx::TopLevelAccelDesc& d) override { return dev_.createTopLevelAccel(d); }
    bool refitBlas(gfx::AccelerationStructureHandle h, const gfx::BottomLevelAccelDesc& d) override {
        return dev_.refitBottomLevelAccel(h, d);
    }
    bool buildTlas(gfx::AccelerationStructureHandle h, const gfx::AccelInstance* in, uint32_t n, bool refit) override {
        return dev_.buildTopLevelAccel(h, in, n, refit);
    }
    bool compact(gfx::AccelerationStructureHandle h) override { return dev_.compactBottomLevelAccel(h); }
    void destroy(gfx::AccelerationStructureHandle h) override { dev_.destroyAccel(h); }
    bool info(gfx::AccelerationStructureHandle h, gfx::AccelStructureInfo& out) const override { return dev_.accelInfo(h, out); }
    uint64_t submissionFence() const override { return dev_.gpuSubmissionFence(); }
    uint64_t completedFence() const override { return dev_.gpuCompletedFence(); }
    bool reserve(size_t bytes) override {
        if (!budget_) return true;   // no shared ledger: unlimited, as for other presentation clients
        budget_->collect(dev_.gpuCompletedFence());
        return budget_->reserve(bytes);
    }
    void retire(size_t bytes, uint64_t fence) override {
        if (budget_ && bytes) budget_->retire(bytes, fence ? fence : gfx::GpuAllocationBudget::unknownFence);
    }
private:
    gfx::Device& dev_;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
};

bool sameTransform(const gfx::AccelInstance& a, const gfx::AccelInstance& b) {
    return std::memcmp(a.transform, b.transform, sizeof a.transform) == 0;
}

} // namespace

const char* rtSourceOriginName(RtSourceOrigin origin) {
    switch (origin) {
    case RtSourceOrigin::Unknown: return "unknown";
    case RtSourceOrigin::DrawModel: return "drawModel";
    case RtSourceOrigin::Registered: return "registered";
    case RtSourceOrigin::DrawMesh: return "drawMesh";
    case RtSourceOrigin::Terrain: return "terrain";
    }
    return "unknown";
}

const char* rtDebugViewName(RtDebugView view) {
    switch (view) {
    case RtDebugView::Off: return "off";
    case RtDebugView::Instance: return "instance";
    case RtDebugView::Distance: return "distance";
    case RtDebugView::Mask: return "mask";
    case RtDebugView::Primitive: return "primitive";
    }
    return "off";
}

bool parseRtDebugView(std::string_view text, RtDebugView& out) {
    for (auto v : {RtDebugView::Off, RtDebugView::Instance, RtDebugView::Distance, RtDebugView::Mask, RtDebugView::Primitive})
        if (text == rtDebugViewName(v)) { out = v; return true; }
    return false;
}

std::unique_ptr<RtAccelBackend> makeDeviceRtBackend(gfx::Device& device) {
    return std::make_unique<DeviceRtBackend>(device);
}

RtScene::RtScene(std::unique_ptr<RtAccelBackend> backend, RtSceneSettings settings)
    : backend_(std::move(backend)), settings_(settings) {}

RtScene::~RtScene() { debug_.reset(); releaseAll(); }

RtDebugPass& RtScene::debugPass() {
    if (!debug_) debug_ = std::make_unique<RtDebugPass>();
    return *debug_;
}

uint64_t RtScene::blasKey(const RtSourceItem& s) {
    const auto& g = s.geometry;
    uint64_t h = 0x243f6a8885a308d3ull;
    h = mix(h, uint64_t(reinterpret_cast<uintptr_t>(s.owner)));
    h = mix(h, s.ownerRevision);
    h = mix(h, s.primitive);
    h = mix(h, g.vertexBuffer.id); h = mix(h, g.vertexOffset); h = mix(h, g.vertexStride); h = mix(h, g.vertexCount);
    h = mix(h, g.indexBuffer.id); h = mix(h, g.indexOffset); h = mix(h, uint64_t(g.indexType)); h = mix(h, g.indexCount);
    h = mix(h, g.opaque ? 1 : 2);
    return h ? h : 1;
}

// Deforming sources own their BLAS: keyed by the object and the SHAPE of the geometry (counts,
// index range), not by the vertex buffer (pose buffers may be replaced without a shape change).
uint64_t RtScene::deformingKey(const RtSourceItem& s, uint64_t objectId) {
    const auto& g = s.geometry;
    uint64_t h = 0x452821e638d01377ull;
    h = mix(h, objectId);
    h = mix(h, uint64_t(reinterpret_cast<uintptr_t>(s.owner)));
    h = mix(h, s.ownerRevision);
    h = mix(h, g.vertexCount); h = mix(h, g.vertexStride);
    h = mix(h, g.indexBuffer.id); h = mix(h, g.indexOffset); h = mix(h, uint64_t(g.indexType)); h = mix(h, g.indexCount);
    h = mix(h, g.opaque ? 3 : 4);
    return h ? h : 2;
}

void RtScene::beginFrame() {
    sources_.clear();
}

void RtScene::add(const RtSourceItem& item) { sources_.push_back(item); }

void RtScene::retireBlas(BlasEntry& e) {
    const uint64_t fence = backend_->submissionFence();
    if (e.handle.valid()) retired_.retire(e.handle, fence ? fence : backend_->completedFence() + 1);
    backend_->retire(e.chargedBytes, fence);
    stats_.blasBytes -= std::min(stats_.blasBytes, e.chargedBytes);
    e.chargedBytes = 0;
    e.handle = {};
}

void RtScene::collect() {
    retired_.collect(backend_->completedFence(), [&](gfx::AccelerationStructureHandle h) { backend_->destroy(h); });
}

void RtScene::invalidateOwner(const void* owner) {
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it->second.owner == owner) { retireBlas(it->second); ++stats_.blasEvicted; it = cache_.erase(it); }
        else ++it;
    }
    // A TLAS that instanced it must not be refit or reused: force a full rebuild.
    lastInstances_.clear();
    lastGenerations_.clear();
}

void RtScene::releaseAll() {
    if (!backend_) return;
    for (auto& [key, e] : cache_) { (void)key; retireBlas(e); }
    cache_.clear();
    if (tlas_.valid()) {
        const uint64_t fence = backend_->submissionFence();
        retired_.retire(tlas_, fence ? fence : backend_->completedFence() + 1);
        backend_->retire(tlasCharged_, fence);
        tlas_ = {}; tlasCharged_ = 0; tlasCapacity_ = 0; tlasBuilt_ = false;
    }
    // Backends defer native destruction themselves; hand everything over now.
    retired_.drainAfterGpuIdle([&](gfx::AccelerationStructureHandle h) { backend_->destroy(h); });
    records_.clear(); instances_.clear(); lastInstances_.clear(); lastGenerations_.clear();
    slots_.clear(); freeSlots_.clear(); nextSlot_ = 0;
    stats_.topLevelValid = false;
    stats_.blasBytes = stats_.tlasBytes = 0;
}

bool RtScene::build() {
    ++frame_;
    ++stats_.frames;
    stats_.sources = 0; stats_.instances = 0;
    stats_.skippedDeformable = stats_.skippedInvalid = stats_.skippedPending = stats_.skippedCapacity = 0;
    stats_.skippedDistance = stats_.skippedDuplicate = stats_.skippedBudget = 0;
    stats_.skippedFoliage = stats_.skippedPose = 0;
    stats_.deformingInstances = 0;
    stats_.blasRefitsThisFrame = stats_.refitsDeferred = stats_.deformRebuildsThisFrame = 0;
    stats_.blasBuiltThisFrame = 0; stats_.compactionsThisFrame = 0;
    if (!backend_ || !backend_->supported()) { stats_.topLevelValid = false; external_.clear(); return false; }
    collect();

    // 1. Candidates: valid rigid sources with a final objectId, world transform and distance.
    struct Candidate {
        const RtSourceItem* source; uint64_t objectId; float distance; uint32_t order;
        gfx::AccelInstance instance;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(sources_.size() + external_.size());
    std::unordered_map<uint64_t, uint32_t> occurrences;   // derived object ids: per (owner, primitive) order
    std::unordered_map<uint64_t, uint8_t> seen;
    const auto consider = [&](const RtSourceItem& s) {
        ++stats_.sources;
        if (s.deformable) { ++stats_.skippedDeformable; return; }
        if (s.sourceClass == uint8_t(RtSourceClass::Foliage) && !settings_.foliage) { ++stats_.skippedFoliage; return; }
        if (!gfx::validateAccelTriangleGeometry(s.geometry)) { ++stats_.skippedInvalid; return; }
        Candidate c{&s, 0, 0.0f, uint32_t(candidates.size()), {}};
        const uint64_t ownerKey = mix(uint64_t(reinterpret_cast<uintptr_t>(s.owner)), s.primitive);
        if (s.objectId) c.objectId = mix(s.objectId, s.primitive);
        else c.objectId = mix(mix(ownerKey, 0x51ed270b2f1c3a95ull), occurrences[ownerKey]++);
        if (!seen.emplace(c.objectId, 1).second) { ++stats_.skippedDuplicate; return; }
        gfx::accelTransformFromColumnMajor(s.world, c.instance.transform);
        if (!gfx::finiteTransform(c.instance.transform)) { ++stats_.skippedInvalid; return; }
        if (s.hasBounds && haveViewer_) {
            const float* t = c.instance.transform;
            float center[3], half[3];
            for (int i = 0; i < 3; ++i) {
                center[i] = 0.5f * (s.boundsMin[i] + s.boundsMax[i]);
                half[i] = 0.5f * std::fabs(s.boundsMax[i] - s.boundsMin[i]);
            }
            float scale = 0.0f;   // largest column length: conservative bounding sphere
            for (int col = 0; col < 3; ++col)
                scale = std::max(scale, std::sqrt(t[col] * t[col] + t[4 + col] * t[4 + col] + t[8 + col] * t[8 + col]));
            const float radius = scale * std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
            float d2 = 0.0f;
            for (int r = 0; r < 3; ++r) {
                const float w = t[r * 4] * center[0] + t[r * 4 + 1] * center[1] + t[r * 4 + 2] * center[2] + t[r * 4 + 3];
                d2 += (w - eye_[r]) * (w - eye_[r]);
            }
            c.distance = std::max(0.0f, std::sqrt(d2) - radius);
        }
        candidates.push_back(c);
    };
    for (const auto& s : sources_) consider(s);
    for (const auto& s : external_) consider(s);

    // 2. Selection: whole scene when it fits, else the rayDistance sphere; nearest first.
    const size_t cap = std::min<size_t>(settings_.maxInstances, size_t(gfx::kAccelMaxUserId) + 1);
    const bool whole = settings_.wholeScene && candidates.size() <= cap;
    if (!whole && haveViewer_) {
        size_t kept = 0;
        for (auto& c : candidates) {
            if (c.distance <= settings_.rayDistance) candidates[kept++] = c;
            else ++stats_.skippedDistance;
        }
        candidates.resize(kept);
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
    if (candidates.size() > cap) { stats_.skippedCapacity += uint32_t(candidates.size() - cap); candidates.resize(cap); }

    // 3. BLAS (cache; new builds throttled and budgeted, nearest objects first). Sources live in
    // sources_ / external_ (owned here): the pose updater may rewrite their geometry in place.
    struct Selected { Candidate c; uint64_t key; };
    std::vector<Selected> selected;
    selected.reserve(candidates.size());
    uint64_t trianglesThisFrame = 0;
    // Deforming objects whose pose changed: refit after the selection, under the refit budget.
    struct Refit { size_t selected; float score; float distance; };
    std::vector<Refit> refits;
    const auto buildBudgetLeft = [&](uint64_t triangles) {
        return stats_.blasBuiltThisFrame < settings_.maxBlasBuildsPerFrame &&
               !(stats_.blasBuiltThisFrame && trianglesThisFrame + triangles > settings_.maxBlasTrianglesPerFrame);
    };
    // Creates (and charges) a BLAS; false = refused by the device or the budget.
    const auto createEntry = [&](const RtSourceItem& s, BlasEntry& e, bool deforming) {
        gfx::BottomLevelAccelDesc desc;
        desc.geometries = &s.geometry;
        desc.geometryCount = 1;
        // Updatable BLAS are never compacted (RHI contract).
        desc.flags = gfx::kAccelPreferFastTrace |
                     (deforming ? gfx::kAccelAllowUpdate : settings_.compaction ? gfx::kAccelAllowCompaction : 0u);
        desc.label = deforming ? "RtScene deforming BLAS" : "RtScene BLAS";
        e.owner = s.owner;
        e.createdFrame = e.lastUsedFrame = frame_;
        e.deforming = deforming;
        e.handle = backend_->createBlas(desc);
        if (e.handle.valid()) {
            gfx::AccelStructureInfo info;
            const size_t bytes = backend_->info(e.handle, info) ? info.bytes : 0;
            if (backend_->reserve(bytes)) {
                e.chargedBytes = bytes;
                stats_.blasBytes += bytes;
            } else {   // over the presentation budget: do not keep it
                ++stats_.budgetDenied;
                retired_.retire(e.handle, backend_->submissionFence());
                e.handle = {};
            }
            ++stats_.blasBuilds;
            ++stats_.blasBuiltThisFrame;
            trianglesThisFrame += s.geometry.indexCount / 3;
        }
        if (!e.handle.valid()) { e.failed = true; ++stats_.blasFailed; }
        return e.handle.valid();
    };
    for (auto& c : candidates) {
        const RtSourceItem& s = *c.source;
        const bool deforming = s.deforming;
        const uint64_t key = deforming ? deformingKey(s, c.objectId) : blasKey(s);
        auto it = cache_.find(key);
        if (it == cache_.end()) {
            const uint64_t triangles = s.geometry.indexCount / 3;
            if (!buildBudgetLeft(triangles)) { ++stats_.skippedPending; continue; }
            if (settings_.maxBlasBytes && stats_.blasBytes >= settings_.maxBlasBytes) { ++stats_.skippedBudget; continue; }
            if (deforming) {   // the pose buffer must hold this frame's pose before the build reads it
                if (!poseUpdater_ || !poseUpdater_(const_cast<RtSourceItem&>(s))) { ++stats_.skippedPose; continue; }
                ++stats_.poseUpdates;
            }
            BlasEntry e;
            createEntry(s, e, deforming);
            e.poseRevision = s.poseRevision;
            e.lastPoseFrame = frame_;
            it = cache_.emplace(key, e).first;
        } else if (deforming && !it->second.failed && (s.poseRevision == 0 || s.poseRevision != it->second.poseRevision)) {
            // Changed pose: due every frame near the viewer, at a lower rate farther away.
            const BlasEntry& e = it->second;
            const float nearDistance = std::max(settings_.refitFullRateDistance, 1e-3f);
            const uint32_t interval = std::clamp<uint32_t>(uint32_t(std::ceil(c.distance / nearDistance)), 1u,
                                                           std::max(settings_.refitMaxInterval, 1u));
            const float waited = float(frame_ - e.lastPoseFrame);
            if (waited >= float(interval)) refits.push_back({selected.size(), waited / float(interval), c.distance});
        }
        BlasEntry& e = it->second;
        e.lastUsedFrame = frame_;
        if (e.failed) { ++stats_.skippedInvalid; continue; }
        selected.push_back({c, key});
    }
    // Refits: longest overdue (relative to the distance rate) first, then nearest.
    std::stable_sort(refits.begin(), refits.end(), [](const Refit& a, const Refit& b) {
        return a.score != b.score ? a.score > b.score : a.distance < b.distance;
    });
    bool blasRefit = false;
    for (const Refit& r : refits) {
        if (stats_.blasRefitsThisFrame + stats_.deformRebuildsThisFrame >= settings_.maxBlasRefitsPerFrame) {
            ++stats_.refitsDeferred; continue;
        }
        const RtSourceItem& s = *selected[r.selected].c.source;
        BlasEntry& e = cache_[selected[r.selected].key];
        const bool rebuild = settings_.rebuildAfterRefits && e.refits >= settings_.rebuildAfterRefits;
        if (rebuild && !buildBudgetLeft(s.geometry.indexCount / 3)) { ++stats_.refitsDeferred; continue; }
        if (!poseUpdater_ || !poseUpdater_(const_cast<RtSourceItem&>(s))) { ++stats_.skippedPose; continue; }   // keeps the last pose
        ++stats_.poseUpdates;
        bool ok = false;
        if (!rebuild) {
            gfx::BottomLevelAccelDesc desc;
            desc.geometries = &s.geometry;
            desc.geometryCount = 1;
            desc.flags = gfx::kAccelPreferFastTrace | gfx::kAccelAllowUpdate;
            ok = backend_->refitBlas(e.handle, desc);
            if (ok) { ++e.refits; ++stats_.blasRefits; ++stats_.blasRefitsThisFrame; }
            else ++stats_.blasRefitFailed;
        }
        if (!ok) {   // periodic rebuild, or a refit the device refused: a fresh BLAS of the same pose
            BlasEntry fresh;
            retireBlas(e);
            if (createEntry(s, fresh, true)) { ++stats_.deformRebuilds; ++stats_.deformRebuildsThisFrame; }
            fresh.refits = 0;
            e = fresh;
        }
        e.poseRevision = s.poseRevision;
        e.lastPoseFrame = frame_;
        e.lastUsedFrame = frame_;
        blasRefit = true;
    }
    {
        size_t kept = 0;
        for (auto& sel : selected) {
            const BlasEntry& e = cache_[sel.key];
            if (e.failed || !e.handle.valid()) { ++stats_.skippedInvalid; continue; }
            sel.c.instance.blas = e.handle;
            if (e.deforming) ++stats_.deformingInstances;
            selected[kept++] = sel;
        }
        selected.resize(kept);
    }

    // 4. Stable userIds: an object keeps its row while selected; released rows are reused.
    std::unordered_map<uint64_t, uint8_t> keep;
    keep.reserve(selected.size());
    for (const auto& sel : selected) keep.emplace(sel.c.objectId, 1);
    for (auto it = slots_.begin(); it != slots_.end();) {
        if (!keep.count(it->first)) { freeSlots_.push_back(it->second); it = slots_.erase(it); }
        else ++it;
    }
    std::sort(freeSlots_.begin(), freeSlots_.end(), std::greater<uint32_t>());   // pop_back = lowest
    for (const auto& sel : selected) {
        if (slots_.count(sel.c.objectId)) continue;
        uint32_t slot;
        if (!freeSlots_.empty()) { slot = freeSlots_.back(); freeSlots_.pop_back(); }
        else slot = nextSlot_++;
        slots_.emplace(sel.c.objectId, slot);
    }
    // Trailing free rows shrink the table.
    std::sort(freeSlots_.begin(), freeSlots_.end());
    while (!freeSlots_.empty() && freeSlots_.back() + 1 == nextSlot_) { freeSlots_.pop_back(); --nextSlot_; }
    stats_.tableSize = nextSlot_;
    std::sort(selected.begin(), selected.end(), [&](const Selected& a, const Selected& b) {
        return slots_[a.c.objectId] < slots_[b.c.objectId];
    });

    // 5. Instances in userId order.
    instances_.clear();
    records_.clear();
    for (auto& sel : selected) {
        const RtSourceItem& s = *sel.c.source;
        gfx::AccelInstance in = sel.c.instance;
        in.userId = slots_[sel.c.objectId];
        in.mask = s.mask ? s.mask : uint8_t(gfx::kAccelMaskOpaque);
        in.flags = 0;
        if (s.doubleSided) in.flags |= gfx::kAccelInstanceCullDisable;
        // Transparent (glass) instances are non-opaque: their triangles reach the ray query candidate loop, which
        // keeps them as glass layers instead of committing them (rt/shading-complete). Rays without bit1 in their
        // mask (opaque / alpha-tested reflections, shadows) never see them.
        if (in.mask & gfx::kAccelMaskTransparent) in.flags |= gfx::kAccelInstanceForceNoOpaque;
        if (gfx::accelTransformDeterminant(in.transform) < 0) in.flags |= gfx::kAccelInstanceFlipFacing;
        RtInstanceRecord r;
        r.userId = in.userId;
        r.objectId = sel.c.objectId;
        r.owner = s.owner;
        r.primitive = s.primitive;
        r.materialIndex = s.materialIndex;
        r.mask = in.mask;
        r.flags = in.flags;
        r.paletteBatch = s.paletteBatch;
        r.blasKey = sel.key;
        std::memcpy(r.transform, in.transform, sizeof r.transform);
        r.material = s.material;
        std::memcpy(r.tint, s.tint, sizeof r.tint);
        r.vertexLayout = s.vertexLayout;
        r.doubleSided = s.doubleSided;
        r.deforming = s.deforming;
        r.meshRoughness = s.meshRoughness;
        r.meshMetallic = s.meshMetallic;
        r.geometry = s.geometry;
        r.node = s.node;
        r.origin = s.origin;
        r.hasBounds = s.hasBounds;
        std::memcpy(r.boundsMin, s.boundsMin, sizeof r.boundsMin);
        std::memcpy(r.boundsMax, s.boundsMax, sizeof r.boundsMax);
        instances_.push_back(in);
        records_.push_back(r);
    }
    external_.clear();

    // Compaction: once a build completed on the GPU the backend encodes a compacted copy.
    if (settings_.compaction) {
        for (auto& [key, e] : cache_) {
            (void)key;
            if (stats_.compactionsThisFrame >= settings_.maxCompactionsPerFrame) break;
            if (e.failed || e.compacted || e.deforming || !e.handle.valid() || e.createdFrame == frame_) continue;
            gfx::AccelStructureInfo info;
            if (!backend_->info(e.handle, info)) continue;
            if (info.state == gfx::AccelState::Compacted) { e.compacted = true; continue; }
            if (info.state != gfx::AccelState::Built) continue;
            if (!backend_->compact(e.handle)) {
                // Backends mark "nothing to gain" as Compacted without a copy.
                if (backend_->info(e.handle, info) && info.state == gfx::AccelState::Compacted) e.compacted = true;
                continue;
            }
            gfx::AccelStructureInfo after;
            const size_t bytes = backend_->info(e.handle, after) ? after.bytes : e.chargedBytes;
            backend_->retire(e.chargedBytes, backend_->submissionFence());
            stats_.blasBytes -= std::min(stats_.blasBytes, e.chargedBytes);
            e.chargedBytes = backend_->reserve(bytes) ? bytes : 0;
            if (!e.chargedBytes) ++stats_.budgetDenied;
            stats_.blasBytes += e.chargedBytes;
            e.compacted = true;
            ++e.generation;
            ++stats_.compactions;
            ++stats_.compactionsThisFrame;
        }
    }

    // Eviction of BLAS no longer drawn (the TLAS built below does not reference them).
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it->second.lastUsedFrame + settings_.evictAfterFrames < frame_) {
            retireBlas(it->second);
            ++stats_.blasEvicted;
            it = cache_.erase(it);
        } else ++it;
    }
    stats_.blasCached = uint32_t(cache_.size());

    // Table revision: rows (userId), owners, primitives, materials and masks.
    uint64_t signature = 0x6a09e667f3bcc909ull ^ records_.size();
    for (const auto& r : records_) {
        signature = mix(signature, r.objectId);
        signature = mix(signature, r.userId);
        signature = mix(signature, uint64_t(uint32_t(r.materialIndex)) | (uint64_t(r.mask) << 32) | (uint64_t(r.paletteBatch) << 40));
        signature = mix(signature, r.blasKey);
        signature = mix(signature, uint64_t(reinterpret_cast<uintptr_t>(r.material)));
    }
    if (signature != tableSignature_ || !tableRevision_) { tableSignature_ = signature; ++tableRevision_; }

    stats_.instances = uint32_t(instances_.size());
    if (instances_.empty()) {
        stats_.topLevelValid = false;
        lastInstances_.clear(); lastGenerations_.clear();
        return true;
    }
    std::vector<uint32_t> generations(instances_.size());
    for (size_t i = 0; i < records_.size(); ++i) generations[i] = cache_[records_[i].blasKey].generation;

    // Capacity: grow in powers of two; a new TLAS needs a full build.
    const uint32_t count = uint32_t(instances_.size());
    if (!tlas_.valid() || count > tlasCapacity_) {
        if (tlas_.valid()) {
            const uint64_t fence = backend_->submissionFence();
            retired_.retire(tlas_, fence ? fence : backend_->completedFence() + 1);
            backend_->retire(tlasCharged_, fence);
            stats_.tlasBytes = 0;
            tlasCharged_ = 0;
        }
        uint32_t capacity = 64;
        while (capacity < count) capacity <<= 1;
        capacity = std::min(capacity, std::max(settings_.maxInstances, count));
        gfx::TopLevelAccelDesc desc;
        desc.maxInstances = capacity;
        desc.flags = gfx::kAccelPreferFastTrace | (settings_.refit ? gfx::kAccelAllowUpdate : 0u);
        desc.label = "RtScene TLAS";
        tlas_ = backend_->createTlas(desc);
        tlasCapacity_ = tlas_.valid() ? capacity : 0;
        tlasBuilt_ = false;
        lastInstances_.clear(); lastGenerations_.clear();
        if (!tlas_.valid()) { stats_.topLevelValid = false; ++stats_.tlasFailed; return false; }
    }

    // Same BLAS (and storage generation), masks and flags in the same order?
    bool sameList = tlasBuilt_ && lastInstances_.size() == instances_.size() && lastGenerations_ == generations;
    bool sameTransforms = sameList;
    for (size_t i = 0; sameList && i < instances_.size(); ++i) {
        const auto& a = instances_[i]; const auto& b = lastInstances_[i];
        sameList = a.blas == b.blas && a.mask == b.mask && a.flags == b.flags && a.userId == b.userId;
        sameTransforms = sameTransforms && sameTransform(a, b);
    }
    // A refit / rebuilt deforming BLAS changes the bounds the TLAS holds: refit it at least.
    if (sameList && sameTransforms && !blasRefit) {
        ++stats_.tlasUnchanged;
    } else {
        const bool refit = settings_.refit && sameList;
        if (!backend_->buildTlas(tlas_, instances_.data(), count, refit)) {
            stats_.topLevelValid = false; ++stats_.tlasFailed; tlasBuilt_ = false;
            lastInstances_.clear(); lastGenerations_.clear();
            return false;
        }
        if (refit) ++stats_.tlasRefits; else ++stats_.tlasBuilds;
        tlasBuilt_ = true;
        lastInstances_ = instances_;
        lastGenerations_ = std::move(generations);
        gfx::AccelStructureInfo info;
        if (backend_->info(tlas_, info) && info.bytes != tlasCharged_) {
            backend_->retire(tlasCharged_, backend_->submissionFence());
            tlasCharged_ = backend_->reserve(info.bytes) ? info.bytes : 0;
            if (!tlasCharged_ && info.bytes) ++stats_.budgetDenied;
            stats_.tlasBytes = tlasCharged_;
        }
    }
    stats_.topLevelValid = true;
    return true;
}

// ---- debug view ----

RtDebugPass::~RtDebugPass() { shutdown(); }

bool RtDebugPass::init(gfx::Device& dev) {
#if defined(__EMSCRIPTEN__)
    shutdown();
    dev_ = &dev;
    error_ = "ray tracing compute unavailable in WebGL2";
    return false;
#else
    if (ready() && dev_ == &dev) return true;
    shutdown();
    dev_ = &dev;
    if (!dev.info().rayTracing || !dev.supportsCompute()) { error_ = "ray tracing compute unavailable"; return false; }
    gfx::ComputeDesc cd;
    cd.glsl = rt_debug::kComputeGlsl;
    cd.msl = rt_debug::kComputeMetal;
    cd.label = "RtDebugView";
    cd.vulkanLayout = gfx::VulkanComputeLayout::TextureResourcesRayQuery;
    compute_ = dev.createCompute(cd);
    if (!compute_.valid()) {
        error_ = "debug kernel: " + dev.lastError();
        std::fprintf(stderr, "[rt] %s\n", error_.c_str());
        return false;
    }
    gfx::ShaderDesc sd;
    sd.glslVertex = rt_debug::kBlitVertex;
    sd.glslFragment = rt_debug::kBlitFragment;
    sd.msl = rt_debug::kBlitMetal;
    sd.textureSlots = 1;
    sd.uniformSlots = 0;
    sd.label = "RtDebugBlit";
    shader_ = dev.createShader(sd);
    if (!shader_.valid()) { error_ = "debug blit: " + dev.lastError(); shutdown(); return false; }
    gfx::PipelineDesc pd;
    pd.shader = shader_;
    pd.attrs[0] = {0, gfx::VertexFormat::Float2, 0};
    pd.attrCount = 1;
    pd.stride = 8;
    pd.indexType = gfx::IndexType::None;
    pd.cull = gfx::CullMode::None;
    pd.depthTest = false;
    pd.depthWrite = false;
    pd.label = "RtDebugBlit";
    pipeline_ = dev.createPipeline(pd);
    const float tri[6] = {-1, -1, 3, -1, -1, 3};
    gfx::BufferDesc bd;
    bd.type = gfx::BufferType::Vertex;
    bd.size = sizeof tri;
    bd.data = tri;
    bd.label = "RtDebugBlit";
    quad_ = dev.createBuffer(bd);
    if (!pipeline_.valid() || !quad_.valid()) { error_ = "debug blit pipeline: " + dev.lastError(); shutdown(); return false; }
    return true;
#endif
}

void RtDebugPass::shutdown() {
    if (!dev_) return;
    if (compute_.valid()) dev_->destroyCompute(compute_);
    if (pipeline_.valid()) dev_->destroyPipeline(pipeline_);
    if (shader_.valid()) dev_->destroyShader(shader_);
    if (quad_.valid()) dev_->destroyBuffer(quad_);
    if (image_.valid()) dev_->destroyTexture(image_);
    compute_ = {}; pipeline_ = {}; shader_ = {}; quad_ = {}; image_ = {};
    width_ = height_ = 0;
    valid_ = false;
}

bool RtDebugPass::dispatch(gfx::AccelerationStructureHandle tlas, RtDebugView view, const float invViewProj[16],
                           const float eye[3], int width, int height, float maxDistance) {
    valid_ = false;
    if (!ready() || width < 1 || height < 1 || view == RtDebugView::Off) return false;
    if (!image_.valid() || width != width_ || height != height_) {
        if (image_.valid()) dev_->destroyTexture(image_);
        gfx::TextureDesc td;
        td.width = width; td.height = height;
        td.format = gfx::PixelFormat::RGBA8;
        td.filter = gfx::Filter::Nearest;
        td.storage = true;
        td.label = "RtDebugView";
        image_ = dev_->createTexture(td);
        width_ = image_.valid() ? width : 0;
        height_ = image_.valid() ? height : 0;
        if (!image_.valid()) { error_ = "debug image: " + dev_->lastError(); return false; }
    }
    if (!tlas.valid()) return false;   // nothing drawn: keep normal output
    rt_debug::Uniforms u{};
    std::memcpy(u.invViewProj, invViewProj, sizeof u.invViewProj);
    u.eye[0] = eye[0]; u.eye[1] = eye[1]; u.eye[2] = eye[2];
    u.params[0] = float(width); u.params[1] = float(height);
    u.params[2] = float(view); u.params[3] = maxDistance;
    u.params2[0] = dev_->info().clipDepthZeroToOne ? 0.0f : -1.0f;
    if (!dev_->beginCompute(compute_)) { error_ = "debug dispatch: " + dev_->lastError(); return false; }
    bool ok = dev_->bindComputeStorageTexture(0, image_) && dev_->bindComputeAccel(0, tlas);
    if (ok) {
        dev_->setComputeUniforms(&u, sizeof u);
        ok = dev_->dispatchChecked(uint32_t(width), uint32_t(height));
    }
    dev_->endCompute();
    if (!ok) { error_ = "debug dispatch: " + dev_->lastError(); return false; }
    valid_ = true;
    return true;
}

void RtDebugPass::draw() {
    if (!valid_ || !dev_ || !pipeline_.valid()) return;
    dev_->setPipeline(pipeline_);
    dev_->setVertexBuffer(quad_);
    dev_->setTexture(0, image_);
    dev_->draw(3);
}

} // namespace aiverse::render
