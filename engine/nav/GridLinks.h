#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::nav {

// Off-mesh links for every NAV search (NAV stage 2): jumps, drops, ladders,
// doors, teleports as extra directed edges between two nodes (grid cells or
// graph nodes) with an integer cost. A link may be one-way or two-way and is
// switched on and off at runtime; a disabled link, or one whose end cell is
// blocked, is never used.
//
// Directed edges: link i gives edge "from -> to", then (two-way) "to -> from",
// numbered in link order; out/in lists are sorted by (cell, edge) so every
// search visits them in one fixed order, after the 8 grid steps.
//
// Heuristics: a straight-line bound is not admissible once a teleport can
// shortcut it. LinkHeuristic computes the exact shortest distance in the
// relaxed graph "free movement with the base metric + every link edge"
// (Dijkstra over the edges, O(E^2) once per query), so
//   h(v) = min(base(v, t), min_e base(v, from_e) + W_e)
// is admissible and consistent for every subset of the links (disabled links
// are kept in the bound, so switching links never breaks an incremental
// search). With no links it is the base metric itself.
inline constexpr uint32_t kLinkInfinity=0xffffffffu;
inline uint32_t linkSatAdd(uint32_t a,uint32_t b){const uint64_t s=uint64_t(a)+b;return s>=kLinkInfinity?kLinkInfinity:uint32_t(s);}

struct GridLink {
    uint32_t from=0,to=0;
    uint32_t cost=10;            // >= 1 (the grid's straight step is 10 x cell cost)
    bool bidirectional=false;
    bool enabled=true;
    uint32_t ticks=1;            // traversal time for time-expanded searches (multi-agent), >= 1
};
struct GridLinkEdge {uint32_t from=0,to=0,cost=0,link=0;bool reverse=false;};

class GridLinks {
    uint32_t nodes_=0;
    std::vector<GridLink> links_;
    std::vector<GridLinkEdge> edges_;
    std::vector<std::pair<uint32_t,uint32_t>> out_,in_;   // (cell, edge)
public:
    static constexpr size_t kMaxLinks=65536;
    GridLinks()=default;
    GridLinks(uint32_t nodes,std::vector<GridLink> links):nodes_(nodes),links_(std::move(links)){
        if(links_.size()>kMaxLinks)throw std::invalid_argument("NAV: too many off-mesh links");
        for(uint32_t i=0;i<links_.size();++i){
            const GridLink& l=links_[i];
            if(l.from>=nodes||l.to>=nodes||l.from==l.to||!l.cost||l.cost>=kLinkInfinity/4||!l.ticks)
                throw std::invalid_argument("NAV: invalid off-mesh link");
            edges_.push_back({l.from,l.to,l.cost,i,false});
            if(l.bidirectional)edges_.push_back({l.to,l.from,l.cost,i,true});
        }
        for(uint32_t e=0;e<edges_.size();++e){out_.push_back({edges_[e].from,e});in_.push_back({edges_[e].to,e});}
        std::sort(out_.begin(),out_.end());std::sort(in_.begin(),in_.end());
    }
    uint32_t nodes()const{return nodes_;}
    bool empty()const{return edges_.empty();}
    size_t linkCount()const{return links_.size();}
    size_t edgeCount()const{return edges_.size();}
    const GridLink& link(uint32_t i)const{return links_[i];}
    const std::vector<GridLink>& links()const{return links_;}
    const GridLinkEdge& edge(uint32_t e)const{return edges_[e];}
    const std::vector<GridLinkEdge>& edges()const{return edges_;}
    bool enabled(uint32_t e)const{return links_[edges_[e].link].enabled;}
    uint32_t ticks(uint32_t e)const{return links_[edges_[e].link].ticks;}
    void setEnabled(uint32_t link,bool on){if(link<links_.size())links_[link].enabled=on;}
    // Edges leaving u / entering v in (cell, edge) order (disabled ones included: check enabled()).
    template<class F> void forOut(uint32_t u,F&& f)const{
        for(auto it=std::lower_bound(out_.begin(),out_.end(),std::pair<uint32_t,uint32_t>{u,0});it!=out_.end()&&it->first==u;++it)f(it->second);
    }
    template<class F> void forIn(uint32_t v,F&& f)const{
        for(auto it=std::lower_bound(in_.begin(),in_.end(),std::pair<uint32_t,uint32_t>{v,0});it!=in_.end()&&it->first==v;++it)f(it->second);
    }
    bool hasOut(uint32_t u)const{
        auto it=std::lower_bound(out_.begin(),out_.end(),std::pair<uint32_t,uint32_t>{u,0});
        return it!=out_.end()&&it->first==u;
    }
    // The edge a search takes from u to v (enabled, cheapest, lowest index; kLinkInfinity: none).
    template<class Usable> uint32_t edgeBetween(uint32_t u,uint32_t v,Usable&& usable)const{
        uint32_t best=kLinkInfinity;
        forOut(u,[&](uint32_t e){if(edges_[e].to==v&&usable(e)&&(best==kLinkInfinity||edges_[e].cost<edges_[best].cost))best=e;});
        return best;
    }
    // GPU section (appended to a kernel's cost buffer at some base):
    // [0] E, then E x (from, to, cost, edge | disabled << 31) sorted by (from, edge),
    // then E x (to, from, cost, edge | disabled << 31) sorted by (to, edge),
    // then E x (from, to, cost, link) in edge order (heuristic, planners).
    std::vector<uint32_t> gpuSection()const{
        std::vector<uint32_t> s{uint32_t(edges_.size())};
        auto flag=[&](uint32_t e){return e|(links_[edges_[e].link].enabled?0u:0x80000000u);};
        for(auto [c,e]:out_){s.push_back(edges_[e].from);s.push_back(edges_[e].to);s.push_back(edges_[e].cost);s.push_back(flag(e));}
        for(auto [c,e]:in_){s.push_back(edges_[e].to);s.push_back(edges_[e].from);s.push_back(edges_[e].cost);s.push_back(flag(e));}
        for(const auto& e:edges_){s.push_back(e.from);s.push_back(e.to);s.push_back(e.cost);s.push_back(e.link);}
        return s;
    }
};

// Admissible, consistent bound with links (see above). Target mode bounds the
// cost v -> t, source mode the cost s -> v. base(a, b) must be a symmetric
// lower bound of the cost between two nodes without links.
class LinkHeuristic {
    std::vector<uint32_t> anchor_,weight_;
    uint32_t point_=0;
    bool source_=false;
public:
    template<class Base> void target(const GridLinks* links,uint32_t t,Base&& base){solve(links,t,false,base);}
    template<class Base> void source(const GridLinks* links,uint32_t s,Base&& base){solve(links,s,true,base);}
    template<class Base> uint32_t operator()(uint32_t v,Base&& base)const{
        uint32_t h=uint32_t(base(v,point_));
        for(size_t e=0;e<anchor_.size();++e)h=std::min(h,linkSatAdd(uint32_t(base(v,anchor_[e])),weight_[e]));
        return h;
    }
    const std::vector<uint32_t>& weights()const{return weight_;}
    uint32_t point()const{return point_;}
private:
    template<class Base> void solve(const GridLinks* links,uint32_t p,bool source,Base&& base){
        point_=p;source_=source;anchor_.clear();weight_.clear();
        if(!links||links->empty())return;
        const auto& E=links->edges();
        const size_t n=E.size();
        weight_.assign(n,kLinkInfinity);
        for(size_t e=0;e<n;++e){
            anchor_.push_back(source?E[e].to:E[e].from);
            weight_[e]=source?linkSatAdd(uint32_t(base(p,E[e].from)),E[e].cost):linkSatAdd(E[e].cost,uint32_t(base(E[e].to,p)));
        }
        std::vector<uint8_t> done(n,0);
        for(size_t it=0;it<n;++it){
            size_t u=n;
            for(size_t e=0;e<n;++e)if(!done[e]&&(u==n||weight_[e]<weight_[u]))u=e;
            if(u==n||weight_[u]==kLinkInfinity)break;
            done[u]=1;
            for(size_t f=0;f<n;++f){
                if(done[f])continue;
                // target: W_f <= c_f + base(to_f, from_u) + W_u ; source: V_f <= V_u + base(to_u, from_f) + c_f
                const uint32_t c=source?linkSatAdd(linkSatAdd(weight_[u],uint32_t(base(E[u].to,E[f].from))),E[f].cost)
                                       :linkSatAdd(linkSatAdd(E[f].cost,uint32_t(base(E[f].to,E[u].from))),weight_[u]);
                if(c<weight_[f])weight_[f]=c;
            }
        }
    }
};

// Generic graphs (GraphSearch.h contract: size(), passable(n), neighbors(n, out)):
// the graph's own edges, then the enabled links leaving the node. Every graph
// search, flow field, hierarchy and the GPU graph twin take links this way.
template<class Graph> struct GraphWithLinks {
    const Graph& graph;
    const GridLinks& links;
    size_t size()const{return graph.size();}
    bool passable(uint32_t n)const{return graph.passable(n);}
    template<class Edges> void neighbors(uint32_t n,Edges& out)const{
        graph.neighbors(n,out);
        if(!graph.passable(n))return;
        links.forOut(n,[&](uint32_t e){
            const auto& x=links.edge(e);
            if(links.enabled(e)&&graph.passable(x.to))out.push_back({x.to,x.cost});
        });
    }
};
template<class Graph> GraphWithLinks<Graph> withLinks(const Graph& g,const GridLinks& links){return {g,links};}

} // namespace aiverse::nav
