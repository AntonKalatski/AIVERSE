#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace aiverse::spatial {

// Shared best-first search engine (SPATIUM stage 45): the one Dijkstra / A* /
// uniform-cost loop behind every path search in the engine (grid A*, HPA*
// abstract graphs, planet cells, navmesh polygons, road graphs, tactics and
// volume grids, scripted grid paths, graph flow fields).
//
// Callers keep their cost model and labels (costs, parents, search stamps);
// the engine owns the open set and the settle/expand loop:
//   - SearchFrontier<Entry, After> is a binary heap with exactly the
//     semantics of std::priority_queue<Entry, std::vector<Entry>, After>
//     (std::push_heap / std::pop_heap on a vector), so an owner that moves
//     from its own priority_queue keeps the same pop order even on ties.
//   - runBestFirstSearch pops entries while fewer than `maxSettled` entries
//     have been settled; visit(entry) returns Skip (stale entry, lazy
//     deletion), Expand (settle and call expand(entry, frontier)) or Stop
//     (settle and end, e.g. the goal was reached or a budget hit).
// Deterministic as long as After is deterministic; use a strict total order
// (cost, tie key, node id) for results that do not depend on push order.
enum class SearchStep : uint8_t { Skip, Expand, Stop };
struct SearchStats {
    size_t popped=0,settled=0;
    bool stopped=false;     // visit returned Stop
    bool exhausted=false;   // the frontier ran empty
};
template<class Entry,class After=std::greater<Entry>>
class SearchFrontier {
    std::vector<Entry> heap_;
    After after_;
public:
    SearchFrontier()=default;
    explicit SearchFrontier(After after):after_(std::move(after)){}
    void push(const Entry& e){heap_.push_back(e);std::push_heap(heap_.begin(),heap_.end(),after_);}
    Entry pop(){std::pop_heap(heap_.begin(),heap_.end(),after_);Entry e=heap_.back();heap_.pop_back();return e;}
    const Entry& top()const{return heap_.front();}
    bool empty()const{return heap_.empty();}
    size_t size()const{return heap_.size();}
    void clear(){heap_.clear();}
    void reserve(size_t n){heap_.reserve(n);}
    size_t capacity()const{return heap_.capacity();}
};
// Resumable form: keepGoing() is checked before every pop (e.g. "clusters
// still pending" for a frontier kept between calls).
template<class Entry,class After,class KeepGoing,class Visit,class Expand>
SearchStats runBestFirstSearchWhile(SearchFrontier<Entry,After>& open,KeepGoing&& keepGoing,Visit&& visit,Expand&& expand){
    SearchStats st;
    while(!open.empty()&&keepGoing()){
        const Entry e=open.pop();++st.popped;
        const SearchStep step=visit(e);
        if(step==SearchStep::Skip)continue;
        ++st.settled;
        if(step==SearchStep::Stop){st.stopped=true;return st;}
        expand(e,open);
    }
    st.exhausted=open.empty();
    return st;
}
template<class Entry,class After,class Visit,class Expand>
SearchStats runBestFirstSearch(SearchFrontier<Entry,After>& open,size_t maxSettled,Visit&& visit,Expand&& expand){
    SearchStats st;
    while(!open.empty()&&st.settled<maxSettled){
        const Entry e=open.pop();++st.popped;
        const SearchStep step=visit(e);
        if(step==SearchStep::Skip)continue;
        ++st.settled;
        if(step==SearchStep::Stop){st.stopped=true;return st;}
        expand(e,open);
    }
    st.exhausted=open.empty();
    return st;
}
template<class Entry,class After,class Visit,class Expand>
SearchStats runBestFirstSearch(SearchFrontier<Entry,After>& open,Visit&& visit,Expand&& expand){
    return runBestFirstSearch(open,std::numeric_limits<size_t>::max(),visit,expand);
}

// Multi-source integer Dijkstra over caller-defined edges: value[] holds the
// best known cost (initialise to `infinity`); seeds are (node, cost). relax(u,
// visit) calls visit(v, cost) for every edge u->v. Ties pop by node index.
template<class Index,class Relax>
void integerDijkstra(std::vector<uint32_t>& value,const std::vector<std::pair<Index,uint32_t>>& seeds,Relax&& relax,
                     uint32_t infinity=0xffffffffu){
    using QE=std::pair<uint32_t,Index>;
    SearchFrontier<QE> q;
    for(const auto& [cell,d]:seeds){
        if(size_t(cell)>=value.size())continue;
        if(d<value[size_t(cell)]){value[size_t(cell)]=d;q.push({d,cell});}
    }
    runBestFirstSearch(q,[&](const QE& e){return e.first==value[size_t(e.second)]?SearchStep::Expand:SearchStep::Skip;},
        [&](const QE& e,auto& open){
            const uint32_t d=e.first;
            relax(e.second,[&](Index v,uint32_t cost){
                if(size_t(v)>=value.size())return;
                const uint64_t nd=uint64_t(d)+cost;
                if(nd<value[size_t(v)]){value[size_t(v)]=uint32_t(std::min<uint64_t>(nd,uint64_t(infinity)-1));open.push({value[size_t(v)],v});}
            });
        });
}

} // namespace aiverse::spatial
