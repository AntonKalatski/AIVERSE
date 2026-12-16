#pragma once
// Imported geometry publication into the existing SpatialWorld. No controller,
// independent tick, ECS or alternate solver. Sparse owner-phase box batches.
#include "engine/buildings/BuildingLiftAuthoredPose.h"
#include "engine/mechanics/world/SpatialWorld.h"
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace aiverse::building {
class BuildingLiftAuthoredCollision {
    using Controller=lib::systems::BuildingLiftController;
    struct Lease {uint32_t id=0;uint64_t generation=0;world::Bounds bounds;};
    using LocalBoxes=std::map<std::string,std::vector<world::Bounds>>;
public:
    using Ids=std::map<std::string,std::vector<uint32_t>>;
    // Plan a deterministic contiguous ID slice within the caller's reserved
    // namespace. No world mutation; input row order does not affect IDs.
    // The full geometry and motion binding are still validated by attach().
    static std::optional<Ids> planIds(const Json& doc,uint32_t feature,
                                      uint64_t first,uint64_t last){
        if(!first||first>last||last>UINT32_MAX||
           doc["format"].str()!="aiverse-lift-collision-layout"||
           !doc["schema"].isNumber()||doc["schema"].numberLiteral()!="1"||
           !doc["synthetic"].boolean())return {};
        const auto layout=BuildingLiftAuthoredLayout::read(doc["motion"],feature);
        if(!layout)return {};
        Controller controller;
        if(!layout->initialize(controller))return {};
        const auto frame=layout->project(controller);
        if(!frame)return {};
        const auto& rows=doc["boxes"];
        if(!rows.isArray()||rows.size()!=frame->nodes.size())return {};
        std::map<std::string,size_t> counts;
        size_t total=0;
        try{
            for(const auto& row:rows.items()){
                auto id=row["id"].str();
                const auto& boxes=row["boundsMm"];
                if(id.empty()||id.size()>96||!boxes.isArray()||!boxes.size()||
                   boxes.size()>4096-total||!counts.emplace(id,boxes.size()).second)return {};
                total+=boxes.size();
                for(const auto& box:boxes.items()){
                    if(!box.isArray()||box.size()!=6)return {};
                    std::array<Real,6> b;
                    for(size_t i=0;i<6;++i)b[i]=Real::fromRatio(integer(box[i]),1000);
                    if(!valid({{b[0],b[1],b[2]},{b[3],b[4],b[5]}}))return {};
                }
            }
        }catch(const std::invalid_argument&){return {};}
        if(total>last-first+1)return {};
        for(const auto& node:frame->nodes)if(!counts.contains(node.id))return {};
        Ids result;
        for(const auto& [id,count]:counts){
            auto& slice=result[id];
            slice.reserve(count);
            for(size_t i=0;i<count;++i)slice.push_back(uint32_t(first++));
        }
        return result;
    }

    // The existing navigation owner supplies an invalidation callback.
    // Called after successful publication; must not throw.
    using Dirty=std::function<void(const world::Bounds&)>;
    BuildingLiftAuthoredCollision()=default;
    BuildingLiftAuthoredCollision(const BuildingLiftAuthoredCollision&)=delete;
    BuildingLiftAuthoredCollision& operator=(const BuildingLiftAuthoredCollision&)=delete;
    BuildingLiftAuthoredCollision(BuildingLiftAuthoredCollision&&)=delete;
    BuildingLiftAuthoredCollision& operator=(BuildingLiftAuthoredCollision&&)=delete;

    // layout and local boxes come from the SAME reviewed immutable resource.
    // Host reserves disjoint collider IDs and must not also attach generated
    // platform/door collision. All methods run under world-owner exclusion.
    bool attach(world::SpatialWorld& spatial,const Json& doc,uint32_t feature,
                const Controller& controller,const Ids& ids,const Dirty& dirty){
        if(spatial_||faulted_||!dirty)return false;
        auto layout=BuildingLiftAuthoredLayout::read(doc["motion"],feature);
        if(doc["format"].str()!="aiverse-lift-collision-layout"||
           !doc["schema"].isNumber()||doc["schema"].numberLiteral()!="1"||
           !doc["synthetic"].boolean()||!layout)return false;
        auto frame=layout->project(controller);
        if(!frame)return false;
        LocalBoxes boxes;
        try{
            const auto& nodes=doc["boxes"];
            if(!nodes.isArray()||nodes.size()!=frame->nodes.size())return false;
            size_t total=0;
            for(const auto& row:nodes.items()){
                auto id=row["id"].str();
                const auto& values=row["boundsMm"];
                if(id.empty()||id.size()>96||!values.isArray()||!values.size()||
                   values.size()>4096-total||boxes.contains(id))return false;
                total+=values.size();
                auto& local=boxes[id];
                for(const auto& value:values.items()){
                    if(!value.isArray()||value.size()!=6)return false;
                    std::array<Real,6> b;
                    for(size_t i=0;i<6;++i)b[i]=Real::fromRatio(integer(value[i]),1000);
                    world::Bounds bounds{{b[0],b[1],b[2]},{b[3],b[4],b[5]}};
                    if(!valid(bounds))return false;
                    local.push_back(bounds);
                }
            }
        }catch(const std::invalid_argument&){return false;}
        if(ids.size()!=boxes.size())return false;
        std::map<uint32_t,world::Bounds> desired;
        if(!build(*frame,boxes,ids,desired))return false;
        std::vector<world::BoxUpdate> updates;updates.reserve(desired.size());
        std::map<uint32_t,Lease> leases;
        for(const auto& [id,b]:desired){
            updates.push_back({id,0,b});
            leases.emplace(id,Lease{id,0,b});
        }
        auto savedIds=ids;
        if(!spatial.applyBoxBatch(updates))return false;
        for(auto& [id,l]:leases)l.generation=spatial.colliderGeneration(id);
        spatial_=&spatial;layout_=std::move(layout);boxes_=std::move(boxes);ids_=std::move(savedIds);
        leases_=std::move(leases);published_=std::move(frame);
        for(const auto& [id,l]:leases_){(void)id;dirty(l.bounds);}
        return true;
    }
    enum class MotionCheck { Clear, Obstructed, OwnershipFault };
    // Conservative clear aperture between the two fully open landing leaves.
    // This is the leaf gap, not a proof of a traversable landing or a nav link.
    std::optional<world::Bounds> landingAperture(const Controller& controller,uint32_t floor)const{
        if(!spatial_||faulted_||!published_||!layout_||
           !controller.readyAt(floor)||preflight(controller)!=MotionCheck::Clear)return {};
        const auto pair=layout_->landingDoorPair(floor);
        if(!pair)return {};
        auto boundsFor=[&](const std::string& node)->std::optional<world::Bounds>{
            const auto it=ids_.find(node);
            if(it==ids_.end()||it->second.empty())return {};
            auto box=leases_.at(it->second.front()).bounds;
            for(auto id:it->second){
                const auto& b=leases_.at(id).bounds;
                box.min={fxMin(box.min.x,b.min.x),fxMin(box.min.y,b.min.y),fxMin(box.min.z,b.min.z)};
                box.max={fxMax(box.max.x,b.max.x),fxMax(box.max.y,b.max.y),fxMax(box.max.z,b.max.z)};
            }
            return box;
        };
        const auto a=boundsFor(pair->negative),b=boundsFor(pair->positive);
        if(!a||!b)return {};
        world::Bounds gap{
            {fxMax(a->min.x,b->min.x),fxMax(a->min.y,b->min.y),fxMax(a->min.z,b->min.z)},
            {fxMin(a->max.x,b->max.x),fxMin(a->max.y,b->max.y),fxMin(a->max.z,b->max.z)}};
        if(pair->alongX){gap.min.x=a->max.x;gap.max.x=b->min.x;}
        else{gap.min.z=a->max.z;gap.max.z=b->min.z;}
        if(!valid(gap))return {};
        return gap;
    }
    // Test a straight, translation-only passage across the landing aperture.
    // The motor supplies both endpoint volumes and remains responsible for
    // external obstacles, floor support, actor ownership and path history.
    bool fitsLandingPassage(const Controller& controller,uint32_t floor,
                            const world::Bounds& from,const world::Bounds& to)const{
        if(!valid(from)||!valid(to))return false;
        const auto delta=to.min-from.min;
        const auto deltaMax=to.max-from.max;
        if(!sameDelta(delta.x,deltaMax.x)||!sameDelta(delta.y,deltaMax.y)||!sameDelta(delta.z,deltaMax.z))return false;
        const auto gap=landingAperture(controller,floor);
        const auto pair=layout_?layout_->landingDoorPair(floor):std::nullopt;
        if(!gap||!pair)return false;
        const auto zero=Real::fromInt(0);
        // Only a horizontal normal-axis crossing is certified here.
        if(!sameDelta(delta.y,zero)||!sameDelta(pair->alongX?delta.x:delta.z,zero))return false;
        if(from.min.y<gap->min.y||from.max.y>gap->max.y)return false;
        if(pair->alongX){
            if(from.min.x<gap->min.x||from.max.x>gap->max.x)return false;
            if(!((from.max.z<=gap->min.z&&to.min.z>=gap->max.z)||
                 (to.max.z<=gap->min.z&&from.min.z>=gap->max.z)))return false;
        }else{
            if(from.min.z<gap->min.z||from.max.z>gap->max.z)return false;
            if(!((from.max.x<=gap->min.x&&to.min.x>=gap->max.x)||
                 (to.max.x<=gap->min.x&&from.min.x>=gap->max.x)))return false;
        }
        const world::Bounds sweep{
            {fxMin(from.min.x,to.min.x),fxMin(from.min.y,to.min.y),fxMin(from.min.z,to.min.z)},
            {fxMax(from.max.x,to.max.x),fxMax(from.max.y,to.max.y),fxMax(from.max.z,to.max.z)}};
        for(const auto& [id,lease]:leases_){
            (void)id;
            const auto& c=lease.bounds;
            if(sweep.min.x<c.max.x&&sweep.max.x>c.min.x&&
               sweep.min.y<c.max.y&&sweep.max.y>c.min.y&&
               sweep.min.z<c.max.z&&sweep.max.z>c.min.z)return false;
        }
        return true;
    }
    // Conservative landing validation for a straight completed crossing.
    // The motor supplies the actor's current box lease (or zero for a body
    // without a SpatialWorld collider). Never ignore an unverified ID.
    // Only solid external boxes can establish full-footprint floor support;
    // triangle bounds are blockers, not proof of a supporting surface.
    bool hasClearSupportedLanding(const Controller& controller,uint32_t floor,
                                  const world::Bounds& from,const world::Bounds& to,
                                  uint32_t actorId,uint64_t actorGeneration,
                                  Real tolerance)const{
        const auto zero=Real::fromInt(0);
        if(tolerance<zero||tolerance>Real::fromRatio(100,1000)||
           !fitsLandingPassage(controller,floor,from,to))return false;
        if(actorId){
            if(!actorGeneration||leases_.contains(actorId)||
               spatial_->colliderGeneration(actorId)!=actorGeneration||
               !same(spatial_->colliders().at(actorId).bounds,to))return false;
        }else if(actorGeneration)return false;
        const world::Bounds swept{
            {fxMin(from.min.x,to.min.x),fxMin(from.min.y,to.min.y),fxMin(from.min.z,to.min.z)},
            {fxMax(from.max.x,to.max.x),fxMax(from.max.y,to.max.y),fxMax(from.max.z,to.max.z)}};
        for(auto id:spatial_->query(swept)){
            if(id==actorId)continue;
            const auto& c=spatial_->colliders().at(id).bounds;
            if(swept.min.x<c.max.x&&swept.max.x>c.min.x&&
               swept.min.y<c.max.y&&swept.max.y>c.min.y&&
               swept.min.z<c.max.z&&swept.max.z>c.min.z)return false;
        }
        // Reject destinations still on the cabin footprint, including
        // partial overlap; support must belong to the external world.
        const auto pose=controller.platformPose();
        const auto x0=Real::fromRatio(int64_t(std::llround(double(pose.x0)*1000.)),1000);
        const auto x1=Real::fromRatio(int64_t(std::llround(double(pose.x1)*1000.)),1000);
        const auto z0=Real::fromRatio(int64_t(std::llround(double(pose.z0)*1000.)),1000);
        const auto z1=Real::fromRatio(int64_t(std::llround(double(pose.z1)*1000.)),1000);
        if(to.min.x<x1&&to.max.x>x0&&to.min.z<z1&&to.max.z>z0)return false;
        const world::Bounds below{{to.min.x,to.min.y-tolerance-Real::fromRatio(1,1000),to.min.z},
                                  {to.max.x,to.min.y,to.max.z}};
        for(auto id:spatial_->query(below)){
            if(id==actorId||leases_.contains(id)||!spatial_->isBoxCollider(id))continue;
            const auto& c=spatial_->colliders().at(id).bounds;
            if(c.min.x<=to.min.x&&c.max.x>=to.max.x&&
               c.min.z<=to.min.z&&c.max.z>=to.max.z&&
               c.max.y<=to.min.y&&to.min.y-c.max.y<=tolerance)return true;
        }
        return false;
    }
    // Query only committed geometry under the existing world owner phase.
    // The motor supplies the complete body bounds, not just its origin.
    bool admitsPassenger(const Controller& controller,const world::Bounds& body,
                         Real feetTolerance)const{
        if(!spatial_||faulted_||!published_||!layout_||
           preflight(controller)!=MotionCheck::Clear||
           !layout_->supportsPassenger(controller,body.min,body.max,feetTolerance))return false;
        // Conservative full-volume clearance against authored cabin/door/
        // shaft boxes. Touching the floor is allowed, penetration is not.
        for(const auto& [id,lease]:leases_){
            (void)id;
            const auto& c=lease.bounds;
            if(body.min.x<c.max.x&&body.max.x>c.min.x&&
               body.min.y<c.max.y&&body.max.y>c.min.y&&
               body.min.z<c.max.z&&body.max.z>c.min.z)return false;
        }
        return true;
    }

    // Read-only preflight of a temporary controller; caller holds the same
    // exclusive world phase through subsequent publication.
    // External box updates are staged by the authoritative body owner.
    // Validate leases independently; do not transfer their lifetime to us.
    bool validatePassengerBoxes(const std::vector<world::BoxUpdate>& riders)const{
        if(!spatial_||faulted_)return false;
        std::set<uint32_t> seen;
        for(const auto& r:riders){
            if(!r.id||!r.expectedGeneration||leases_.contains(r.id)||
               !seen.insert(r.id).second||!valid(r.bounds)||
               !spatial_->isBoxCollider(r.id)||
               spatial_->colliderGeneration(r.id)!=r.expectedGeneration)return false;
        }
        return true;
    }
    MotionCheck preflight(const Controller& controller,const std::vector<world::BoxUpdate>& riders={})const{
        if(!spatial_||faulted_)return MotionCheck::OwnershipFault;
        auto frame=layout_->project(controller);
        std::map<uint32_t,world::Bounds> desired;
        if(!frame||!build(*frame,boxes_,ids_,desired)||desired.size()!=leases_.size()||
           (published_&&frame->revision<published_->revision))return MotionCheck::OwnershipFault;
        std::vector<uint32_t> changed;
        for(const auto& [id,l]:leases_){
            auto it=spatial_->colliders().find(id);
            if(it==spatial_->colliders().end()||it->second.generation!=l.generation||
               !same(it->second.bounds,l.bounds)||!desired.contains(id))return MotionCheck::OwnershipFault;
            if(!same(l.bounds,desired.at(id)))changed.push_back(id);
        }
        if(!validatePassengerBoxes(riders))return MotionCheck::OwnershipFault;
        return checkSweep(desired,changed,riders);
    }
    bool synchronize(const Controller& controller,const Dirty& dirty,
                     const std::vector<world::BoxUpdate>& riders={}){
        if(!spatial_||faulted_||!dirty)return false;
        auto fail=[&](){faulted_=true;published_.reset();return false;};
        auto frame=layout_->project(controller);
        std::map<uint32_t,world::Bounds> desired;
        if(!frame||!build(*frame,boxes_,ids_,desired)||desired.size()!=leases_.size()||
           (published_&&frame->revision<published_->revision))return fail();
        std::vector<uint32_t> changed;
        for(const auto& [id,l]:leases_){
            auto it=spatial_->colliders().find(id);
            if(it==spatial_->colliders().end()||it->second.generation!=l.generation||
               !same(it->second.bounds,l.bounds)||!desired.contains(id))return fail();
            if(!same(l.bounds,desired.at(id)))changed.push_back(id);
        }
        if(!validatePassengerBoxes(riders)||checkSweep(desired,changed,riders)!=MotionCheck::Clear)return fail();
        if(changed.empty()&&riders.empty()){published_=std::move(frame);return true;}
        std::vector<world::BoxUpdate> updates;updates.reserve(changed.size()+riders.size());
        for(auto id:changed)updates.push_back({id,leases_.at(id).generation,desired.at(id)});
        updates.insert(updates.end(),riders.begin(),riders.end());
        if(!spatial_->applyBoxBatch(updates))return fail();
        for(auto id:changed){
            auto& l=leases_.at(id);dirty(l.bounds);
            l={id,spatial_->colliderGeneration(id),desired.at(id)};
            dirty(l.bounds);
        }
        published_=std::move(frame);
        return true;
    }
    // Explicit teardown before SpatialWorld destruction or restore. Never
    // erase a reused foreign collider ID. Returns false on ownership loss.
    bool detach(const Dirty& dirty){
        if(!spatial_||!dirty)return false;
        bool ok=true;
        for(const auto& [id,l]:leases_){
            if(spatial_->removeIfGeneration(id,l.generation))dirty(l.bounds);
            else ok=false;
        }
        spatial_=nullptr;layout_.reset();boxes_.clear();ids_.clear();leases_.clear();published_.reset();faulted_=false;
        return ok;
    }
    // Detached readback for the existing building world/nav/physics owners.
    // Reject reused IDs and never expose an uncommitted geometry frame.
    std::optional<std::map<uint32_t,world::Bounds>> verifiedBounds()const{
        if(!spatial_||faulted_||!published_)return {};
        std::map<uint32_t,world::Bounds> result;
        for(const auto& [id,lease]:leases_){
            const auto it=spatial_->colliders().find(id);
            if(it==spatial_->colliders().end()||it->second.generation!=lease.generation||
               !same(it->second.bounds,lease.bounds))return {};
            result.emplace(id,lease.bounds);
        }
        return result;
    }
    bool faulted()const{return faulted_;}
    const std::optional<BuildingLiftAuthoredFrame>& published()const{return published_;}
private:
    static world::Bounds swept(const world::Bounds& a,const world::Bounds& b){
        return {{fxMin(a.min.x,b.min.x),fxMin(a.min.y,b.min.y),fxMin(a.min.z,b.min.z)},
                {fxMax(a.max.x,b.max.x),fxMax(a.max.y,b.max.y),fxMax(a.max.z,b.max.z)}};
    }
    static bool penetrates(const world::Bounds& a,const world::Bounds& b){
        return a.min.x<b.max.x&&a.max.x>b.min.x&&a.min.y<b.max.y&&
               a.max.y>b.min.y&&a.min.z<b.max.z&&a.max.z>b.min.z;
    }
    // Both boxes translate without rotation during a single phase substep.
    // Test conservatively in the second box's reference frame. Equal
    // translations preserve contact with a moving cabin floor.
    static bool relativeBlocked(const world::Bounds& a,const world::Bounds& endA,
                                const world::Bounds& b,const world::Bounds& endB){
        const auto d=endB.min-b.min;
        const world::Bounds relativeEnd{endA.min-d,endA.max-d};
        return penetrates(swept(a,relativeEnd),b);
    }
    MotionCheck checkSweep(const std::map<uint32_t,world::Bounds>& desired,
                           const std::vector<uint32_t>& changed,
                           const std::vector<world::BoxUpdate>& riders)const{
        std::map<uint32_t,world::Bounds> riderTargets;
        std::map<uint32_t,uint64_t> groups;
        std::map<uint64_t,Vec3> groupDelta;
        for(const auto& r:riders){
            const auto& old=spatial_->colliders().at(r.id).bounds;
            const auto d=r.bounds.min-old.min;
            const auto e=r.bounds.max-old.max;
            if(!sameDelta(d.x,e.x)||!sameDelta(d.y,e.y)||!sameDelta(d.z,e.z)||!sameDelta(d.x,Real{})||!sameDelta(d.z,Real{}))
                return MotionCheck::OwnershipFault;
            if(r.rigidGroup){
                const auto [it,inserted]=groupDelta.emplace(r.rigidGroup,d);
                if(!inserted&&(!sameDelta(it->second.x,d.x)||!sameDelta(it->second.y,d.y)||!sameDelta(it->second.z,d.z)))
                    return MotionCheck::OwnershipFault;
            }
            groups.emplace(r.id,r.rigidGroup);
            riderTargets.emplace(r.id,r.bounds);
        }
        // External static geometry; moving riders are checked separately in
        // relative coordinates, never blindly excluded from collision.
        for(auto id:changed){
            const auto sweep=swept(leases_.at(id).bounds,desired.at(id));
            for(auto other:spatial_->query(sweep)){
                if(leases_.contains(other)||riderTargets.contains(other))continue;
                if(penetrates(sweep,spatial_->colliders().at(other).bounds))
                    return MotionCheck::Obstructed;
            }
        }
        for(const auto& [id,target]:riderTargets){
            const auto& old=spatial_->colliders().at(id).bounds;
            for(const auto& [liftId,lease]:leases_)
                if(relativeBlocked(old,target,lease.bounds,desired.at(liftId)))
                    return MotionCheck::Obstructed;
            for(const auto& [other,end]:riderTargets){
                if(other<=id)continue;
                if(groups.at(id)&&groups.at(id)==groups.at(other))continue;
                if(relativeBlocked(old,target,spatial_->colliders().at(other).bounds,end))
                    return MotionCheck::Obstructed;
            }
            const auto sweep=swept(old,target);
            for(auto other:spatial_->query(sweep)){
                if(leases_.contains(other)||riderTargets.contains(other))continue;
                if(penetrates(sweep,spatial_->colliders().at(other).bounds))
                    return MotionCheck::Obstructed;
            }
        }
        return MotionCheck::Clear;
    }
    static int64_t integer(const Json& j){
        if(!j.isNumber())throw std::invalid_argument("expected millimetre integer");
        const auto& s=j.numberLiteral();int64_t x=0;
        const auto r=std::from_chars(s.data(),s.data()+s.size(),x);
        if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||x<-100000000||x>100000000)
            throw std::invalid_argument("millimetre limit");
        return x;
    }
    // A rigid rider translation: the same delta on both corners. Exact in the deterministic mode; in the float mode
    // (min + dy) - min and (max + dy) - max differ by rounding, so they agree within a nanometre.
    static bool sameDelta(Real a,Real b){
        if constexpr(kDeterministicSimulation)return a==b;
        return fxAbs(a-b)<=realFromDouble(1e-9);
    }
    static bool valid(const world::Bounds& b){
        return b.min.x<b.max.x&&b.min.y<b.max.y&&b.min.z<b.max.z;
    }
    static bool same(const world::Bounds& a,const world::Bounds& b){
        return a.min.x==b.min.x&&a.min.y==b.min.y&&a.min.z==b.min.z&&
               a.max.x==b.max.x&&a.max.y==b.max.y&&a.max.z==b.max.z;
    }
    static bool build(const BuildingLiftAuthoredFrame& frame,const LocalBoxes& boxes,const Ids& ids,
                      std::map<uint32_t,world::Bounds>& out){
        for(const auto& n:frame.nodes){
            const auto b=boxes.find(n.id);const auto i=ids.find(n.id);
            if(b==boxes.end()||i==ids.end()||b->second.size()!=i->second.size())return false;
            for(size_t k=0;k<b->second.size();++k){
                const auto& local=b->second[k];const auto id=i->second[k];
                world::Bounds placed{local.min+n.translationFixed,local.max+n.translationFixed};
                if(!id||!valid(placed)||!out.emplace(id,placed).second)return false;
            }
        }
        return true;
    }
    world::SpatialWorld* spatial_=nullptr;
    std::optional<BuildingLiftAuthoredLayout> layout_;
    LocalBoxes boxes_;
    Ids ids_;
    std::map<uint32_t,Lease> leases_;
    std::optional<BuildingLiftAuthoredFrame> published_;
    bool faulted_=false;
};
} // namespace aiverse::building
