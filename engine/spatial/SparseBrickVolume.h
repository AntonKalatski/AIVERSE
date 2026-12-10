#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace aiverse::spatial {

// Sparse voxel volume (VDB / brickmap style): a top-level ordered index of
// 8x8x8 bricks keyed by integer brick coordinates, each brick holding a dense
// value array plus a 512-bit active mask. Voxels outside active bricks (and
// inactive voxels inside them) read as the background value. Generic over the
// voxel value T, so the same layout serves SDF distances, cave occupancy,
// smoke density or voxel GI radiance.
//
// Coordinates: voxel v covers the half-open box [v, v+1) on each axis. Valid
// voxel coordinates satisfy |v| < 2^30 on every axis; set() refuses others.
// Brick coordinate = floor(v / 8) (arithmetic shift), local index inside the
// brick = lx + 8*(ly + 8*lz).
// Ordering: bricks iterate in lexicographic (x, y, z) brick-coordinate order,
// voxels inside a brick in local-index order (x fastest), independent of the
// insertion history. A brick whose last active voxel is erased is released.
// Ray march: see march(); it is a voxel DDA that skips whole empty bricks in
// closed form while visiting exactly the voxels a plain voxel-by-voxel DDA
// with the same crossing rule would visit.
using VoxelCoord=std::array<int32_t,3>;

struct SparseBrickStats {
    std::size_t brickCount=0;        // allocated, active bricks
    std::size_t pooledBricks=0;      // brick slots held (active + free)
    std::size_t activeVoxelCount=0;
    std::size_t brickBytes=0;        // pooled brick storage
    std::size_t indexBytes=0;        // estimate of the ordered index (node payload + 4 pointers)
    std::size_t totalBytes=0;
};

enum class BrickMarchStatus {Finished,Stopped,BudgetExhausted,Invalid};

template<class T>
class SparseBrickVolume {
public:
    static constexpr int kBrickLog2=3;
    static constexpr int kBrickSize=1<<kBrickLog2;
    static constexpr int kBrickVoxels=kBrickSize*kBrickSize*kBrickSize;
    static constexpr int32_t kCoordLimit=int32_t(1)<<30;

    struct Brick {
        std::array<T,kBrickVoxels> values{};
        std::array<uint64_t,kBrickVoxels/64> mask{};
        uint32_t activeCount=0;
        bool active(int local)const{return (mask[std::size_t(local>>6)]>>(local&63))&1u;}
    };

    explicit SparseBrickVolume(const T& background=T{}):background_(background){}

    static bool validCoord(const VoxelCoord& v){
        for(int a=0;a<3;++a)if(v[a]>=kCoordLimit||v[a]<=-kCoordLimit)return false;
        return true;
    }
    static VoxelCoord brickOf(const VoxelCoord& v){return {v[0]>>kBrickLog2,v[1]>>kBrickLog2,v[2]>>kBrickLog2};}
    static int localIndex(const VoxelCoord& v){
        return (v[0]&(kBrickSize-1))+kBrickSize*((v[1]&(kBrickSize-1))+kBrickSize*(v[2]&(kBrickSize-1)));
    }
    static VoxelCoord voxelOf(const VoxelCoord& brick,int local){
        return {brick[0]*kBrickSize+(local&7),brick[1]*kBrickSize+((local>>3)&7),brick[2]*kBrickSize+(local>>6)};
    }

    const T& background()const{return background_;}
    std::size_t brickCount()const{return index_.size();}
    std::size_t activeVoxelCount()const{return activeVoxels_;}
    bool empty()const{return index_.empty();}

    void clear(){index_.clear();bricks_.clear();free_.clear();activeVoxels_=0;}

    // Activates v with value. Returns false (no change) for out-of-range coordinates.
    bool set(const VoxelCoord& v,const T& value){
        if(!validCoord(v))return false;
        const VoxelCoord key=brickOf(v);
        auto it=index_.find(key);
        uint32_t slot=0;
        if(it==index_.end()){
            if(!free_.empty()){slot=free_.back();free_.pop_back();}
            else{slot=uint32_t(bricks_.size());bricks_.emplace_back();bricks_.back().values.fill(background_);}
            index_.emplace(key,slot);
        }else slot=it->second;
        Brick& b=bricks_[slot];
        const int l=localIndex(v);
        b.values[std::size_t(l)]=value;
        if(!b.active(l)){b.mask[std::size_t(l>>6)]|=uint64_t(1)<<(l&63);++b.activeCount;++activeVoxels_;}
        return true;
    }
    // Deactivates v (its value returns to background). Returns true if it was active.
    bool erase(const VoxelCoord& v){
        if(!validCoord(v))return false;
        auto it=index_.find(brickOf(v));
        if(it==index_.end())return false;
        Brick& b=bricks_[it->second];
        const int l=localIndex(v);
        if(!b.active(l))return false;
        b.mask[std::size_t(l>>6)]&=~(uint64_t(1)<<(l&63));
        b.values[std::size_t(l)]=background_;
        --b.activeCount;--activeVoxels_;
        if(!b.activeCount){free_.push_back(it->second);index_.erase(it);}
        return true;
    }
    bool isActive(const VoxelCoord& v)const{
        const Brick* b=findBrick(v);
        return b&&b->active(localIndex(v));
    }
    // Value of v: the stored value when active, otherwise background.
    const T& get(const VoxelCoord& v)const{
        const Brick* b=findBrick(v);
        if(!b)return background_;
        const int l=localIndex(v);
        return b->active(l)?b->values[std::size_t(l)]:background_;
    }
    bool tryGet(const VoxelCoord& v,T& out)const{
        const Brick* b=findBrick(v);
        if(!b)return false;
        const int l=localIndex(v);
        if(!b->active(l))return false;
        out=b->values[std::size_t(l)];return true;
    }
    const Brick* findBrickByKey(const VoxelCoord& brick)const{
        auto it=index_.find(brick);
        return it==index_.end()?nullptr:&bricks_[it->second];
    }

    // fn(brickCoord, const Brick&) for every active brick in key order.
    template<class Fn>
    void forEachBrick(Fn&& fn)const{for(const auto& [key,slot]:index_)fn(key,bricks_[slot]);}

    // fn(voxelCoord, const T&) for every active voxel in brick key order, then local order.
    template<class Fn>
    void forEachActiveVoxel(Fn&& fn)const{
        for(const auto& [key,slot]:index_)visitBrick(key,bricks_[slot],[](int){return true;},fn);
    }

    // fn(voxelCoord, const T&) for every active voxel inside the inclusive box
    // [lo, hi], in the same order as forEachActiveVoxel. Returns the number of
    // voxels visited; 0 for an empty or invalid box.
    template<class Fn>
    std::size_t visitRegion(const VoxelCoord& lo,const VoxelCoord& hi,Fn&& fn)const{
        for(int a=0;a<3;++a)if(lo[a]>hi[a])return 0;
        VoxelCoord clo=lo,chi=hi;
        for(int a=0;a<3;++a){
            clo[a]=lo[a]<-kCoordLimit+1?-kCoordLimit+1:lo[a];
            chi[a]=hi[a]>kCoordLimit-1?kCoordLimit-1:hi[a];
            if(clo[a]>chi[a])return 0;
        }
        const VoxelCoord blo=brickOf(clo),bhi=brickOf(chi);
        std::size_t visited=0;
        const auto inside=[&](const VoxelCoord& key){
            return [&,key](int l){
                const VoxelCoord v=voxelOf(key,l);
                return v[0]>=clo[0]&&v[0]<=chi[0]&&v[1]>=clo[1]&&v[1]<=chi[1]&&v[2]>=clo[2]&&v[2]<=chi[2];
            };
        };
        const auto emit=[&](const VoxelCoord& v,const T& value){++visited;fn(v,value);};
        uint64_t span=1;bool dense=true;
        for(int a=0;a<3;++a){
            span*=uint64_t(int64_t(bhi[a])-blo[a]+1);
            if(span>uint64_t(index_.size())){dense=false;break;}
        }
        if(dense){
            for(int32_t x=blo[0];x<=bhi[0];++x)for(int32_t y=blo[1];y<=bhi[1];++y)for(int32_t z=blo[2];z<=bhi[2];++z){
                const VoxelCoord key{x,y,z};
                auto it=index_.find(key);
                if(it!=index_.end())visitBrick(key,bricks_[it->second],inside(key),emit);
            }
        }else{
            for(auto it=index_.lower_bound(VoxelCoord{blo[0],std::numeric_limits<int32_t>::min(),0});
                it!=index_.end()&&it->first[0]<=bhi[0];++it){
                const VoxelCoord& key=it->first;
                if(key[1]<blo[1]||key[1]>bhi[1]||key[2]<blo[2]||key[2]>bhi[2])continue;
                visitBrick(key,bricks_[it->second],inside(key),emit);
            }
        }
        return visited;
    }

    // Ray march in voxel space (world callers divide by voxel size first):
    // visits the active voxels crossed by origin + t*dir, t in [tMin, tMax],
    // in increasing t. fn(voxel, value, tEnter, tExit) returns true to stop.
    // The walk is a voxel DDA in double precision: the crossing parameter of
    // the face leaving voxel c along axis a is (plane - origin[a]) / dir[a]
    // with plane = c+1 (dir>0) or c (dir<0); the next step takes the axis with
    // the smallest crossing, ties x before y before z. Empty bricks are crossed
    // in one step by evaluating the same rule in closed form, so the visited
    // set equals a plain voxel-by-voxel walk. maxSteps bounds the voxel visits
    // inside allocated bricks plus brick skips. Invalid: non-finite input,
    // tMin > tMax, or the start point outside the coordinate range.
    template<class Fn>
    BrickMarchStatus march(const std::array<float,3>& origin,const std::array<float,3>& dir,
                           float tMin,float tMax,std::size_t maxSteps,Fn&& fn)const{
        if(!std::isfinite(tMin)||!std::isfinite(tMax)||tMin>tMax)return BrickMarchStatus::Invalid;
        double o[3],d[3];
        VoxelCoord cell{};int step[3];
        for(int a=0;a<3;++a){
            if(!std::isfinite(origin[a])||!std::isfinite(dir[a]))return BrickMarchStatus::Invalid;
            o[a]=origin[a];d[a]=dir[a];
            const double p=std::floor(o[a]+double(tMin)*d[a]);
            if(!(p>-double(kCoordLimit)&&p<double(kCoordLimit)))return BrickMarchStatus::Invalid;
            cell[a]=int32_t(p);
            step[a]=d[a]>0?1:(d[a]<0?-1:0);
        }
        const double inf=std::numeric_limits<double>::infinity();
        const auto crossing=[&](int a,int64_t c)->double{
            if(!step[a])return inf;
            const double plane=double(step[a]>0?c+1:c);
            return (plane-o[a])/d[a];
        };
        // Lexicographic (t, axis) order of the merge of per-axis crossings.
        const auto before=[](double ta,int a,double tb,int b){return ta<tb||(ta==tb&&a<b);};
        double tEnter=tMin;
        const Brick* cached=nullptr;VoxelCoord cachedKey{};bool haveCache=false;
        for(std::size_t steps=0;;++steps){
            if(steps>=maxSteps)return BrickMarchStatus::BudgetExhausted;
            if(!validCoord(cell))return BrickMarchStatus::Finished;
            const VoxelCoord key=brickOf(cell);
            if(!haveCache||key!=cachedKey){cachedKey=key;cached=findBrickByKey(key);haveCache=true;}
            if(cached){
                int axis=0;double tNext=crossing(0,cell[0]);
                for(int a=1;a<3;++a){const double t=crossing(a,cell[a]);if(before(t,a,tNext,axis)){tNext=t;axis=a;}}
                const int l=localIndex(cell);
                if(cached->active(l)&&fn(std::as_const(cell),cached->values[std::size_t(l)],tEnter,tNext<double(tMax)?tNext:double(tMax)))
                    return BrickMarchStatus::Stopped;
                if(!(tNext<=double(tMax)))return BrickMarchStatus::Finished;
                cell[axis]+=step[axis];tEnter=tNext;
                continue;
            }
            // Empty brick: find the first crossing that leaves it.
            int axis=-1;double tExit=inf;int64_t exitCell[3]{};
            for(int a=0;a<3;++a){
                if(!step[a])continue;
                const int64_t base=int64_t(key[a])*kBrickSize;
                exitCell[a]=step[a]>0?base+kBrickSize-1:base;
                const double t=crossing(a,exitCell[a]);
                if(axis<0||before(t,a,tExit,axis)){tExit=t;axis=a;}
            }
            if(axis<0||!(tExit<=double(tMax)))return BrickMarchStatus::Finished;
            for(int b=0;b<3;++b){
                if(b==axis||!step[b])continue;
                int64_t c=cell[b];
                while(c!=exitCell[b]&&before(crossing(b,c),b,tExit,axis))c+=step[b];
                cell[b]=int32_t(c);
            }
            cell[axis]=int32_t(exitCell[axis]+step[axis]);
            tEnter=tExit;
        }
    }

    SparseBrickStats stats()const{
        SparseBrickStats s;
        s.brickCount=index_.size();
        s.pooledBricks=bricks_.size();
        s.activeVoxelCount=activeVoxels_;
        s.brickBytes=bricks_.capacity()*sizeof(Brick)+free_.capacity()*sizeof(uint32_t);
        s.indexBytes=index_.size()*(sizeof(VoxelCoord)+sizeof(uint32_t)+4*sizeof(void*));
        s.totalBytes=s.brickBytes+s.indexBytes+sizeof(*this);
        return s;
    }

private:
    const Brick* findBrick(const VoxelCoord& v)const{
        if(!validCoord(v))return nullptr;
        return findBrickByKey(brickOf(v));
    }
    template<class Keep,class Fn>
    static void visitBrick(const VoxelCoord& key,const Brick& b,Keep&& keep,Fn& fn){
        for(int w=0;w<kBrickVoxels/64;++w){
            uint64_t bits=b.mask[std::size_t(w)];
            while(bits){
                const int l=w*64+std::countr_zero(bits);
                bits&=bits-1;
                if(keep(l))fn(voxelOf(key,l),b.values[std::size_t(l)]);
            }
        }
    }

    T background_{};
    std::map<VoxelCoord,uint32_t> index_;
    std::vector<Brick> bricks_;
    std::vector<uint32_t> free_;
    std::size_t activeVoxels_=0;
};

} // namespace aiverse::spatial
