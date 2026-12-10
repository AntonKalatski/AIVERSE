#pragma once
#include "engine/physics/StaticBoxBatch.h"
#include "engine/physics/StaticBoxReference.h"
#include <map>
#include <memory>
#include <optional>
#include <set>

namespace aiverse::physics {
struct StaticBoxDesired {
    std::uint64_t entityKey=0; // full packed generation/index; zero is valid
    StaticBoxAssetRef asset;
    std::uint32_t ownerToken=0; // host-owned token namespace
    bool operator==(const StaticBoxDesired&) const = default;
};
struct StaticBoxSyncResult {
    std::size_t attached=0, removed=0, failed=0;
    bool inputValid=true;
};

// Derived transient resource cache, never a second simulation authority.
// Call on the Scene owner thread after ECS structural writes, before queries
// and stepping. Before World clear/restore/replacement, clear explicitly;
// packed entity IDs may recur after a reset. Backend must outlive this cache.
template<class Backend>
class StaticBoxBindings {
    using Batch=StaticBoxBatch<Backend>;
    struct Entry { StaticBoxDesired desired; std::unique_ptr<Batch> batch; };
public:
    explicit StaticBoxBindings(Backend backend):backend_(backend) {}
    StaticBoxBindings(const StaticBoxBindings&)=delete;
    StaticBoxBindings& operator=(const StaticBoxBindings&)=delete;
    StaticBoxBindings(StaticBoxBindings&&)=delete;
    StaticBoxBindings& operator=(StaticBoxBindings&&)=delete;

    // Resolver returns const vector<StaticBoxInput>* or nullptr for unavailable
    // asset. Its result need only live through this call; never stored here.
    // Reconcile removes stale entries before creating replacements. Failure
    // is per entity, not an atomic world transaction; no stale fallback body.
    template<class ResolveAsset>
    StaticBoxSyncResult sync(std::vector<StaticBoxDesired> desired,ResolveAsset&& resolveAsset) {
        StaticBoxSyncResult result;
        std::sort(desired.begin(),desired.end(),[](const auto& a,const auto& b){return a.entityKey<b.entityKey;});
        std::set<std::uint32_t> tokens;
        for(std::size_t i=0;i<desired.size();++i) {
            const auto& d=desired[i];
            if((i&&desired[i-1].entityKey==d.entityKey)||(d.ownerToken&&!tokens.insert(d.ownerToken).second)) {
                result.inputValid=false; result.failed=desired.size(); result.removed=entries_.size(); clear(); return result;
            }
        }
        for(auto it=entries_.begin();it!=entries_.end();) {
            auto d=std::lower_bound(desired.begin(),desired.end(),it->first,
                                    [](const auto& x,std::uint64_t key){return x.entityKey<key;});
            if(d==desired.end()||d->entityKey!=it->first||!(*d==it->second.desired)) {
                it=entries_.erase(it); ++result.removed;
            } else ++it;
        }
        for(const auto& d:desired) {
            const auto* boxes=(validStaticBoxRef(d.asset)&&d.ownerToken)?resolveAsset(d.asset):nullptr;
            auto it=entries_.find(d.entityKey);
            if(!boxes) {
                if(it!=entries_.end()) {entries_.erase(it);++result.removed;}
                ++result.failed;continue;
            }
            if(it!=entries_.end())continue;
            auto batch=std::make_unique<Batch>(backend_);
            if(!batch->attach(d.asset.translationM,*boxes,d.ownerToken)) {++result.failed;continue;}
            entries_.emplace(d.entityKey,Entry{d,std::move(batch)});++result.attached;
        }
        return result;
    }
    void clear() {entries_.clear();}
    std::size_t size() const {return entries_.size();}
    // Look up by actual leased body handle, never by truncated entity index.
    // Valid only in the same scene after reconciliation; host also checks ECS.
    std::optional<StaticBoxDesired> owner(std::uint32_t body) const {
        if(!body)return std::nullopt;
        for(const auto& [key,entry]:entries_) {
            const auto& hs=entry.batch->handles();
            if(std::find(hs.begin(),hs.end(),body)!=hs.end())return entry.desired;
        }
        return std::nullopt;
    }
private:
    Backend backend_;
    std::map<std::uint64_t,Entry> entries_;
};
} // namespace aiverse::physics
