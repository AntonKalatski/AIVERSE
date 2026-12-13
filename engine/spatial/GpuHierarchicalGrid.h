#pragma once
#include "GpuComputeKernel.h"
#include "HierarchicalSpatial.h"
#include <map>

namespace aiverse::spatial {

// GPU twin of the multi-level hash grid query (HierarchicalSpatial::query,
// SPATIUM stage 47). packGpuHierarchicalGrid takes a snapshot: per level a
// table of occupied cells sorted by (z, y, x), each listing the entries that
// cover it; entries spanning more than kGpuHGridMaxEntryCells cells, the
// oversized fallback and levels coarser than 2^30 go to a scan list. One GPU
// thread per query box enumerates the query's cells on each level (binary
// search in the level table; wide queries scan the level's table instead) and
// reports an entry only from the cell holding the lower corner of the
// entry/query overlap, so every id is reported once. Rows hold ascending ids
// and equal HierarchicalSpatial::query bit for bit. 3D, int32 coordinates,
// uint32 ids (packing fails otherwise); rows hold the maxResults smallest
// ids (count is the full count).
inline constexpr uint32_t kGpuHGridMaxEntryCells=64;
inline constexpr uint32_t kGpuHGridMaxQueryCells=256;
struct alignas(16) GpuHGridLevel {
    std::array<int32_t,4> cmin{},cmax{};   // occupied cell bounds
    std::array<uint32_t,4> info{};          // cell size, first cell, cell count, 0
};
struct alignas(16) GpuHGridCell {
    std::array<int32_t,4> key{};            // cell x, y, z, 0
    std::array<uint32_t,4> info{};          // first cell-entry slot, count, 0, 0
};
struct alignas(16) GpuHGridEntry {
    std::array<int32_t,4> lo{},hi{};
    std::array<uint32_t,4> info{};          // id
};
static_assert(sizeof(GpuHGridLevel)==48&&sizeof(GpuHGridCell)==32&&sizeof(GpuHGridEntry)==48);
struct GpuHGridPacket {
    std::vector<GpuHGridLevel> levels;
    std::vector<GpuHGridCell> cells;
    std::vector<uint32_t> cellEntries;      // entry indices
    std::vector<GpuHGridEntry> entries;
    std::vector<uint32_t> scan;             // entry indices checked by every query
};
struct alignas(16) GpuHGridParams {
    std::array<uint32_t,4> info{};          // queries, max results, levels, scan count
};
struct GpuHGridBuffers {
    gfx::BufferHandle levels,cells,cellEntries,entries,scan,queries,rows;
};
inline int64_t gpuHGridFloor(int64_t v,int64_t size){return v>=0?v/size:(v+1)/size-1;}

template<class Id>
bool packGpuHierarchicalGrid(const lib::algorithms::HierarchicalSpatial<3,Id>& grid,GpuHGridPacket& out){
    out={};
    bool ok=true;
    using Key=std::array<int32_t,3>;   // z, y, x (sort order)
    std::map<std::size_t,std::pair<int64_t,std::map<Key,std::vector<uint32_t>>>> levels;
    grid.visitEntries([&](std::size_t level,int64_t size,const Id& id,const auto& b){
        if constexpr(sizeof(Id)>4){if(uint64_t(id)>0xffffffffull)ok=false;}
        GpuHGridEntry e;
        for(int a=0;a<3;++a){
            if(b.min[a]<INT32_MIN||b.max[a]>INT32_MAX)ok=false;
            e.lo[a]=int32_t(std::clamp<int64_t>(b.min[a],INT32_MIN,INT32_MAX));
            e.hi[a]=int32_t(std::clamp<int64_t>(b.max[a],INT32_MIN,INT32_MAX));
        }
        e.info={uint32_t(id),0,0,0};
        const uint32_t index=uint32_t(out.entries.size());
        out.entries.push_back(e);
        if(size<=0||size>(int64_t(1)<<30)){out.scan.push_back(index);return;}
        std::array<int64_t,3> lo{},hi{};uint64_t cells=1;
        for(int a=0;a<3;++a){
            lo[a]=gpuHGridFloor(e.lo[a],size);hi[a]=gpuHGridFloor(e.hi[a],size);
            cells*=uint64_t(hi[a]-lo[a]+1);
            if(cells>kGpuHGridMaxEntryCells)break;
        }
        if(cells>kGpuHGridMaxEntryCells){out.scan.push_back(index);return;}
        auto& table=levels[level];table.first=size;
        for(int64_t z=lo[2];z<=hi[2];++z)for(int64_t y=lo[1];y<=hi[1];++y)for(int64_t x=lo[0];x<=hi[0];++x)
            table.second[{int32_t(z),int32_t(y),int32_t(x)}].push_back(index);
    });
    for(const auto& [level,table]:levels){
        GpuHGridLevel L;
        L.cmin={INT32_MAX,INT32_MAX,INT32_MAX,0};L.cmax={INT32_MIN,INT32_MIN,INT32_MIN,0};
        L.info={uint32_t(table.first),uint32_t(out.cells.size()),uint32_t(table.second.size()),0};
        for(const auto& [key,list]:table.second){
            GpuHGridCell c;c.key={key[2],key[1],key[0],0};
            c.info={uint32_t(out.cellEntries.size()),uint32_t(list.size()),0,0};
            out.cellEntries.insert(out.cellEntries.end(),list.begin(),list.end());
            for(int a=0;a<3;++a){L.cmin[a]=std::min(L.cmin[a],c.key[a]);L.cmax[a]=std::max(L.cmax[a],c.key[a]);}
            out.cells.push_back(c);
        }
        out.levels.push_back(L);
    }
    return ok;
}

namespace gpu_hgrid_detail {
inline constexpr char kDecl[]=R"S(
struct HLevel { ivec4 cmin,cmax; uvec4 info; };
struct HCell { ivec4 key; uvec4 info; };
struct HEntry { ivec4 lo,hi; uvec4 info; };
struct QBox { ivec4 lo,hi; };
int hFloor(int v,int s){return v>=0?v/s:(v+1)/s-1;}
bool hOverlap(ivec4 alo,ivec4 ahi,ivec4 blo,ivec4 bhi){
    return !(ahi.x<blo.x||bhi.x<alo.x||ahi.y<blo.y||bhi.y<alo.y||ahi.z<blo.z||bhi.z<alo.z);
}
bool hKeyLess(ivec4 a,ivec4 b){
    if(a.z!=b.z)return a.z<b.z;
    if(a.y!=b.y)return a.y<b.y;
    return a.x<b.x;
}
)S";
// The cell walk is a macro body so GLSL and MSL share it without passing
// buffers as parameters.
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    QBox q=queries[i];
    uint cap=p.info.y,stride=cap+1u,row=i*stride;
    uint count=0u;
    for(uint l=0u;l<p.info.z;++l){
        HLevel L=levels[l];
        int s=int(L.info.x);
        ivec4 lo=ivec4(max(hFloor(q.lo.x,s),L.cmin.x),max(hFloor(q.lo.y,s),L.cmin.y),max(hFloor(q.lo.z,s),L.cmin.z),0);
        ivec4 hi=ivec4(min(hFloor(q.hi.x,s),L.cmax.x),min(hFloor(q.hi.y,s),L.cmax.y),min(hFloor(q.hi.z,s),L.cmax.z),0);
        if(lo.x>hi.x||lo.y>hi.y||lo.z>hi.z)continue;
        uint nx=uint(hi.x-lo.x)+1u,ny=uint(hi.y-lo.y)+1u,nz=uint(hi.z-lo.z)+1u;
        bool wide=nx>kMaxQueryCells||ny>kMaxQueryCells||nz>kMaxQueryCells||nx*ny*nz>kMaxQueryCells;
        uint total=wide?L.info.z:nx*ny*nz;
        for(uint t=0u;t<total;++t){
            uint ci=0xffffffffu;
            if(wide){
                ci=L.info.y+t;
                ivec4 k=cells[ci].key;
                if(k.x<lo.x||k.x>hi.x||k.y<lo.y||k.y>hi.y||k.z<lo.z||k.z>hi.z)continue;
            }else{
                ivec4 want=ivec4(lo.x+int(t%nx),lo.y+int((t/nx)%ny),lo.z+int(t/(nx*ny)),0);
                uint a=L.info.y,b=L.info.y+L.info.z;
                while(a<b){uint m=(a+b)/2u;if(hKeyLess(cells[m].key,want))a=m+1u;else b=m;}
                if(a>=L.info.y+L.info.z)continue;
                ivec4 k=cells[a].key;
                if(k.x!=want.x||k.y!=want.y||k.z!=want.z)continue;
                ci=a;
            }
            HCell c=cells[ci];
            for(uint j=c.info.x;j<c.info.x+c.info.y;++j){
                HEntry e=entries[cellEntries[j]];
                if(!hOverlap(e.lo,e.hi,q.lo,q.hi))continue;
                if(hFloor(max(q.lo.x,e.lo.x),s)!=c.key.x||hFloor(max(q.lo.y,e.lo.y),s)!=c.key.y||
                   hFloor(max(q.lo.z,e.lo.z),s)!=c.key.z)continue;
                {   // keep the cap smallest ids, ascending
                    uint id=e.info.x;uint kept=min(count,cap);
                    if(kept<cap||rows[row+kept]>id){
                        uint pos=row+(kept<cap?kept+1u:kept);
                        while(pos>row+1u&&rows[pos-1u]>id){rows[pos]=rows[pos-1u];--pos;}
                        rows[pos]=id;
                    }
                }
                ++count;
            }
        }
    }
    for(uint j=0u;j<p.info.w;++j){
        HEntry e=entries[scan[j]];
        if(!hOverlap(e.lo,e.hi,q.lo,q.hi))continue;
        {
            uint id=e.info.x;uint kept=min(count,cap);
            if(kept<cap||rows[row+kept]>id){
                uint pos=row+(kept<cap?kept+1u:kept);
                while(pos>row+1u&&rows[pos-1u]>id){rows[pos]=rows[pos-1u];--pos;}
                rows[pos]=id;
            }
        }
        ++count;
    }
    rows[row]=count;
)S";
inline std::string source(bool metal){
    const std::string decl=std::string("#define kMaxQueryCells ")+std::to_string(kGpuHGridMaxQueryCells)+"u\n"+kDecl;
    return gpuKernelSource(metal,{{"HLevel","levels"},{"HCell","cells"},{"uint","cellEntries"},{"HEntry","entries"},
                                  {"uint","scan"},{"QBox","queries"},{"uint","rows",false}},
                           "uvec4 info;",decl.c_str(),kBody);
}
} // namespace gpu_hgrid_detail

class GpuHierarchicalGrid {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,7);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_hgrid_detail::source(true),gpu_hgrid_detail::source(false),7}},"SPATIUM GPU multi-level grid");
    }
    // queries: int4 lo, int4 hi per box; rows: queries*(maxResults+1) uints.
    bool query(gfx::Device& d,const GpuHGridBuffers& b,const GpuHGridParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[1]>4096||
           !gpuBuffersDistinct({b.levels,b.cells,b.cellEntries,b.entries,b.scan,b.queries,b.rows}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.levels,size_t(p.info[2])*sizeof(GpuHGridLevel))||!bufferFits(d,b.scan,size_t(p.info[3])*4)||
           !bufferFits(d,b.queries,size_t(p.info[0])*32)||!bufferFits(d,b.rows,size_t(p.info[0])*(p.info[1]+1)*4))return false;
        return set_.encode(d,0,{b.levels,b.cells,b.cellEntries,b.entries,b.scan,b.queries,b.rows},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
