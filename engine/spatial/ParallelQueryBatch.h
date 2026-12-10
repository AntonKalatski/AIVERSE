#pragma once
#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Deterministic parallel batch query. The caller supplies its own scheduler
// as parallelFor(chunkCount, fn(chunkIndex)) — SPATIUM owns no threads — and
// makeQuery() returning a per-chunk callable q(bounds, std::vector<Id>& out)
// (so indices that need scratch, e.g. SortedCellGrid, get one per chunk).
// Output is CSR (offsets.size()==queries.size()+1) and identical to a serial
// loop for any chunking or thread count.
template<class Bounds,class Id,class ParallelFor,class MakeQuery>
void parallelQueryBatch(std::span<const Bounds> queries,std::size_t grain,
                        std::vector<std::size_t>& offsets,std::vector<Id>& ids,
                        ParallelFor&& parallelFor,MakeQuery&& makeQuery){
    if(!grain)throw std::invalid_argument("invalid batch grain");
    const std::size_t chunks=(queries.size()+grain-1)/grain;
    std::vector<std::vector<Id>> results(queries.size());
    parallelFor(chunks,[&](std::size_t chunk){
        auto query=makeQuery();
        const std::size_t end=std::min(queries.size(),(chunk+1)*grain);
        for(std::size_t i=chunk*grain;i<end;++i)query(queries[i],results[i]);
    });
    offsets.assign(1,0);ids.clear();
    std::size_t total=0;
    for(const auto& r:results)total+=r.size();
    ids.reserve(total);
    for(const auto& r:results){ids.insert(ids.end(),r.begin(),r.end());offsets.push_back(ids.size());}
}

} // namespace aiverse::spatial
