#pragma once
#include "engine/core/SearchFrontier.h"

namespace aiverse::nav {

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

} // namespace aiverse::nav
