#pragma once
#include "BestFirstSearch.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <cstdlib>
#include <queue>
#include <tuple>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::spatial {

// Grid navigation (SPATIUM stage 45): integer Dijkstra fields, flow fields,
// A* and HPA* on 8-connected grids. All costs are integers and every tie is
// broken by cell index / neighbour order, so results are identical on every
// platform and the GPU twins (GpuGridNavigation.h) reproduce them bit for bit.
//
// Step rules (the classic RTS rules MapGrid uses): straight step 10, diagonal
// 14, multiplied by the cost of the cell entered (1..255, 0 = blocked); a
// diagonal step needs both orthogonal cells passable (no corner cutting).
// Neighbour order k: E, W, S(+y), N(-y), SE, SW, NE, NW.
inline constexpr uint32_t kGridInfinity=0xffffffffu;
inline constexpr std::array<int,8> kGridDx{1,-1,0,0,1,-1,1,-1};
inline constexpr std::array<int,8> kGridDy{0,0,1,-1,1,1,-1,-1};

// integerDijkstra (BestFirstSearch.h) runs every field below; owners with
// their own neighbourhood (MapGrid flow fields, planet faces) call it with
// their callbacks.

struct NavGrid {
    uint32_t width=0,height=0;
    std::vector<uint8_t> cost;   // per cell, 0 = blocked
    NavGrid()=default;
    NavGrid(uint32_t w,uint32_t h,uint8_t fill=1):width(w),height(h),cost(size_t(w)*h,fill){
        if(!w||!h||uint64_t(w)*h>0x7fffffffu)throw std::invalid_argument("invalid nav grid");
    }
    uint32_t cells()const{return width*height;}
    bool passable(int x,int y)const{return x>=0&&y>=0&&uint32_t(x)<width&&uint32_t(y)<height&&cost[size_t(y)*width+uint32_t(x)]!=0;}
    // Step u -> neighbour k: target cell (or -1) and cost.
    int32_t step(uint32_t u,int k,uint32_t& c)const{
        const int x=int(u%width),y=int(u/width),nx=x+kGridDx[size_t(k)],ny=y+kGridDy[size_t(k)];
        if(!passable(nx,ny))return -1;
        if(k>=4&&(!passable(nx,y)||!passable(x,ny)))return -1;
        const uint32_t v=uint32_t(ny)*width+uint32_t(nx);
        c=(k>=4?14u:10u)*cost[v];
        return int32_t(v);
    }
};

// Integration field: value[x] = cost of the cheapest path from x into any
// goal (goal cells 0, unreachable kGridInfinity). Reverse Dijkstra: entering
// u from v costs step(v->u).
inline std::vector<uint32_t> gridIntegrationField(const NavGrid& g,const std::vector<uint32_t>& goals){
    std::vector<uint32_t> value(g.cells(),kGridInfinity);
    std::vector<std::pair<uint32_t,uint32_t>> seeds;
    for(uint32_t s:goals)if(s<g.cells()&&g.cost[s])seeds.push_back({s,0});
    integerDijkstra<uint32_t>(value,seeds,[&](uint32_t u,auto&& visit){
        // Every legal move v->u is the mirror of a legal move u->v (the
        // corner rule is symmetric); it costs the step into u.
        for(int k=0;k<8;++k){
            uint32_t c=0;const int32_t v=g.step(u,k,c);
            if(v>=0)visit(uint32_t(v),(k>=4?14u:10u)*g.cost[u]);
        }
    });
    return value;
}
// Flow directions: the neighbour k minimising value[n] + step(x->n) (lowest
// k on ties); -1 for goals, blocked and unreachable cells.
inline std::vector<int8_t> gridFlowDirections(const NavGrid& g,const std::vector<uint32_t>& value){
    std::vector<int8_t> dir(g.cells(),-1);
    for(uint32_t x=0;x<g.cells();++x){
        if(!g.cost[x]||value[x]==0||value[x]==kGridInfinity)continue;
        uint64_t best=~0ull;
        for(int k=0;k<8;++k){
            uint32_t c=0;const int32_t n=g.step(x,k,c);
            if(n<0||value[size_t(n)]==kGridInfinity)continue;
            const uint64_t t=uint64_t(value[size_t(n)])+c;
            if(t<best){best=t;dir[x]=int8_t(k);}
        }
    }
    return dir;
}
inline uint32_t gridOctile(const NavGrid& g,uint32_t a,uint32_t b){
    const uint32_t dx=uint32_t(std::abs(int(a%g.width)-int(b%g.width))),dy=uint32_t(std::abs(int(a/g.width)-int(b/g.width)));
    return 10*std::max(dx,dy)+4*std::min(dx,dy);
}
struct GridPath {std::vector<uint32_t> cells;uint32_t cost=kGridInfinity;bool found()const{return cost!=kGridInfinity;}};
// A* with the octile heuristic (admissible: every cell costs >= 1), optional
// region filter (cells outside are walls). Ties: lowest f, then lowest g
// reversed (deeper first), then cell index.
inline GridPath gridAStar(const NavGrid& g,uint32_t start,uint32_t goal,const std::function<bool(uint32_t)>& allowed={}){
    GridPath out;
    if(start>=g.cells()||goal>=g.cells()||!g.cost[start]||!g.cost[goal])return out;
    if(allowed&&(!allowed(start)||!allowed(goal)))return out;
    std::vector<uint32_t> gs(g.cells(),kGridInfinity),parent(g.cells(),kGridInfinity);
    using QE=std::tuple<uint32_t,uint32_t,uint32_t>;   // f, ~g, cell
    std::priority_queue<QE,std::vector<QE>,std::greater<QE>> q;
    gs[start]=0;q.push({gridOctile(g,start,goal),~0u,start});
    while(!q.empty()){
        const auto [f,ng,u]=q.top();q.pop();
        if(~ng!=gs[u])continue;
        if(u==goal)break;
        for(int k=0;k<8;++k){
            uint32_t c=0;const int32_t v=g.step(u,k,c);
            if(v<0||(allowed&&!allowed(uint32_t(v))))continue;
            const uint32_t nd=gs[u]+c;
            if(nd<gs[size_t(v)]){gs[size_t(v)]=nd;parent[size_t(v)]=u;q.push({nd+gridOctile(g,uint32_t(v),goal),~nd,uint32_t(v)});}
        }
    }
    if(gs[goal]==kGridInfinity)return out;
    out.cost=gs[goal];
    for(uint32_t c=goal;c!=kGridInfinity;c=parent[c])out.cells.push_back(c);
    std::reverse(out.cells.begin(),out.cells.end());
    return out;
}
// Cost of walking a cell path with the step rules; kGridInfinity if a step is illegal.
inline uint32_t gridPathCost(const NavGrid& g,const std::vector<uint32_t>& cells){
    if(cells.empty())return kGridInfinity;
    uint64_t sum=0;
    for(size_t i=1;i<cells.size();++i){
        bool ok=false;
        for(int k=0;k<8&&!ok;++k){uint32_t c=0;if(g.step(cells[i-1],k,c)==int32_t(cells[i])){sum+=c;ok=true;}}
        if(!ok)return kGridInfinity;
    }
    return uint32_t(std::min<uint64_t>(sum,kGridInfinity-1));
}

// Hierarchical A* (HPA*, Botea et al.). Clusters are K x K tiles. Along each
// cluster border, every maximal run of cell pairs that are passable on both
// sides yields one entrance (the middle pair; runs of >= 6 yield both ends),
// so connectivity is preserved exactly. Abstract nodes are entrance cells;
// intra-cluster edges hold Dijkstra distances inside the cluster (the table
// the GPU twin builds), inter-cluster edges the crossing step. A query links
// start and goal into their clusters, searches the abstract graph and refines
// every abstract edge with A* restricted to one cluster. The path is legal and
// connects whenever A* would; its cost is near-optimal (exact inside a cluster).
class GridHpa {
public:
    struct Node {uint32_t cell=0,cluster=0;};
    struct Edge {uint32_t to=0,cost=0;bool inter=false;};
private:
    const NavGrid* g_=nullptr;
    uint32_t k_=16,cx_=0,cy_=0;
    std::vector<Node> nodes_;
    std::vector<std::vector<uint32_t>> clusterNodes_;
    std::vector<std::vector<Edge>> edges_;
    uint32_t clusterOf(uint32_t cell)const{return (cell/g_->width/k_)*cx_+(cell%g_->width)/k_;}
    uint32_t addNode(uint32_t cell){
        const uint32_t c=clusterOf(cell);
        for(uint32_t n:clusterNodes_[c])if(nodes_[n].cell==cell)return n;
        nodes_.push_back({cell,c});edges_.emplace_back();clusterNodes_[c].push_back(uint32_t(nodes_.size()-1));
        return uint32_t(nodes_.size()-1);
    }
    void link(uint32_t a,uint32_t b,uint32_t costAB,uint32_t costBA,bool inter){
        edges_[a].push_back({b,costAB,inter});edges_[b].push_back({a,costBA,inter});
    }
public:
    // Distances inside one cluster from `source` (cells outside are walls),
    // forward costs (source -> cell). Shared with the GPU table build.
    std::vector<uint32_t> clusterField(uint32_t source)const{
        std::vector<uint32_t> value(g_->cells(),kGridInfinity);
        const uint32_t c=clusterOf(source);
        std::vector<std::pair<uint32_t,uint32_t>> seeds{{source,0}};
        integerDijkstra<uint32_t>(value,seeds,[&](uint32_t u,auto&& visit){
            for(int k=0;k<8;++k){uint32_t cost;const int32_t v=g_->step(u,k,cost);if(v>=0&&clusterOf(uint32_t(v))==c)visit(uint32_t(v),cost);}
        });
        return value;
    }
    uint32_t clusterSize()const{return k_;}
    uint32_t clustersX()const{return cx_;}
    uint32_t clustersY()const{return cy_;}
    uint32_t clusterOfCell(uint32_t cell)const{return clusterOf(cell);}
    const std::vector<Node>& nodes()const{return nodes_;}
    const std::vector<std::vector<uint32_t>>& clusterNodes()const{return clusterNodes_;}
    const std::vector<std::vector<Edge>>& edges()const{return edges_;}

    void build(const NavGrid& g,uint32_t clusterSize=16,bool intraEdges=true){
        if(clusterSize<2)throw std::invalid_argument("HPA cluster size");
        g_=&g;k_=clusterSize;cx_=(g.width+k_-1)/k_;cy_=(g.height+k_-1)/k_;
        nodes_.clear();edges_.clear();clusterNodes_.assign(size_t(cx_)*cy_,{});
        auto open=[&](uint32_t x,uint32_t y){return g.cost[size_t(y)*g.width+x]!=0;};
        auto entrance=[&](uint32_t a,uint32_t b){   // a, b adjacent across a border
            const uint32_t na=addNode(a),nb=addNode(b);
            link(na,nb,10u*g.cost[b],10u*g.cost[a],true);
        };
        auto runs=[&](auto pairAt,uint32_t len){
            uint32_t i=0;
            while(i<len){
                if(!pairAt(i).first){++i;continue;}
                uint32_t j=i;while(j<len&&pairAt(j).first)++j;
                const uint32_t n=j-i;
                if(n>=6){entrance(pairAt(i).second[0],pairAt(i).second[1]);entrance(pairAt(j-1).second[0],pairAt(j-1).second[1]);}
                else{const uint32_t m=i+n/2;entrance(pairAt(m).second[0],pairAt(m).second[1]);}
                i=j;
            }
        };
        for(uint32_t by=0;by<cy_;++by)for(uint32_t bx=0;bx<cx_;++bx){
            const uint32_t x0=bx*k_,y0=by*k_,x1=std::min(g.width,x0+k_),y1=std::min(g.height,y0+k_);
            if(x1<g.width){   // east border
                runs([&](uint32_t i){const uint32_t y=y0+i;return std::pair<bool,std::array<uint32_t,2>>{open(x1-1,y)&&open(x1,y),{y*g.width+x1-1,y*g.width+x1}};},y1-y0);
            }
            if(y1<g.height){  // south border
                runs([&](uint32_t i){const uint32_t x=x0+i;return std::pair<bool,std::array<uint32_t,2>>{open(x,y1-1)&&open(x,y1),{(y1-1)*g.width+x,y1*g.width+x}};},x1-x0);
            }
        }
        for(auto& list:clusterNodes_)std::sort(list.begin(),list.end(),[&](uint32_t a,uint32_t b){return nodes_[a].cell<nodes_[b].cell;});
        if(!intraEdges)return;
        for(const auto& list:clusterNodes_){
            for(uint32_t a:list){
                const auto field=clusterField(nodes_[a].cell);
                for(uint32_t b:list)if(b!=a&&field[nodes_[b].cell]!=kGridInfinity)edges_[a].push_back({b,field[nodes_[b].cell],false});
            }
        }
    }
    // Intra-cluster table for cluster c: row-major |nodes|^2 (source, target), as built.
    std::vector<uint32_t> intraTable(uint32_t c)const{
        const auto& list=clusterNodes_[c];
        std::vector<uint32_t> t(list.size()*list.size(),kGridInfinity);
        for(size_t a=0;a<list.size();++a){
            t[a*list.size()+a]=0;
            for(const auto& e:edges_[list[a]])if(!e.inter){
                const auto it=std::find(list.begin(),list.end(),e.to);
                t[a*list.size()+size_t(it-list.begin())]=e.cost;
            }
        }
        return t;
    }
    // Replace the intra-cluster edges by a table (e.g. from the GPU build).
    void setIntraTable(uint32_t c,const std::vector<uint32_t>& t){
        const auto& list=clusterNodes_[c];
        if(t.size()!=list.size()*list.size())throw std::invalid_argument("HPA table size");
        for(uint32_t a:list)edges_[a].erase(std::remove_if(edges_[a].begin(),edges_[a].end(),[](const Edge& e){return !e.inter;}),edges_[a].end());
        for(size_t a=0;a<list.size();++a)for(size_t b=0;b<list.size();++b)
            if(a!=b&&t[a*list.size()+b]!=kGridInfinity)edges_[list[a]].push_back({list[b],t[a*list.size()+b],false});
    }
    GridPath find(uint32_t start,uint32_t goal)const{
        GridPath out;
        if(!g_||start>=g_->cells()||goal>=g_->cells()||!g_->cost[start]||!g_->cost[goal])return out;
        const uint32_t cs=clusterOf(start),cg=clusterOf(goal);
        auto inCluster=[&](uint32_t c){return [this,c](uint32_t cell){return clusterOf(cell)==c;};};
        if(cs==cg){auto p=gridAStar(*g_,start,goal,inCluster(cs));if(p.found())return p;}
        // Abstract Dijkstra/A* over nodes plus the two temporary endpoints.
        const uint32_t N=uint32_t(nodes_.size()),S=N,G=N+1;
        std::vector<std::vector<Edge>> extra(N+2);
        const auto fs=clusterField(start);
        for(uint32_t n:clusterNodes_[cs])if(fs[nodes_[n].cell]!=kGridInfinity)extra[S].push_back({n,fs[nodes_[n].cell],false});
        if(nodes_.size())for(uint32_t n:clusterNodes_[cg]){
            const auto fn=clusterField(nodes_[n].cell);
            if(fn[goal]!=kGridInfinity)extra[n].push_back({G,fn[goal],false});
        }
        auto cellOf=[&](uint32_t n){return n==S?start:n==G?goal:nodes_[n].cell;};
        std::vector<uint32_t> dist(N+2,kGridInfinity),parent(N+2,kGridInfinity);
        using QE=std::tuple<uint32_t,uint32_t,uint32_t>;
        std::priority_queue<QE,std::vector<QE>,std::greater<QE>> q;
        dist[S]=0;q.push({gridOctile(*g_,start,goal),0,S});
        while(!q.empty()){
            const auto [f,d,u]=q.top();q.pop();
            if(d!=dist[u])continue;
            if(u==G)break;
            auto relax=[&](const Edge& e){
                const uint32_t nd=d+e.cost;
                if(nd<dist[e.to]){dist[e.to]=nd;parent[e.to]=u;q.push({nd+gridOctile(*g_,cellOf(e.to),goal),nd,e.to});}
            };
            if(u<N)for(const auto& e:edges_[u])relax(e);
            for(const auto& e:extra[u])relax(e);
        }
        if(dist[G]==kGridInfinity)return out;
        std::vector<uint32_t> chain;
        for(uint32_t n=G;n!=kGridInfinity;n=parent[n])chain.push_back(n);
        std::reverse(chain.begin(),chain.end());
        out.cells.push_back(start);
        for(size_t i=1;i<chain.size();++i){
            const uint32_t a=cellOf(chain[i-1]),b=cellOf(chain[i]);
            if(a==b)continue;
            const auto seg=clusterOf(a)==clusterOf(b)?gridAStar(*g_,a,b,inCluster(clusterOf(a))):gridAStar(*g_,a,b,[&](uint32_t c){return c==a||c==b;});
            if(!seg.found())return GridPath{};
            out.cells.insert(out.cells.end(),seg.cells.begin()+1,seg.cells.end());
        }
        out.cost=gridPathCost(*g_,out.cells);
        return out;
    }
};

} // namespace aiverse::spatial
