#pragma once
#include "BestFirstSearch.h"
#include "GridPathfinding.h"
#include <cstdint>
#include <tuple>
#include <vector>

namespace aiverse::nav {

// Incremental replanning on NavGrid (SPATIUM stage 46): LPA* (Koenig,
// Likhachev, Furcy 2004) and D* Lite (Koenig & Likhachev 2002). After cells
// change cost (0 = blocked) only the affected part of the search is repaired;
// the resulting cost always equals a fresh gridAStar.
//
// One core, two modes:
//  - GridLpaStar: fixed start and goal, g = cost start -> cell (forward).
//  - GridDStarLite: g = cost cell -> goal (searched from the goal); the start
//    may move (moveStart adds the key modifier km), the classic robot loop.
// The open list is a SearchFrontier with lazy deletion: an entry is live when
// the cell is open and the entry key equals the cell's stored key; keys are
// (k1, k2, cell) so ties are deterministic. All integer; the GPU twin
// (GpuGridPathQueries.h) keeps one planner per thread with the same steps.
//
// Off-mesh links (GridLinks.h, copied into the planner): link edges join the
// 8 steps in every rhs, every neighbour update and the path walk (after the
// steps, in edge order); setLinkEnabled switches one at runtime and repairs
// like a cell change. The bound is LinkHeuristic over octile (LPA*: target =
// goal; D* Lite: source = the robot's cell; km grows by the relaxed distance
// old -> new start), admissible for every on/off state of the links.
class GridIncrementalPlanner {
public:
    struct Stats {uint32_t expanded=0,updated=0;};
private:
    using QE=std::tuple<uint32_t,uint32_t,uint32_t>;
    NavGrid* g_=nullptr;
    bool forward_=true;          // LPA*: root = start; D* Lite: root = goal
    uint32_t root_=0,target_=0,km_=0;
    std::vector<uint32_t> gv_,rhs_,k1_,k2_;
    std::vector<uint8_t> inOpen_;
    SearchFrontier<QE> open_;
    Stats stats_;
    GridLinks links_;
    bool hasLinks_=false;
    LinkHeuristic lh_;
    mutable std::vector<uint32_t> via_;
    static uint32_t sat(uint64_t v){return v>=kGridInfinity?kGridInfinity:uint32_t(v);}
    uint32_t oct(uint32_t a,uint32_t b)const{return gridOctile(*g_,a,b);}
    uint32_t h(uint32_t s)const{
        if(!hasLinks_)return gridOctile(*g_,s,target_);
        return lh_(s,[&](uint32_t a,uint32_t b){return oct(a,b);});
    }
    void solveBound(){
        if(!hasLinks_)return;
        auto base=[&](uint32_t a,uint32_t b){return oct(a,b);};
        if(forward_)lh_.target(&links_,target_,base);else lh_.source(&links_,target_,base);
    }
    // Link edges into s (forward: predecessors) or out of s (backward: successors): f(edge, other end).
    template<class F> void linkRhs(uint32_t s,F&& f)const{
        if(!hasLinks_)return;
        if(forward_)links_.forIn(s,[&](uint32_t e){const auto& l=links_.edge(e);if(links_.enabled(e)&&g_->cost[l.from])f(e,l.from);});
        else links_.forOut(s,[&](uint32_t e){const auto& l=links_.edge(e);if(links_.enabled(e)&&g_->cost[l.to])f(e,l.to);});
    }
    // Vertices whose rhs reads g(s) through a link (forward: link targets of s; backward: link sources).
    template<class F> void linkDependents(uint32_t s,F&& f)const{
        if(!hasLinks_)return;
        if(forward_)links_.forOut(s,[&](uint32_t e){f(links_.edge(e).to);});
        else links_.forIn(s,[&](uint32_t e){f(links_.edge(e).from);});
    }
    std::pair<uint32_t,uint32_t> key(uint32_t s)const{
        const uint32_t m=std::min(gv_[s],rhs_[s]);
        if(m==kGridInfinity)return {kGridInfinity,kGridInfinity};
        return {sat(uint64_t(m)+h(s)+km_),m};
    }
    void setOpen(uint32_t s){
        const auto k=key(s);k1_[s]=k.first;k2_[s]=k.second;inOpen_[s]=1;open_.push({k.first,k.second,s});
    }
    void updateVertex(uint32_t s){
        ++stats_.updated;
        if(s!=root_){
            uint32_t best=kGridInfinity;
            if(g_->cost[s])for(int k=0;k<8;++k){
                uint32_t c=0;const int32_t n=g_->step(s,k,c);
                if(n<0||gv_[size_t(n)]==kGridInfinity)continue;
                // forward: path n -> s costs the step into s; backward: s -> n costs the step into n
                const uint32_t w=forward_?(k>=4?14u:10u)*g_->cost[s]:c;
                best=std::min(best,sat(uint64_t(gv_[size_t(n)])+w));
            }
            if(g_->cost[s])linkRhs(s,[&](uint32_t e,uint32_t n){
                if(gv_[n]!=kGridInfinity)best=std::min(best,sat(uint64_t(gv_[n])+links_.edge(e).cost));
            });
            rhs_[s]=best;
        }
        if(gv_[s]!=rhs_[s])setOpen(s);else inOpen_[s]=0;
    }
    bool live(const QE& e)const{const uint32_t s=std::get<2>(e);return inOpen_[s]&&k1_[s]==std::get<0>(e)&&k2_[s]==std::get<1>(e);}
    void clean(){while(!open_.empty()&&!live(open_.top()))open_.pop();}
    void neighbours(uint32_t s,uint32_t (&out)[8],int& n)const{
        n=0;
        const int x=int(s%g_->width),y=int(s/g_->width);
        for(int k=0;k<8;++k){
            const int nx=x+kGridDx[size_t(k)],ny=y+kGridDy[size_t(k)];
            if(nx<0||ny<0||uint32_t(nx)>=g_->width||uint32_t(ny)>=g_->height)continue;
            out[n++]=uint32_t(ny)*g_->width+uint32_t(nx);
        }
    }
public:
    // grid is referenced (not copied); change cells through setCell. links are copied.
    void reset(NavGrid& grid,uint32_t start,uint32_t goal,bool lpa,const GridLinks* links=nullptr){
        if(start>=grid.cells()||goal>=grid.cells())throw std::invalid_argument("incremental planner endpoints");
        g_=&grid;forward_=lpa;root_=lpa?start:goal;target_=lpa?goal:start;km_=0;
        hasLinks_=links&&!links->empty();links_=hasLinks_?*links:GridLinks{};via_.clear();
        solveBound();
        const uint32_t n=grid.cells();
        gv_.assign(n,kGridInfinity);rhs_.assign(n,kGridInfinity);k1_.assign(n,0);k2_.assign(n,0);inOpen_.assign(n,0);
        open_.clear();stats_={};
        rhs_[root_]=grid.cost[root_]?0u:kGridInfinity;
        if(rhs_[root_]==0)setOpen(root_);
    }
    // Repairs the search until the target is consistent (or maxExpanded pops,
    // 0 = unbounded). Returns the target cost (kGridInfinity: unreachable).
    uint32_t compute(uint32_t maxExpanded=0){
        uint32_t pops=0;
        for(;;){
            clean();
            const auto kt=key(target_);
            if(open_.empty())break;
            const QE top=open_.top();
            if(!(std::make_pair(std::get<0>(top),std::get<1>(top))<kt)&&rhs_[target_]==gv_[target_])break;
            if(maxExpanded&&pops>=maxExpanded)break;
            ++pops;++stats_.expanded;
            open_.pop();
            const uint32_t u=std::get<2>(top);
            const auto kn=key(u);
            if(std::make_pair(std::get<0>(top),std::get<1>(top))<kn){setOpen(u);continue;}
            uint32_t nb[8];int n=0;neighbours(u,nb,n);
            if(gv_[u]>rhs_[u]){
                gv_[u]=rhs_[u];inOpen_[u]=0;
                for(int i=0;i<n;++i)updateVertex(nb[i]);
                linkDependents(u,[&](uint32_t d){updateVertex(d);});
            }else{
                gv_[u]=kGridInfinity;
                updateVertex(u);
                for(int i=0;i<n;++i)updateVertex(nb[i]);
                linkDependents(u,[&](uint32_t d){updateVertex(d);});
            }
        }
        return gv_[target_]==rhs_[target_]?gv_[target_]:kGridInfinity;
    }
    // Changes one cell's cost (0 = blocked) and marks every vertex whose edges
    // depend on it: the cell and its 8 neighbours (diagonals around a cell use
    // it as a corner).
    void setCell(uint32_t cell,uint8_t cost){
        if(cell>=g_->cells()||g_->cost[cell]==cost)return;
        g_->cost[cell]=cost;
        if(cell==root_)rhs_[root_]=cost?0u:kGridInfinity;
        uint32_t nb[8];int n=0;neighbours(cell,nb,n);
        updateVertex(cell);
        for(int i=0;i<n;++i)updateVertex(nb[i]);
        if(hasLinks_){   // links through the cell open or close with it
            links_.forOut(cell,[&](uint32_t e){updateVertex(links_.edge(e).to);});
            links_.forIn(cell,[&](uint32_t e){updateVertex(links_.edge(e).from);});
        }
    }
    // Switches off-mesh link `link` (index in the GridLinks given to reset) and repairs its ends.
    void setLinkEnabled(uint32_t link,bool on){
        if(!hasLinks_||link>=links_.linkCount()||links_.link(link).enabled==on)return;
        links_.setEnabled(link,on);
        for(uint32_t e=0;e<links_.edgeCount();++e)if(links_.edge(e).link==link){updateVertex(links_.edge(e).from);updateVertex(links_.edge(e).to);}
    }
    const GridLinks* links()const{return hasLinks_?&links_:nullptr;}
    // D* Lite only: the robot moved to `start` (the heuristic origin).
    void moveStart(uint32_t start){
        if(forward_||start>=g_->cells())throw std::invalid_argument("moveStart is for D* Lite");
        km_=sat(uint64_t(km_)+(hasLinks_?h(start):gridOctile(*g_,target_,start)));   // relaxed distance old -> new start
        target_=start;
        solveBound();
    }
    // Path root .. target for D* Lite (start .. goal by following the lowest
    // c + g, lowest neighbour index k on ties), or reconstructed backwards
    // from the goal for LPA*. Empty when the target is unreachable.
    // With links, pathViaLink() then holds per path cell the link index + 1 it was entered over (else 0).
    std::vector<uint32_t> path()const{
        std::vector<uint32_t> out;
        via_.clear();
        if(gv_[target_]==kGridInfinity||gv_[target_]!=rhs_[target_])return out;
        uint32_t s=target_;out.push_back(s);
        std::vector<uint32_t> via{0};
        while(s!=root_&&out.size()<=g_->cells()){
            uint32_t best=kGridInfinity,next=kGridInfinity,link=0;
            for(int k=0;k<8;++k){
                uint32_t c=0;const int32_t n=g_->step(s,k,c);
                if(n<0||gv_[size_t(n)]==kGridInfinity)continue;
                const uint32_t w=forward_?(k>=4?14u:10u)*g_->cost[s]:c;
                const uint32_t t=sat(uint64_t(gv_[size_t(n)])+w);
                if(t<best){best=t;next=uint32_t(n);}
            }
            if(g_->cost[s])linkRhs(s,[&](uint32_t e,uint32_t n){
                if(gv_[n]==kGridInfinity)return;
                const uint32_t t=sat(uint64_t(gv_[n])+links_.edge(e).cost);
                if(t<best){best=t;next=n;link=links_.edge(e).link+1;}
            });
            if(next==kGridInfinity)return {};
            if(forward_)via.back()=link;   // forward: s was entered over the link from next
            s=next;out.push_back(s);
            via.push_back(forward_?0:link);
        }
        if(forward_){std::reverse(out.begin(),out.end());std::reverse(via.begin(),via.end());}
        if(hasLinks_)via_=via;
        return out;
    }
    const std::vector<uint32_t>& pathViaLink()const{return via_;}
    uint32_t g(uint32_t s)const{return gv_[s];}
    uint32_t rhs(uint32_t s)const{return rhs_[s];}
    uint32_t km()const{return km_;}
    uint32_t root()const{return root_;}
    uint32_t target()const{return target_;}
    const Stats& stats()const{return stats_;}
    const std::vector<uint32_t>& gValues()const{return gv_;}
    const std::vector<uint32_t>& rhsValues()const{return rhs_;}
};

class GridLpaStar : public GridIncrementalPlanner {
public:
    void reset(NavGrid& grid,uint32_t start,uint32_t goal,const GridLinks* links=nullptr){GridIncrementalPlanner::reset(grid,start,goal,true,links);}
};
class GridDStarLite : public GridIncrementalPlanner {
public:
    void reset(NavGrid& grid,uint32_t start,uint32_t goal,const GridLinks* links=nullptr){GridIncrementalPlanner::reset(grid,start,goal,false,links);}
};

} // namespace aiverse::nav
