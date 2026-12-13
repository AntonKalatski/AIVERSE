#pragma once
#include "ExactIntegerMetric.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Dynamic integer R-tree (SPATIUM stage 47) for N = 1..3. Inclusive integer
// bounds within the int32 range. Each node holds up to M children (leaves:
// entries), at least m = max(2, 4M/10) except the root; all leaves share one
// depth.
//  - insert/upsert: R* choose-subtree (least volume enlargement, then least
//    volume, then first child) and the R* split (axis by least margin sum,
//    distribution by least overlap, then least volume). No forced reinsertion.
//  - erase: condense-tree; entries of underfull nodes are reinserted.
//  - bulkLoad: Sort-Tile-Recursive packing by box centres.
// Every choice breaks ties by position and the sorts are total orders, so the
// tree shape depends only on the operation sequence. Volumes and overlaps are
// exact (128-bit), so the shape is identical on every platform.
// query returns sorted, unique ids whose bounds overlap the box.
// GPU twin: packGpuRTree + GpuRTreeQuery (GpuRTree.h).
template<std::size_t N,class Id=uint64_t,std::size_t M=8>
class RTree {
    static_assert(N>=1&&N<=3,"RTree supports 1 to 3 dimensions");
    static_assert(M>=4&&M<=64,"RTree fan-out must be 4..64");
public:
    struct Bounds { std::array<int64_t,N> min{},max{}; };
    static constexpr std::size_t maxChildren=M;
    static constexpr std::size_t minChildren=std::max<std::size_t>(2,M*4/10);
    static constexpr uint32_t npos=0xffffffffu;
    struct Node {
        Bounds box{};
        bool leaf=true;
        uint32_t parent=npos;
        std::vector<uint32_t> kids;        // node indices, or entry indices in a leaf
    };
    struct Entry { Id id{}; Bounds box{}; uint32_t leaf=npos; };

private:
    std::vector<Node> nodes_;
    std::vector<Entry> entries_;
    std::vector<uint32_t> freeNodes_,freeEntries_;
    std::map<Id,uint32_t> index_;
    uint32_t root_=npos;

    using U128=ExactU128;
    static U128 volume(const Bounds& b){
        uint64_t e[3]={1,1,1};
        for(std::size_t i=0;i<N;++i)e[i]=uint64_t(b.max[i]-b.min[i]);
        return exactMul64(e[0]*e[1],e[2]);  // each extent < 2^32
    }
    static uint64_t margin(const Bounds& b){
        uint64_t s=0;for(std::size_t i=0;i<N;++i)s+=uint64_t(b.max[i]-b.min[i]);return s;
    }
    static Bounds unite(const Bounds& a,const Bounds& b){
        Bounds r;
        for(std::size_t i=0;i<N;++i){r.min[i]=std::min(a.min[i],b.min[i]);r.max[i]=std::max(a.max[i],b.max[i]);}
        return r;
    }
    static U128 overlap(const Bounds& a,const Bounds& b){
        uint64_t e[3]={1,1,1};
        for(std::size_t i=0;i<N;++i){
            const int64_t lo=std::max(a.min[i],b.min[i]),hi=std::min(a.max[i],b.max[i]);
            if(hi<lo)return {};
            e[i]=uint64_t(hi-lo);
        }
        return exactMul64(e[0]*e[1],e[2]);
    }
    static bool overlaps(const Bounds& a,const Bounds& b){
        for(std::size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;
        return true;
    }
    static void validate(const Bounds& b){
        for(std::size_t i=0;i<N;++i)
            if(b.min[i]>b.max[i]||b.min[i]<INT32_MIN||b.max[i]>INT32_MAX)
                throw std::invalid_argument("R-tree bounds must be ordered and within int32");
    }
    const Bounds& boxOf(const Node& n,uint32_t k)const{return n.leaf?entries_[k].box:nodes_[k].box;}
    uint32_t newNode(bool leaf,uint32_t parent){
        uint32_t i;
        if(!freeNodes_.empty()){i=freeNodes_.back();freeNodes_.pop_back();nodes_[i]=Node{};}
        else{i=uint32_t(nodes_.size());nodes_.emplace_back();}
        nodes_[i].leaf=leaf;nodes_[i].parent=parent;return i;
    }
    void setParent(uint32_t node,uint32_t k){
        if(nodes_[node].leaf)entries_[k].leaf=node;else nodes_[k].parent=node;
    }
    void recompute(uint32_t n){
        auto& node=nodes_[n];
        Bounds b=boxOf(node,node.kids[0]);
        for(std::size_t j=1;j<node.kids.size();++j)b=unite(b,boxOf(node,node.kids[j]));
        node.box=b;
    }
    // Volume enlargement comparison without subtraction: (ua-va) vs (ub-vb)
    // compares ua+vb with ub+va (all < 2^96, no wrap).
    static bool lessEnlargement(U128 ua,U128 va,U128 ub,U128 vb){
        return exactAdd(ua,vb)<exactAdd(ub,va);
    }
    uint32_t chooseChild(uint32_t n,const Bounds& b)const{
        const auto& node=nodes_[n];
        uint32_t best=node.kids[0];U128 bu{},bv{};
        for(std::size_t j=0;j<node.kids.size();++j){
            const auto& c=nodes_[node.kids[j]].box;
            const U128 v=volume(c),u=volume(unite(c,b));
            if(j==0){bu=u;bv=v;continue;}
            if(lessEnlargement(u,v,bu,bv)||(!lessEnlargement(bu,bv,u,v)&&v<bv)){best=node.kids[j];bu=u;bv=v;}
        }
        return best;
    }
    uint32_t chooseLeaf(const Bounds& b,std::size_t level)const{
        // level = how many levels above the leaves the target node sits.
        uint32_t n=root_;
        std::size_t depth=height()-1;
        while(depth>level){n=chooseChild(n,b);--depth;}
        return n;
    }
    // R* split of node n (M+1 children); returns the new sibling.
    uint32_t split(uint32_t n){
        auto& kids=nodes_[n].kids;
        const std::size_t count=kids.size();
        std::vector<uint32_t> order(kids);
        std::vector<uint32_t> bestOrder;std::size_t bestK=0;
        uint64_t bestMargin=std::numeric_limits<uint64_t>::max();
        std::size_t bestAxis=0;
        auto sorted=[&](std::size_t axis,bool byMax){
            std::vector<std::pair<uint32_t,std::size_t>> v;v.reserve(count);
            for(std::size_t j=0;j<count;++j)v.push_back({kids[j],j});
            const Node& node=nodes_[n];
            std::sort(v.begin(),v.end(),[&](const auto& x,const auto& y){
                const auto& a=boxOf(node,x.first);const auto& b=boxOf(node,y.first);
                const int64_t a0=byMax?a.max[axis]:a.min[axis],b0=byMax?b.max[axis]:b.min[axis];
                if(a0!=b0)return a0<b0;
                const int64_t a1=byMax?a.min[axis]:a.max[axis],b1=byMax?b.min[axis]:b.max[axis];
                if(a1!=b1)return a1<b1;
                return x.second<y.second;
            });
            std::vector<uint32_t> out;out.reserve(count);for(auto& e:v)out.push_back(e.first);return out;
        };
        auto groupBox=[&](const std::vector<uint32_t>& o,std::size_t from,std::size_t to){
            const Node& node=nodes_[n];
            Bounds b=boxOf(node,o[from]);
            for(std::size_t j=from+1;j<to;++j)b=unite(b,boxOf(node,o[j]));
            return b;
        };
        for(std::size_t axis=0;axis<N;++axis){
            uint64_t sum=0;
            for(bool byMax:{false,true}){
                const auto o=sorted(axis,byMax);
                for(std::size_t k=minChildren;k<=count-minChildren;++k)
                    sum+=margin(groupBox(o,0,k))+margin(groupBox(o,k,count));
            }
            if(sum<bestMargin){bestMargin=sum;bestAxis=axis;}
        }
        U128 bestOverlap{},bestVolume{};bool have=false;
        for(bool byMax:{false,true}){
            const auto o=sorted(bestAxis,byMax);
            for(std::size_t k=minChildren;k<=count-minChildren;++k){
                const Bounds a=groupBox(o,0,k),b=groupBox(o,k,count);
                const U128 ov=overlap(a,b),vol=exactAdd(volume(a),volume(b));
                if(!have||ov<bestOverlap||(ov==bestOverlap&&vol<bestVolume)){
                    have=true;bestOverlap=ov;bestVolume=vol;bestOrder=o;bestK=k;
                }
            }
        }
        const bool leaf=nodes_[n].leaf;
        const uint32_t sibling=newNode(leaf,nodes_[n].parent);
        nodes_[n].kids.assign(bestOrder.begin(),bestOrder.begin()+std::ptrdiff_t(bestK));
        nodes_[sibling].kids.assign(bestOrder.begin()+std::ptrdiff_t(bestK),bestOrder.end());
        for(uint32_t k:nodes_[sibling].kids)setParent(sibling,k);
        recompute(n);recompute(sibling);
        return sibling;
    }
    // Adds child k (entry or node) to node n and fixes the path to the root.
    void attach(uint32_t n,uint32_t k){
        nodes_[n].kids.push_back(k);setParent(n,k);
        uint32_t cur=n;
        while(true){
            uint32_t sibling=npos;
            if(nodes_[cur].kids.size()>M)sibling=split(cur);
            else recompute(cur);
            const uint32_t parent=nodes_[cur].parent;
            if(sibling!=npos){
                if(parent==npos){
                    const uint32_t r=newNode(false,npos);
                    nodes_[r].kids={cur,sibling};nodes_[cur].parent=r;nodes_[sibling].parent=r;
                    recompute(r);root_=r;return;
                }
                nodes_[parent].kids.push_back(sibling);nodes_[sibling].parent=parent;
            }
            if(parent==npos)return;
            cur=parent;
        }
    }
    void insertEntry(uint32_t e){
        if(root_==npos){root_=newNode(true,npos);}
        attach(chooseLeaf(entries_[e].box,0),e);
    }
    void insertNode(uint32_t node,std::size_t level){
        attach(chooseLeaf(nodes_[node].box,level+1),node);
    }
    std::size_t levelOf(uint32_t n)const{
        std::size_t l=0;while(!nodes_[n].leaf){n=nodes_[n].kids[0];++l;}return l;
    }
    void freeNode(uint32_t n){nodes_[n].kids.clear();freeNodes_.push_back(n);}
    void condense(uint32_t leaf){
        std::vector<std::pair<uint32_t,std::size_t>> orphans;  // (node, its level)
        std::vector<uint32_t> orphanEntries;
        uint32_t cur=leaf;std::size_t level=0;
        while(cur!=root_){
            const uint32_t parent=nodes_[cur].parent;
            if(nodes_[cur].kids.size()<minChildren){
                auto& pk=nodes_[parent].kids;
                pk.erase(std::find(pk.begin(),pk.end(),cur));
                if(nodes_[cur].leaf)for(uint32_t e:nodes_[cur].kids)orphanEntries.push_back(e);
                else for(uint32_t c:nodes_[cur].kids)orphans.push_back({c,level-1});
                freeNode(cur);
            }else recompute(cur);
            cur=parent;++level;
        }
        if(!nodes_[root_].kids.empty())recompute(root_);
        // Reinsert subtrees highest first, then entries, in removal order.
        std::stable_sort(orphans.begin(),orphans.end(),[](const auto& a,const auto& b){return a.second>b.second;});
        for(auto [node,l]:orphans){
            shrinkRoot();
            if(root_==npos||levelOf(root_)<=l){reinsertSubtreeEntries(node);continue;}
            insertNode(node,l);
        }
        for(uint32_t e:orphanEntries){shrinkRoot();insertEntry(e);}
        shrinkRoot();
    }
    void reinsertSubtreeEntries(uint32_t node){
        std::vector<uint32_t> es;collect(node,es,true);
        for(uint32_t e:es){shrinkRoot();insertEntry(e);}
    }
    void collect(uint32_t n,std::vector<uint32_t>& es,bool release){
        if(nodes_[n].leaf)for(uint32_t e:nodes_[n].kids)es.push_back(e);
        else for(uint32_t c:nodes_[n].kids)collect(c,es,release);
        if(release)freeNode(n);
    }
    void shrinkRoot(){
        if(root_==npos)return;
        if(nodes_[root_].kids.empty()){freeNode(root_);root_=npos;return;}
        while(!nodes_[root_].leaf&&nodes_[root_].kids.size()==1){
            const uint32_t child=nodes_[root_].kids[0];
            freeNode(root_);root_=child;nodes_[root_].parent=npos;
        }
    }
    // Sort-Tile-Recursive grouping of items (boxes) into runs of at most M.
    std::vector<std::vector<uint32_t>> tile(std::vector<uint32_t> items,bool leaves){
        auto boxAt=[&](uint32_t k)->const Bounds&{return leaves?entries_[k].box:nodes_[k].box;};
        std::vector<std::vector<uint32_t>> groups;
        auto rec=[&](auto&& self,std::vector<uint32_t>& v,std::size_t axis)->void{
            std::stable_sort(v.begin(),v.end(),[&](uint32_t a,uint32_t b){
                const auto& x=boxAt(a);const auto& y=boxAt(b);
                const int64_t cx=x.min[axis]+x.max[axis],cy=y.min[axis]+y.max[axis];
                return cx<cy;
            });
            if(axis+1==N){
                // Even runs: with more than M items every run holds at least
                // M/2 >= minChildren.
                const std::size_t g=(v.size()+M-1)/M;
                std::size_t at=0;
                for(std::size_t j=0;j<g;++j){
                    const std::size_t len=v.size()/g+(j<v.size()%g?1:0);
                    groups.emplace_back(v.begin()+std::ptrdiff_t(at),v.begin()+std::ptrdiff_t(at+len));at+=len;
                }
                return;
            }
            const std::size_t pages=(v.size()+M-1)/M;
            std::size_t slices=1;
            while(true){
                std::size_t p=1;for(std::size_t d=axis;d<N;++d)p*=slices;
                if(p>=pages)break;
                ++slices;
            }
            const std::size_t per=((pages+slices-1)/slices)*M;
            for(std::size_t j=0;j<v.size();j+=per){
                std::size_t end=std::min(v.size(),j+per);
                // A short tail joins the previous slice (no underfull node).
                if(v.size()-end<minChildren)end=v.size();
                std::vector<uint32_t> part(v.begin()+std::ptrdiff_t(j),v.begin()+std::ptrdiff_t(end));
                self(self,part,axis+1);
                if(end==v.size())break;
            }
        };
        rec(rec,items,0);
        return groups;
    }

public:
    std::size_t size()const noexcept{return index_.size();}
    bool empty()const noexcept{return index_.empty();}
    bool contains(const Id& id)const{return index_.contains(id);}
    std::size_t height()const{return root_==npos?0:levelOf(root_)+1;}
    void clear(){nodes_.clear();entries_.clear();freeNodes_.clear();freeEntries_.clear();index_.clear();root_=npos;}
    const Bounds* boundsOf(const Id& id)const{auto it=index_.find(id);return it==index_.end()?nullptr:&entries_[it->second].box;}

    void upsert(const Id& id,const Bounds& b){
        validate(b);
        erase(id);
        uint32_t e;
        if(!freeEntries_.empty()){e=freeEntries_.back();freeEntries_.pop_back();}
        else{e=uint32_t(entries_.size());entries_.emplace_back();}
        entries_[e]={id,b,npos};
        index_.emplace(id,e);
        insertEntry(e);
    }
    bool erase(const Id& id){
        auto it=index_.find(id);
        if(it==index_.end())return false;
        const uint32_t e=it->second,leaf=entries_[e].leaf;
        auto& kids=nodes_[leaf].kids;
        kids.erase(std::find(kids.begin(),kids.end(),e));
        entries_[e].leaf=npos;freeEntries_.push_back(e);index_.erase(it);
        condense(leaf);
        return true;
    }
    // Replaces the content. Items are taken in ascending id order.
    void bulkLoad(std::vector<std::pair<Id,Bounds>> items){
        clear();
        std::sort(items.begin(),items.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        for(std::size_t j=1;j<items.size();++j)if(!(items[j-1].first<items[j].first))throw std::invalid_argument("duplicate R-tree id");
        for(const auto& [id,b]:items){validate(b);index_.emplace(id,uint32_t(entries_.size()));entries_.push_back({id,b,npos});}
        if(entries_.empty())return;
        std::vector<uint32_t> level(entries_.size());
        for(uint32_t j=0;j<level.size();++j)level[j]=j;
        bool leaves=true;
        while(true){
            std::vector<uint32_t> next;
            for(auto& g:tile(level,leaves)){
                const uint32_t n=newNode(leaves,npos);
                nodes_[n].kids=g;
                for(uint32_t k:g)setParent(n,k);
                recompute(n);next.push_back(n);
            }
            leaves=false;
            if(next.size()==1){root_=next[0];break;}
            level=std::move(next);
        }
    }
    void query(const Bounds& b,std::vector<Id>& out)const{
        out.clear();
        if(root_==npos)return;
        std::vector<uint32_t> stack{root_};
        while(!stack.empty()){
            const Node& n=nodes_[stack.back()];stack.pop_back();
            if(!overlaps(n.box,b))continue;
            for(uint32_t k:n.kids){
                if(n.leaf){if(overlaps(entries_[k].box,b))out.push_back(entries_[k].id);}
                else stack.push_back(k);
            }
        }
        std::sort(out.begin(),out.end());
    }
    // Preorder walk: f(nodeIndex, box, leaf, kids) with kids = child node
    // indices or, in a leaf, entry indices (see entry()).
    template<class F> void visitNodes(F&& f)const{
        if(root_==npos)return;
        std::vector<uint32_t> stack{root_};
        while(!stack.empty()){
            const uint32_t i=stack.back();stack.pop_back();
            const Node& n=nodes_[i];
            f(i,n.box,n.leaf,n.kids);
            if(!n.leaf)for(std::size_t j=n.kids.size();j>0;--j)stack.push_back(n.kids[j-1]);
        }
    }
    const Entry& entry(uint32_t e)const{return entries_[e];}
    // Structural invariants: exact node boxes, fan-out limits, parent links,
    // equal leaf depth and a consistent id index.
    bool valid()const{
        if(root_==npos)return index_.empty();
        std::size_t leafDepth=npos,count=0;bool ok=true;
        auto rec=[&](auto&& self,uint32_t n,std::size_t depth)->void{
            const Node& node=nodes_[n];
            if(node.kids.empty()||node.kids.size()>M)ok=false;
            if(n!=root_&&node.kids.size()<minChildren)ok=false;
            if(node.kids.empty())return;
            Bounds b=boxOf(node,node.kids[0]);
            for(uint32_t k:node.kids){
                b=unite(b,boxOf(node,k));
                if(node.leaf){if(entries_[k].leaf!=n)ok=false;++count;
                    auto it=index_.find(entries_[k].id);if(it==index_.end()||it->second!=k)ok=false;}
                else{if(nodes_[k].parent!=n)ok=false;self(self,k,depth+1);}
            }
            if(b.min!=node.box.min||b.max!=node.box.max)ok=false;
            if(node.leaf){if(leafDepth==npos)leafDepth=depth;else if(leafDepth!=depth)ok=false;}
        };
        rec(rec,root_,0);
        return ok&&count==index_.size()&&nodes_[root_].parent==npos;
    }
};

} // namespace aiverse::spatial
