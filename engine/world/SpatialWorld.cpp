#include "engine/mechanics/world/SpatialWorld.h"
#include "engine/spatial/GridSegment.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <stdexcept>
#include <utility>

namespace aiverse::world {
namespace {
Real component(Vec3 v,int a) { return a==0?v.x:a==1?v.y:v.z; }
}
bool overlaps(const Bounds& a,const Bounds& b) {
    return a.min.x<=b.max.x && a.max.x>=b.min.x && a.min.y<=b.max.y && a.max.y>=b.min.y && a.min.z<=b.max.z && a.max.z>=b.min.z;
}
bool intersect(Vec3 start,Vec3 delta,const Bounds& b,Real& t,Vec3& normal) {
    Real enter{},leave=1_fx; normal={};
    for(int a=0;a<3;++a) {
        auto p=component(start,a),d=component(delta,a),lo=component(b.min,a),hi=component(b.max,a);
        if(d == Real{}) { if(p<lo || p>hi)return false; continue; }
        auto first=(lo-p)/d,last=(hi-p)/d; Real sign=-1_fx;
        if(first>last) { std::swap(first,last);sign=1_fx; }
        if(first>=enter) { enter=first;normal={};if(a==0)normal.x=sign;else if(a==1)normal.y=sign;else normal.z=sign; }
        leave=fxMin(leave,last);
        if(enter>leave)return false;
    }
    if(leave<Real{} || enter>1_fx)return false;
    t=enter;return true;
}
SpatialWorld::Index::Bounds SpatialWorld::rawBounds(Bounds b) {
    return {{q16(b.min.x),q16(b.min.y),q16(b.min.z)},{q16(b.max.x),q16(b.max.y),q16(b.max.z)}};
}
Cell SpatialWorld::cell(Vec3 p) const {
    const auto c=index_.cellOf({q16(p.x),q16(p.y),q16(p.z)});
    return {int32_t(c[0]),int32_t(c[1]),int32_t(c[2])};
}
uint64_t SpatialWorld::nextMutationVersion() {
    static std::atomic<uint64_t> sequence{0};
    auto value=sequence.load(std::memory_order_relaxed);
    do {
        if(value==std::numeric_limits<uint64_t>::max())
            throw std::overflow_error("SpatialWorld mutation identity exhausted");
    } while(!sequence.compare_exchange_weak(value,value+1,std::memory_order_relaxed));
    return value+1;
}
bool SpatialWorld::publishCopyIfCurrent(SpatialWorld&& candidate,uint64_t expectedVersion) {
    if(this==&candidate||mutationVersion_!=expectedVersion||
       cellSize_!=candidate.cellSize_)return false;
    const auto version=nextMutationVersion();
    *this=std::move(candidate);
    mutationVersion_=version;
    return true;
}
bool SpatialWorld::applyBoxBatch(const std::vector<BoxUpdate>& updates) {
    constexpr size_t kMaxUpdates=4096,kMaxMemberships=262144,kMaxCellsPerBox=4096;
    constexpr auto limit=Real::fromInt(1000000);
    if(updates.size()>kMaxUpdates)return false;
    if(updates.empty())return true;
    // Cell memberships a box occupies in the shared grid; boxes above the
    // per-object cell budget live in its bounded oversized list (0 cells).
    auto memberships=[&](const Bounds& box){
        const auto lo=cell(box.min),hi=cell(box.max);
        const int64_t nx=int64_t(hi.x)-lo.x+1,ny=int64_t(hi.y)-lo.y+1,nz=int64_t(hi.z)-lo.z+1;
        if(nx<=0||ny<=0||nz<=0||nx>int64_t(kMaxCellsPerBox)||ny>int64_t(kMaxCellsPerBox)||nz>int64_t(kMaxCellsPerBox)||
           nx*ny*nz>int64_t(kMaxCellsPerBox))return size_t(0);
        return size_t(nx*ny*nz);
    };
    std::map<uint32_t,Collider> pending;
    size_t total=0;
    for(const auto& u:updates){
        const auto& b=u.bounds;
        if(!u.id||pending.contains(u.id)||colliderGeneration(u.id)!=u.expectedGeneration||
           triangles_.contains(u.id)||b.min.x>=b.max.x||b.min.y>=b.max.y||b.min.z>=b.max.z)return false;
        for(auto p:{b.min,b.max})
            if(p.x < -limit||p.x>limit||p.y < -limit||p.y>limit||p.z < -limit||p.z>limit)return false;
        const size_t next=memberships(b);
        const size_t prev=u.expectedGeneration?memberships(colliders_.at(u.id).bounds):0;
        if(next+prev>kMaxMemberships-total)return false;
        total+=next+prev;
        pending.emplace(u.id,Collider{u.id,b,0});
    }
    // Allocate and reserve generations before changing the live maps. Global
    // generation gaps on allocation/overflow failure are harmless.
    uint64_t last=mutationVersion_;
    for(auto& [id,box]:pending){(void)id;box.generation=nextMutationVersion();last=box.generation;}
    // Commit through the shared SPATIUM grid. The existing owner exclusion
    // prevents queries observing this phase.
    for(const auto& [id,box]:pending){
        index_.upsert(id,rawBounds(box.bounds));
        colliders_.insert_or_assign(id,box);
    }
    mutationVersion_=last;
    return true;
}
bool SpatialWorld::add(Collider c) {
    constexpr auto limit=Real::fromInt(1000000);
    for(auto p:{c.bounds.min,c.bounds.max})if(p.x< -limit||p.x>limit||p.y< -limit||p.y>limit||p.z< -limit||p.z>limit)return false;
    if(c.id==0||c.bounds.min.x>=c.bounds.max.x||c.bounds.min.y>=c.bounds.max.y||c.bounds.min.z>=c.bounds.max.z)return false;
    remove(c.id);
    c.generation=nextMutationVersion();mutationVersion_=c.generation;
    colliders_.emplace(c.id,c);
    index_.upsert(c.id,rawBounds(c.bounds));
    return true;
}
void SpatialWorld::remove(uint32_t id) {
    auto it=colliders_.find(id);if(it==colliders_.end())return;
    mutationVersion_=nextMutationVersion();
    index_.erase(id);triangles_.erase(id);colliders_.erase(it);
}
void SpatialWorld::clear(){mutationVersion_=nextMutationVersion();colliders_.clear();index_.clear();triangles_.clear();maxTriangleExtentRaw_=0;}
std::vector<uint32_t> SpatialWorld::query(Bounds b) const {
    std::vector<uint32_t> result;
    // The historical API accepted inverted query intervals and evaluated
    // the inclusive overlap formula literally. Preserve that behavior rather
    // than passing inverted intervals into the validated generic grid.
    if(b.min.x>b.max.x||b.min.y>b.max.y||b.min.z>b.max.z) {
        for(const auto& [id,c]:colliders_)if(overlaps(b,c.bounds))result.push_back(id);
        return result;
    }
    index_.query(rawBounds(b),result);
    return result;
}
// Candidates for a swept cast. Short casts use the swept-box query. A long
// cast whose swept box spans too many cells makes the grid scan every
// collider; when the world is large enough for it to pay off, walk the cells
// of the centre segment (exact integer DDA), widen each by the half extent
// plus a conservative margin, and gather memberships of those cells once.
// Candidates are filtered to the swept box and sorted, so they are a subset
// of the swept-box candidates that still contains every collider the narrow
// phase can report: cast() results are unchanged.
std::vector<uint32_t> SpatialWorld::castCandidates(Vec3 p,Vec3 end,Vec3 half,const Bounds& swept) const {
    constexpr int64_t coordinateLimit=int64_t(1)<<60;
    const auto raw=rawBounds(swept);
    const int64_t span=index_.cellSize();
    std::array<int64_t,3> lo{},hi{};
    const std::array<int64_t,3> from{q16(p.x),q16(p.y),q16(p.z)},to{q16(end.x),q16(end.y),q16(end.z)},
        extent{q16(half.x),q16(half.y),q16(half.z)};
    bool usable=true;
    for(size_t a=0;a<3;++a)
        usable=usable&&raw.min[a]<=raw.max[a]&&extent[a]>=0&&extent[a]<coordinateLimit&&
            from[a]>-coordinateLimit&&from[a]<coordinateLimit&&to[a]>-coordinateLimit&&to[a]<coordinateLimit;
    if(!usable||spatial::boundedCellRange(raw.min,raw.max,span,4096,lo,hi))return query(swept);
    // Conservative margin for fixed-point rounding in the narrow phase. Slab
    // parameters round to 2^-16 of the cast; SAT axes are rounded unit
    // vectors whose projection error grows with the distance to triangle
    // vertices (bounded by cast length plus the largest triangle extent).
    // Use 2^-10 of that (>=16x the estimate) plus 1/16 unit.
    uint64_t longest=0;
    for(size_t a=0;a<3;++a)longest=std::max(longest,spatial::exactAbsDiff(to[a],from[a]));
    if(longest>=uint64_t(coordinateLimit))return query(swept);
    const int64_t margin=int64_t((longest+uint64_t(maxTriangleExtentRaw_))>>10)+kQ16One/16;
    std::array<int64_t,3> grow{};
    uint64_t walk=1,neighbourhood=1;
    for(size_t a=0;a<3;++a){
        const uint64_t length=spatial::exactAbsDiff(to[a],from[a]);
        const int64_t g=extent[a]+margin;
        if(g>=coordinateLimit)return query(swept);
        grow[a]=(g+span-1)/span;
        walk+=length/uint64_t(span)+1;
        neighbourhood*=uint64_t(2*grow[a]+1);
        if(neighbourhood>4096)return query(swept);
    }
    // Cost model: a cell lookup costs roughly 16 collider overlap tests.
    if(walk>65536||walk*neighbourhood*16>uint64_t(colliders_.size()))return query(swept);
    std::vector<std::array<int64_t,3>> cells;
    const bool complete=spatial::visitSegmentCells(from,to,span,size_t(walk),[&](const std::array<int64_t,3>& c){
        std::array<int64_t,3> l{},h{};
        for(size_t a=0;a<3;++a){
            l[a]=std::max(c[a]-grow[a],spatial::integerCellFloor(raw.min[a],span));
            h[a]=std::min(c[a]+grow[a],spatial::integerCellFloor(raw.max[a],span));
            if(l[a]>h[a])return;
        }
        spatial::visitCellRange(l,h,[&](const std::array<int64_t,3>& k){cells.push_back(k);});
    });
    if(!complete)return query(swept);
    std::sort(cells.begin(),cells.end());
    cells.erase(std::unique(cells.begin(),cells.end()),cells.end());
    std::vector<uint32_t> result;
    auto consider=[&](uint32_t id){result.push_back(id);};
    for(const auto& c:cells)index_.visitCell(c,consider);
    index_.visitLarge(consider);
    std::sort(result.begin(),result.end());
    result.erase(std::unique(result.begin(),result.end()),result.end());
    result.erase(std::remove_if(result.begin(),result.end(),[&](uint32_t id){
        const auto* b=index_.boundsOf(id);
        for(size_t a=0;a<3;++a)if(b->max[a]<raw.min[a]||raw.max[a]<b->min[a])return true;
        return false;
    }),result.end());
    return result;
}
Hit SpatialWorld::cast(Vec3 p,Vec3 delta,Vec3 half) const {
    auto end=p+delta;Bounds swept{{fxMin(p.x,end.x)-half.x,fxMin(p.y,end.y)-half.y,fxMin(p.z,end.z)-half.z},
                                {fxMax(p.x,end.x)+half.x,fxMax(p.y,end.y)+half.y,fxMax(p.z,end.z)+half.z}};
    Hit hit;
    for(auto id:castCandidates(p,end,half,swept)) {
        auto candidate=castCollider(id,p,delta,half);
        if(candidate.hit&&(!hit.hit||candidate.fraction<hit.fraction))hit=candidate;
    }
    return hit;
}
Vec3 relativeTo(Vec3 p,Cell c,int size) {
    return p-Vec3{Real::fromInt(int64_t(c.x)*size),Real::fromInt(int64_t(c.y)*size),Real::fromInt(int64_t(c.z)*size)};
}
void Streamer::pump(size_t budget,const Load& load,const Unload& unload) {
    // Load first: a failed replacement must not destroy still-useful resident content.
    for(auto c:desired_)if(!resident_.contains(c)&&budget){--budget;if(load(c))resident_.insert(c);}
    if(!ready())return;
    for(auto it=resident_.begin();it!=resident_.end();)if(!desired_.contains(*it)){unload(*it);it=resident_.erase(it);}else ++it;
}
bool Streamer::ready() const {for(auto c:desired_)if(!resident_.contains(c))return false;return true;}
}
