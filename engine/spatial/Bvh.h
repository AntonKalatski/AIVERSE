#pragma once
#include "Spatial.h"
#include "SpaceFillingCurve.h"
#include <span>
#include <limits>
namespace aiverse::lib::algorithms {
template<std::size_t N,class Id>
struct BvhEntry {Id id;typename SpatialGrid<N,Id>::Bounds bounds;};
// Median: balanced object-median splits (legacy). Sah: 16-bin surface-area
// heuristic over centroids with an integer area proxy (deterministic, no
// floating point); better trees for clustered or mixed-size content.
enum class BvhBuildPolicy {Median,Sah,Ploc};
// Region classification for hierarchical culling. A classifier must be sound:
// Outside(node) implies Outside for every box inside it, Inside(node) implies
// non-Outside for every box inside it. An entry is visible iff its own class
// is not Outside.
enum class RegionClass {Outside,Partial,Inside};

template<std::size_t N,class Id=uint64_t,std::size_t Width=2> class Bvh {
    static_assert(N>0&&(Width==2||Width==4||Width==8));
public:
    using Grid=SpatialGrid<N,Id>;
    using Bounds=typename Grid::Bounds;
    using Point=typename Grid::Point;
    using Entry=BvhEntry<N,Id>;
    using Distance=typename Grid::Distance;
private:
    struct Node {
        Bounds bounds;
        size_t begin,end,parent=0;
        std::array<size_t,Width> children{};
        size_t childCount=0;
    };
    std::vector<Entry> entries_;
    std::vector<Node> nodes_;
    size_t leafSize_=8;
    BvhBuildPolicy policy_=BvhBuildPolicy::Median;
    unsigned areaShift_=0;
    spatial::ExactU128 buildCost_{};
    std::vector<std::pair<Id,size_t>> positions_;
    std::vector<size_t> leaves_;
    std::vector<uint64_t> builtArea_; // per node, at (re)build time
    static Bounds merge(Bounds a,const Bounds& b){
        for(size_t i=0;i<N;++i){a.min[i]=std::min(a.min[i],b.min[i]);a.max[i]=std::max(a.max[i],b.max[i]);}return a;
    }
    static bool overlap(const Bounds&a,const Bounds&b){
        for(size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;
        return true;
    }
    static void validate(const Bounds& b){for(size_t i=0;i<N;++i)if(b.min[i]>b.max[i])throw std::invalid_argument("invalid BVH bounds");}
    size_t buildNode(size_t begin,size_t end,size_t parent=0){
        Bounds b=entries_[begin].bounds;
        for(size_t i=begin+1;i<end;++i)b=merge(b,entries_[i].bounds);
        size_t index=nodes_.size();nodes_.push_back({b,begin,end,parent,{ },0});
        if(end-begin<=leafSize_){
            for(size_t j=begin;j<end;++j)leaves_[j]=index;
            return index;
        }
        size_t axis=0;
        for(size_t i=1;i<N;++i)if(uint64_t(b.max[i])-uint64_t(b.min[i])>uint64_t(b.max[axis])-uint64_t(b.min[axis]))axis=i;
        const size_t count=end-begin;
        const size_t groups=std::min<size_t>(Width,1+(count-1)/leafSize_);
        if(policy_==BvhBuildPolicy::Sah){
            std::array<std::pair<size_t,size_t>,Width> groups{};
            size_t groupCount=1;groups[0]={begin,end};
            while(groupCount<Width){
                size_t pick=Width;
                for(size_t g=0;g<groupCount;++g){
                    const size_t n=groups[g].second-groups[g].first;
                    if(n>leafSize_&&(pick==Width||n>groups[pick].second-groups[pick].first))pick=g;
                }
                if(pick==Width)break;
                const auto [b,e]=groups[pick];
                size_t mid=sahSplit(b,e);
                if(!mid){mid=b+(e-b)/2;std::nth_element(entries_.begin()+std::ptrdiff_t(b),entries_.begin()+std::ptrdiff_t(mid),entries_.begin()+std::ptrdiff_t(e),medianLess(longestAxis(b,e)));}
                groups[pick]={b,mid};groups[groupCount++]={mid,e};
                std::sort(groups.begin(),groups.begin()+std::ptrdiff_t(groupCount));
            }
            for(size_t g=0;g<groupCount;++g){
                const size_t child=buildNode(groups[g].first,groups[g].second,index);
                nodes_[index].children[g]=child;
            }
            nodes_[index].childCount=groupCount;
            return index;
        }
        const auto less=[axis](const Entry& a,const Entry& b){
            if(a.bounds.min[axis]!=b.bounds.min[axis])return a.bounds.min[axis]<b.bounds.min[axis];
            if(a.bounds.max[axis]!=b.bounds.max[axis])return a.bounds.max[axis]<b.bounds.max[axis];
            return a.id<b.id;
        };
        // Balanced contiguous partitions; use the existing binary median path
        // for Width=2. Wide nodes make at most Width-1 partial partitions.
        size_t first=begin;
        for(size_t g=0;g<groups;++g){
            const size_t n=count/groups+(g>=groups-count%groups?1:0);
            const size_t last=first+n;
            if(last<end)std::nth_element(entries_.begin()+first,entries_.begin()+last,entries_.begin()+end,less);
            const size_t child=buildNode(first,last,index);
            nodes_[index].children[g]=child;
            first=last;
        }
        nodes_[index].childCount=groups;
        return index;
    }
    static auto medianLess(size_t axis){
        return [axis](const Entry& a,const Entry& b){
            if(a.bounds.min[axis]!=b.bounds.min[axis])return a.bounds.min[axis]<b.bounds.min[axis];
            if(a.bounds.max[axis]!=b.bounds.max[axis])return a.bounds.max[axis]<b.bounds.max[axis];
            return a.id<b.id;
        };
    }
    size_t longestAxis(size_t begin,size_t end)const{
        Bounds b=entries_[begin].bounds;
        for(size_t i=begin+1;i<end;++i)b=merge(b,entries_[i].bounds);
        size_t axis=0;
        for(size_t i=1;i<N;++i)if(uint64_t(b.max[i])-uint64_t(b.min[i])>uint64_t(b.max[axis])-uint64_t(b.min[axis]))axis=i;
        return axis;
    }
    static int64_t centre(const Bounds& b,size_t a){return b.min[a]+int64_t((uint64_t(b.max[a])-uint64_t(b.min[a]))/2);}
    // Integer surface-area proxy: extents scaled by a per-build shift so
    // pairwise products stay below 2^44 (capped at 2^60 after refits that
    // outgrow the build frame); never floating point.
    uint64_t areaProxy(const Bounds& b)const{
        std::array<uint64_t,N> e{};
        for(size_t i=0;i<N;++i)e[i]=std::min<uint64_t>(((uint64_t(b.max[i])-uint64_t(b.min[i]))>>areaShift_)+1,uint64_t(1)<<30);
        if constexpr(N==1)return e[0];
        uint64_t s=0;
        for(size_t i=0;i<N;++i)for(size_t j=i+1;j<N;++j)s+=e[i]*e[j];
        return s;
    }
    // PLOC (Meister & Bittner 2018): Morton-order the entries, then merge
    // mutual nearest clusters (smallest merged area, window kPlocRadius)
    // until one remains; emit the binary tree as Width-wide nodes in
    // preorder, reordering entries so every node covers a contiguous range.
    static constexpr size_t kPlocRadius=8;
    void buildPloc(){
        struct Tmp {Bounds bounds;size_t left=SIZE_MAX,right=SIZE_MAX,entry=SIZE_MAX,count=1;};
        const size_t n=entries_.size();
        Bounds root=entries_[0].bounds;for(const auto& e:entries_)root=merge(root,e.bounds);
        constexpr unsigned bits=unsigned(N<=3?63/(N>=2?N:2):63/N);
        std::vector<std::pair<uint64_t,size_t>> keyed(n);
        for(size_t i=0;i<n;++i){
            std::array<uint32_t,(N<2?2:N)> q{};
            for(size_t a=0;a<N;++a){
                const uint64_t ext=uint64_t(root.max[a])-uint64_t(root.min[a]);
                const uint64_t off=uint64_t(centre(entries_[i].bounds,a))-uint64_t(root.min[a]);
                const unsigned b=bits>32?32:bits;
                q[a]=ext?uint32_t(double(off)/double(ext)*double((uint64_t(1)<<b)-1)):0u;
            }
            keyed[i]={spatial::mortonKey<(N<2?2:N)>(q,bits>32?32:bits),i};
        }
        std::sort(keyed.begin(),keyed.end());
        std::vector<Tmp> tmp;tmp.reserve(2*n);
        std::vector<size_t> clusters(n);
        for(size_t i=0;i<n;++i){tmp.push_back({entries_[keyed[i].second].bounds,SIZE_MAX,SIZE_MAX,keyed[i].second,1});clusters[i]=i;}
        std::vector<size_t> nearest;
        while(clusters.size()>1){
            const size_t c=clusters.size();
            nearest.assign(c,0);
            for(size_t i=0;i<c;++i){
                uint64_t best=UINT64_MAX;size_t pick=i;
                const size_t lo=i>kPlocRadius?i-kPlocRadius:0,hi=std::min(c-1,i+kPlocRadius);
                for(size_t j=lo;j<=hi;++j){
                    if(j==i)continue;
                    const uint64_t a=areaProxy(merge(tmp[clusters[i]].bounds,tmp[clusters[j]].bounds));
                    if(a<best){best=a;pick=j;}
                }
                nearest[i]=pick;
            }
            std::vector<size_t> next;next.reserve(c);
            for(size_t i=0;i<c;++i){
                const size_t j=nearest[i];
                if(nearest[j]==i){
                    if(i<j){
                        Tmp m{merge(tmp[clusters[i]].bounds,tmp[clusters[j]].bounds),clusters[i],clusters[j],SIZE_MAX,
                              tmp[clusters[i]].count+tmp[clusters[j]].count};
                        tmp.push_back(m);next.push_back(tmp.size()-1);
                    }
                }else next.push_back(clusters[i]);
            }
            clusters.swap(next);
        }
        std::vector<Entry> ordered;ordered.reserve(n);
        auto gather=[&](auto&& self,size_t t)->void{
            if(tmp[t].entry!=SIZE_MAX){ordered.push_back(entries_[tmp[t].entry]);return;}
            self(self,tmp[t].left);self(self,tmp[t].right);
        };
        auto emit=[&](auto&& self,size_t t,size_t parent)->size_t{
            const size_t begin=ordered.size();
            const size_t index=nodes_.size();
            nodes_.push_back({tmp[t].bounds,begin,begin,parent,{},0});
            if(tmp[t].count<=leafSize_){
                gather(gather,t);
                nodes_[index].end=ordered.size();
                for(size_t j=begin;j<ordered.size();++j)leaves_[j]=index;
                return index;
            }
            std::vector<size_t> kids{tmp[t].left,tmp[t].right};
            while(kids.size()<Width){
                size_t pick=SIZE_MAX;uint64_t area=0;
                for(size_t k=0;k<kids.size();++k)
                    if(tmp[kids[k]].entry==SIZE_MAX&&tmp[kids[k]].count>leafSize_){
                        const uint64_t a=areaProxy(tmp[kids[k]].bounds);
                        if(pick==SIZE_MAX||a>area){pick=k;area=a;}
                    }
                if(pick==SIZE_MAX)break;
                const size_t c=kids[pick];
                kids[pick]=tmp[c].left;kids.insert(kids.begin()+ptrdiff_t(pick)+1,tmp[c].right);
            }
            std::array<size_t,Width> children{};
            for(size_t k=0;k<kids.size();++k)children[k]=self(self,kids[k],index);
            nodes_[index].children=children;nodes_[index].childCount=kids.size();nodes_[index].end=ordered.size();
            return index;
        };
        emit(emit,clusters[0],0);
        entries_=std::move(ordered);
    }
    // Best 16-bin SAH split of [begin,end); returns 0 when no bin split.
    size_t sahSplit(size_t begin,size_t end){
        constexpr size_t bins=16;
        Bounds cb{};
        for(size_t a=0;a<N;++a){cb.min[a]=cb.max[a]=centre(entries_[begin].bounds,a);}
        for(size_t i=begin+1;i<end;++i)for(size_t a=0;a<N;++a){
            const auto c=centre(entries_[i].bounds,a);
            cb.min[a]=std::min(cb.min[a],c);cb.max[a]=std::max(cb.max[a],c);
        }
        size_t axis=0;
        for(size_t a=1;a<N;++a)if(uint64_t(cb.max[a])-uint64_t(cb.min[a])>uint64_t(cb.max[axis])-uint64_t(cb.min[axis]))axis=a;
        const uint64_t extent=uint64_t(cb.max[axis])-uint64_t(cb.min[axis]);
        if(!extent)return 0;
        const uint64_t width=extent/bins+1;
        auto binOf=[&](const Entry& e){return std::min<uint64_t>(bins-1,(uint64_t(centre(e.bounds,axis))-uint64_t(cb.min[axis]))/width);};
        std::array<size_t,bins> count{};std::array<Bounds,bins> box{};
        for(size_t i=begin;i<end;++i){
            const auto k=binOf(entries_[i]);
            box[k]=count[k]?merge(box[k],entries_[i].bounds):entries_[i].bounds;++count[k];
        }
        std::array<spatial::ExactU128,bins> right{};std::array<size_t,bins> rightCount{};
        {
            Bounds acc{};size_t n=0;
            for(size_t k=bins;k-->1;){
                if(count[k]){acc=n?merge(acc,box[k]):box[k];n+=count[k];}
                rightCount[k]=n;
                right[k]=n?spatial::exactMul64(areaProxy(acc),n):spatial::ExactU128{};
            }
        }
        spatial::ExactU128 best{};size_t split=bins;
        Bounds acc{};size_t n=0;
        for(size_t k=0;k+1<bins;++k){
            if(count[k]){acc=n?merge(acc,box[k]):box[k];n+=count[k];}
            if(!n||!rightCount[k+1])continue;
            const auto cost=spatial::exactAdd(spatial::exactMul64(areaProxy(acc),n),right[k+1]);
            if(split==bins||cost<best){best=cost;split=k;}
        }
        if(split==bins)return 0;
        const auto middle=std::stable_partition(entries_.begin()+std::ptrdiff_t(begin),entries_.begin()+std::ptrdiff_t(end),
            [&](const Entry& e){return binOf(e)<=split;});
        return size_t(middle-entries_.begin());
    }
    spatial::ExactU128 treeCost()const{
        spatial::ExactU128 total{};
        for(const auto& n:nodes_){
            const auto a=areaProxy(n.bounds);
            total=spatial::exactAdd(total,n.childCount?spatial::ExactU128{0,a}:spatial::exactMul64(a,n.end-n.begin));
        }
        return total;
    }
    template<class Visitor>
    void visitNode(size_t i,const Bounds& b,Visitor& visitor)const{
        const auto& n=nodes_[i];if(!overlap(n.bounds,b))return;
        if(!n.childCount){
            for(size_t j=n.begin;j<n.end;++j)
                if(overlap(entries_[j].bounds,b))visitor(entries_[j].id);
        }else for(size_t c=0;c<n.childCount;++c)visitNode(n.children[c],b,visitor);
    }
    void nearestNode(size_t i,const Point& p,size_t k,std::vector<std::pair<Distance,Id>>& top)const{
        const auto& n=nodes_[i];
        if(!n.childCount){
            for(size_t j=n.begin;j<n.end;++j){
                const std::pair<Distance,Id> item{Grid::distanceSquared(p,entries_[j].bounds),entries_[j].id};
                if(top.size()==k&&!(item<top.back()))continue;
                top.insert(std::upper_bound(top.begin(),top.end(),item),item);
                if(top.size()>k)top.pop_back();
            }
            return;
        }
        std::array<std::pair<Distance,size_t>,Width> order{};
        for(size_t c=0;c<n.childCount;++c)order[c]={Grid::distanceSquared(p,nodes_[n.children[c]].bounds),n.children[c]};
        std::sort(order.begin(),order.begin()+std::ptrdiff_t(n.childCount));
        for(size_t c=0;c<n.childCount;++c){
            // Equal distance is not pruned: it may still hold a smaller ID.
            if(top.size()==k&&top.back().first<order[c].first)break;
            nearestNode(order[c].second,p,k,top);
        }
    }
    template<class Classifier,class Visitor>
    void visibleNode(size_t i,const Classifier& classify,Visitor& visitor)const{
        const Node& n=nodes_[i];
        const RegionClass c=classify(n.bounds);
        if(c==RegionClass::Outside)return;
        if(c==RegionClass::Inside){for(size_t j=n.begin;j<n.end;++j)visitor(entries_[j].id);return;}
        if(!n.childCount){
            for(size_t j=n.begin;j<n.end;++j)if(classify(entries_[j].bounds)!=RegionClass::Outside)visitor(entries_[j].id);
            return;
        }
        for(size_t k=0;k<n.childCount;++k)visibleNode(n.children[k],classify,visitor);
    }
    template<class OldClassifier,class NewClassifier,class Visitor>
    void deltaNode(size_t i,const OldClassifier& before,const NewClassifier& after,Visitor& visitor)const{
        const Node& n=nodes_[i];
        const RegionClass a=before(n.bounds),b=after(n.bounds);
        if(a==b&&a!=RegionClass::Partial)return;
        if(a==RegionClass::Outside&&b==RegionClass::Inside){for(size_t j=n.begin;j<n.end;++j)visitor(entries_[j].id,true);return;}
        if(a==RegionClass::Inside&&b==RegionClass::Outside){for(size_t j=n.begin;j<n.end;++j)visitor(entries_[j].id,false);return;}
        if(!n.childCount){
            for(size_t j=n.begin;j<n.end;++j){
                const bool wasVisible=a==RegionClass::Inside||(a==RegionClass::Partial&&before(entries_[j].bounds)!=RegionClass::Outside);
                const bool isVisible=b==RegionClass::Inside||(b==RegionClass::Partial&&after(entries_[j].bounds)!=RegionClass::Outside);
                if(wasVisible!=isVisible)visitor(entries_[j].id,isVisible);
            }
            return;
        }
        for(size_t k=0;k<n.childCount;++k)deltaNode(n.children[k],before,after,visitor);
    }
    template<class Visitor>
    void pairNodes(size_t a,const Bvh& other,size_t b,Visitor& visitor)const{
        const auto& na=nodes_[a];const auto& nb=other.nodes_[b];
        if(!overlap(na.bounds,nb.bounds))return;
        if(!na.childCount&&!nb.childCount){
            for(size_t i=na.begin;i<na.end;++i)
                for(size_t j=nb.begin;j<nb.end;++j)
                    if(overlap(entries_[i].bounds,other.entries_[j].bounds))visitor(entries_[i].id,other.entries_[j].id);
            return;
        }
        if(!nb.childCount||(na.childCount&&na.end-na.begin>=nb.end-nb.begin)){
            for(size_t c=0;c<na.childCount;++c)pairNodes(na.children[c],other,b,visitor);
        }else{
            for(size_t c=0;c<nb.childCount;++c)pairNodes(a,other,nb.children[c],visitor);
        }
    }
    template<class Visitor>
    void selfNode(size_t a,Visitor& visitor)const{
        const auto& n=nodes_[a];
        if(!n.childCount){
            for(size_t i=n.begin;i<n.end;++i)
                for(size_t j=i+1;j<n.end;++j)
                    if(overlap(entries_[i].bounds,entries_[j].bounds))visitor(entries_[i].id,entries_[j].id);
            return;
        }
        for(size_t c=0;c<n.childCount;++c)selfNode(n.children[c],visitor);
        for(size_t c=0;c<n.childCount;++c)
            for(size_t d=c+1;d<n.childCount;++d)pairNodes(n.children[c],*this,n.children[d],visitor);
    }
    void refreshNode(size_t i){
        auto& n=nodes_[i];
        if(!n.childCount){n.bounds=entries_[n.begin].bounds;for(size_t j=n.begin+1;j<n.end;++j)n.bounds=merge(n.bounds,entries_[j].bounds);}
        else {
            n.bounds=nodes_[n.children[0]].bounds;
            for(size_t c=1;c<n.childCount;++c)n.bounds=merge(n.bounds,nodes_[n.children[c]].bounds);
        }
    }
public:
    struct RefitStats {size_t changedEntries=0,visitedNodes=0;};
    void build(std::span<const Entry> entries,size_t leafSize=8,BvhBuildPolicy policy=BvhBuildPolicy::Median){
        if(!leafSize)throw std::invalid_argument("invalid leaf size");
        Bvh next;next.leafSize_=leafSize;next.policy_=policy;next.entries_.assign(entries.begin(),entries.end());
        for(const auto& e:next.entries_)validate(e.bounds);
        std::sort(next.entries_.begin(),next.entries_.end(),[](const Entry&a,const Entry&b){return a.id<b.id;});
        for(size_t i=1;i<next.entries_.size();++i)if(next.entries_[i-1].id==next.entries_[i].id)throw std::invalid_argument("duplicate BVH id");
        next.leaves_.resize(next.entries_.size());
        if(!next.entries_.empty()){
            Bounds root=next.entries_[0].bounds;
            for(const auto& e:next.entries_)root=merge(root,e.bounds);
            uint64_t widest=0;
            for(size_t i=0;i<N;++i)widest=std::max(widest,uint64_t(root.max[i])-uint64_t(root.min[i]));
            while((widest>>next.areaShift_)>(uint64_t(1)<<20))++next.areaShift_;
            if(policy==BvhBuildPolicy::Ploc)next.buildPloc();
            else next.buildNode(0,next.entries_.size());
            next.buildCost_=next.treeCost();
            next.builtArea_.resize(next.nodes_.size());
            for(size_t i=0;i<next.nodes_.size();++i)next.builtArea_[i]=next.areaProxy(next.nodes_[i].bounds);
        }
        next.positions_.reserve(next.entries_.size());
        for(size_t i=0;i<next.entries_.size();++i)next.positions_.emplace_back(next.entries_[i].id,i);
        std::sort(next.positions_.begin(),next.positions_.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        *this=std::move(next);
    }
    // Allocation-free traversal: visitation order is tree-dependent, not
    // stable-ID order. Only use for order-independent reductions or when the
    // caller does its own ordering. No mutation during the visitor.
    template<class Visitor>
    void visitOverlapping(const Bounds& b,Visitor&& visitor)const{
        validate(b);
        if(!nodes_.empty())visitNode(0,b,visitor);
    }
    template<class Visitor>
    void visitPoint(const Point& p,Visitor&& visitor)const{
        visitOverlapping({p,p},visitor);
    }
    void query(const Bounds& b,std::vector<Id>& out)const{
        validate(b);out.clear();
        if(!nodes_.empty()){
            auto collect=[&](Id id){out.push_back(id);};
            visitNode(0,b,collect);
        }
        std::sort(out.begin(),out.end());
    }
    void queryPoint(const Point& p,std::vector<Id>& out)const{query({p,p},out);}
    // Refit existing topology; input must contain exactly the original IDs.
    void refit(std::span<const Entry> entries){
        if(entries.size()!=entries_.size())throw std::invalid_argument("BVH refit size");
        std::map<Id,Bounds> byId;
        for(const auto& e:entries){validate(e.bounds);if(!byId.emplace(e.id,e.bounds).second)throw std::invalid_argument("duplicate BVH id");}
        for(const auto& e:entries_)if(!byId.contains(e.id))throw std::invalid_argument("unknown BVH id");
        for(auto& e:entries_)e.bounds=byId.at(e.id);
        for(size_t i=nodes_.size();i>0;--i)refreshNode(i-1);
    }
    // Sparse refit: validate the entire batch before touching the tree.
    // Existing topology and IDs remain unchanged; refresh only dirty ancestors.
    RefitStats refitChanged(std::span<const Entry> changes){
        std::vector<std::pair<size_t,Bounds>> updates;
        updates.reserve(changes.size());
        for(const auto& e:changes){
            validate(e.bounds);
            auto it=std::lower_bound(positions_.begin(),positions_.end(),e.id,
                [](const auto& p,const Id& id){return p.first<id;});
            if(it==positions_.end()||!(it->first==e.id))throw std::invalid_argument("unknown BVH id");
            updates.emplace_back(it->second,e.bounds);
        }
        std::sort(updates.begin(),updates.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        for(size_t i=1;i<updates.size();++i)if(updates[i-1].first==updates[i].first)throw std::invalid_argument("duplicate BVH id");
        std::vector<size_t> dirty;
        RefitStats stats;
        for(const auto& [pos,b]:updates){
            const auto& old=entries_[pos].bounds;
            if(old.min==b.min&&old.max==b.max)continue;
            ++stats.changedEntries;
            for(size_t node=leaves_[pos];;node=nodes_[node].parent){
                dirty.push_back(node);
                if(node==0)break;
            }
        }
        std::sort(dirty.begin(),dirty.end());
        dirty.erase(std::unique(dirty.begin(),dirty.end()),dirty.end());
        for(const auto& [pos,b]:updates)entries_[pos].bounds=b;
        for(auto it=dirty.rbegin();it!=dirty.rend();++it)refreshNode(*it);
        stats.visitedNodes=dirty.size();
        return stats;
    }
    // Exact k nearest by (squared distance, ID): branch-and-bound over node
    // bounds with exact integer lower bounds. Same result as an exhaustive
    // ranking; ties broken by ID.
    void nearest(const Point& p,size_t k,std::vector<Id>& out)const{
        out.clear();if(!k||nodes_.empty())return;
        std::vector<std::pair<Distance,Id>> top;
        nearestNode(0,p,k,top);
        for(const auto& t:top)out.push_back(t.second);
    }
    // Every overlapping (this entry, other entry) pair, by simultaneous
    // traversal. Visitor order is tree-dependent; pairs() sorts.
    template<class Visitor>
    void visitOverlappingPairs(const Bvh& other,Visitor&& visitor)const{
        if(!nodes_.empty()&&!other.nodes_.empty())pairNodes(0,other,0,visitor);
    }
    void overlappingPairs(const Bvh& other,std::vector<std::pair<Id,Id>>& out)const{
        out.clear();
        visitOverlappingPairs(other,[&](Id a,Id b){out.emplace_back(a,b);});
        std::sort(out.begin(),out.end());
    }
    // Every overlapping unordered pair within this tree, reported once as
    // (smaller ID, larger ID).
    template<class Visitor>
    void visitSelfPairs(Visitor&& visitor)const{
        if(nodes_.empty())return;
        auto ordered=[&](Id a,Id b){if(b<a)std::swap(a,b);visitor(a,b);};
        selfNode(0,ordered);
    }
    void selfPairs(std::vector<std::pair<Id,Id>>& out)const{
        out.clear();
        visitSelfPairs([&](Id a,Id b){out.emplace_back(a,b);});
        std::sort(out.begin(),out.end());
    }
    // Visible entries (class != Outside); Inside subtrees are emitted without
    // per-entry tests. Tree-dependent order.
    template<class Classifier,class Visitor>
    void visitVisible(const Classifier& classify,Visitor&& visitor)const{
        if(!nodes_.empty())visibleNode(0,classify,visitor);
    }
    // Visibility delta between two regions over an UNCHANGED tree: calls
    // visitor(id,true) for entries that became visible and (id,false) for
    // entries that stopped being visible. Subtrees with the same definite
    // class in both regions are skipped; Outside<->Inside flips emit whole
    // ranges. Tree-dependent order.
    template<class OldClassifier,class NewClassifier,class Visitor>
    void visitVisibilityDelta(const OldClassifier& before,const NewClassifier& after,Visitor&& visitor)const{
        if(!nodes_.empty())deltaNode(0,before,after,visitor);
    }
    // Integer SAH-style cost of the current (possibly refitted) tree, using
    // the area scale fixed at build. Refits that inflate nodes raise it.
    spatial::ExactU128 cost()const{return treeCost();}
    spatial::ExactU128 builtCost()const{return buildCost_;}
    BvhBuildPolicy policy()const noexcept{return policy_;}
    // Rebuild from the current entries (same IDs, leaf size and policy) when
    // the refitted cost exceeds builtCost()*percent/100. Returns true if
    // rebuilt. Use at an exclusive publication barrier.
    bool rebuildIfDegraded(uint32_t percent){
        if(nodes_.empty()||!percent)return false;
        if(!(spatial::exactMulSmall(builtCost(),percent)<spatial::exactMulSmall(cost(),100)))return false;
        const std::vector<Entry> current=entries_;
        build(current,leafSize_,policy_);
        return true;
    }
    // Current bounds of an id (nullptr if absent). O(log n).
    const Bounds* boundsOf(const Id& id)const{
        auto it=std::lower_bound(positions_.begin(),positions_.end(),id,[](const auto& p,const Id& x){return p.first<x;});
        return it==positions_.end()||!(it->first==id)?nullptr:&entries_[it->second].bounds;
    }
    // Treelet repair after refits: rebuild only the topmost subtrees whose
    // area grew beyond percent% of their area at (re)build time, then
    // renumber nodes in preorder. Cheaper than a full rebuild when motion is
    // local. Returns the number of rebuilt subtrees (a degraded root
    // rebuilds everything). Use at an exclusive publication barrier.
    size_t rebuildDegradedSubtrees(uint32_t percent){
        if(nodes_.empty()||!percent||builtArea_.size()!=nodes_.size())return 0;
        auto degraded=[&](size_t i){
            return spatial::exactMul64(builtArea_[i],percent)<spatial::exactMul64(areaProxy(nodes_[i].bounds),100);
        };
        if(degraded(0)){const std::vector<Entry> current=entries_;build(current,leafSize_,policy_);return 1;}
        std::vector<size_t> targets,stack{0};
        while(!stack.empty()){
            const size_t i=stack.back();stack.pop_back();
            const Node& n=nodes_[i];
            for(size_t c=n.childCount;c-->0;){
                const size_t child=n.children[c];
                if(!nodes_[child].childCount)continue;
                if(degraded(child))targets.push_back(child);else stack.push_back(child);
            }
        }
        if(targets.empty())return 0;
        const size_t oldCount=nodes_.size();
        for(const size_t t:targets){
            const size_t begin=nodes_[t].begin,end=nodes_[t].end,parent=nodes_[t].parent;
            const size_t fresh=buildNode(begin,end,parent);
            Node& p=nodes_[parent];
            for(size_t c=0;c<p.childCount;++c)if(p.children[c]==t)p.children[c]=fresh;
            for(size_t j=begin;j<end;++j){
                auto it=std::lower_bound(positions_.begin(),positions_.end(),entries_[j].id,[](const auto& q,const Id& x){return q.first<x;});
                it->second=j;
            }
        }
        // Preorder renumbering drops the replaced subtrees.
        std::vector<size_t> remap(nodes_.size(),SIZE_MAX);
        std::vector<Node> order;order.reserve(nodes_.size());
        std::vector<uint64_t> area;area.reserve(nodes_.size());
        auto visit=[&](auto&& self,size_t i)->void{
            remap[i]=order.size();order.push_back(nodes_[i]);
            area.push_back(i>=oldCount?areaProxy(nodes_[i].bounds):builtArea_[i]);
            for(size_t c=0;c<nodes_[i].childCount;++c)self(self,nodes_[i].children[c]);
        };
        visit(visit,0);
        for(auto& n:order){
            n.parent=remap[n.parent];
            for(size_t c=0;c<n.childCount;++c)n.children[c]=remap[n.children[c]];
        }
        for(auto& l:leaves_)l=remap[l];
        nodes_=std::move(order);builtArea_=std::move(area);
        return targets.size();
    }
    size_t size()const{return entries_.size();}
    size_t nodeCount()const{return nodes_.size();}
    static constexpr size_t fanout() noexcept{return Width;}
};
template<class Id=uint64_t> using Bvh2D=Bvh<2,Id>;
template<class Id=uint64_t> using Bvh3D=Bvh<3,Id>;
template<std::size_t N,class Id=uint64_t> using Bvh4=Bvh<N,Id,4>;
template<std::size_t N,class Id=uint64_t> using Bvh8=Bvh<N,Id,8>;
}
