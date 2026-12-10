#include "engine/spatial/SpatialPerformanceRouter.h"
#include "engine/spatial/GpuQuantizedBvhTypes.h"
#include <chrono>
#include <cstdlib>
#include <iostream>

using namespace aiverse::spatial;
using Clock=std::chrono::steady_clock;
static double micros(Clock::time_point start){
    return std::chrono::duration<double,std::micro>(Clock::now()-start).count();
}
static uint64_t digest(std::span<const uint32_t> ids){
    uint64_t h=1469598103934665603ull;
    for(auto id:ids){h^=id;h*=1099511628211ull;}
    return h;
}
int main(){
    constexpr uint32_t queryCount=32,repeats=5;
    std::cout<<"count,layout,flat_batch_us,compact_batch_us,compact_cold_build_us,node_bytes,entry_bytes,selected\n";
    for(uint32_t count:{1024u,16384u,65536u}){
        for(uint64_t layout:{1u,2u}){
            std::vector<GpuBounds> rows(count);
            uint32_t seed=1234567;
            auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
            for(auto& b:rows){
                for(size_t a=0;a<3;++a){
                    float x=float(random()%100000u)*.1f-5000.f;
                    if(layout==2)x=float(random()%100u)*.1f+float(random()%8u)*1000.f;
                    b.lo[a]=x;b.hi[a]=x+1.f;
                }
            }
            std::vector<GpuQueryParams> queries(queryCount);
            for(uint32_t q=0;q<queryCount;++q){
                auto& p=queries[q];p.info[0]=count;
                const float x=layout==1?float(int(q)-16)*300.f:float(q%8)*1000.f;
                p.box={{x,-100,-100,0},{x+250,250,250,0}};
                if(layout==2){p.box.lo[1]=p.box.lo[2]=0;p.box.hi[1]=p.box.hi[2]=250;}
            }
            std::vector<std::vector<uint32_t>> reference(queryCount);
            for(uint32_t q=0;q<queryCount;++q)
                for(uint32_t i=0;i<count;++i)
                    if(gpuQueryVisible(rows[i],queries[q]))reference[q].push_back(i);
            std::vector<double> flatTimes,treeTimes,buildTimes;
            SpatialCalibration calibration;
            SpatialWorkload workload{1,layout,count,0,queryCount,SpatialSemantics::FloatAabb,
                                     SpatialResidency::Cpu,SpatialResidency::Cpu,false};
            size_t nodeBytes=0,entryBytes=0;
            uint64_t checksum=1469598103934665603ull;
            for(uint32_t sample=0;sample<=repeats;++sample){
                auto start=Clock::now();
                const auto tree=buildGpuQuantizedBvh(rows,8,{64,16});
                const double build=micros(start);
                nodeBytes=tree.nodes.size()*sizeof(GpuQuantizedNode);
                entryBytes=tree.entries.size()*sizeof(GpuGridEntry);
                std::vector<std::vector<uint32_t>> flat(queryCount),compact(queryCount);
                start=Clock::now();
                for(uint32_t q=0;q<queryCount;++q){
                    for(uint32_t i=0;i<count;++i)
                        if(spatialVisibleSimd(rows[i],queries[q]))flat[q].push_back(i);
                }
                const double flatUs=micros(start);
                start=Clock::now();
                for(uint32_t q=0;q<queryCount;++q)queryQuantizedBvhCpu(tree,queries[q],compact[q]);
                const double treeUs=micros(start);
                if(flat!=reference||compact!=reference){
                    std::cerr<<"SPATIUM benchmark parity failure\n";return 1;
                }
                for(const auto& ids:compact){checksum^=digest(ids);checksum*=1099511628211ull;}
                if(!sample)continue;
                flatTimes.push_back(flatUs);treeTimes.push_back(treeUs);buildTimes.push_back(build);
                if(!calibration.record(workload,SpatialBackend::CpuPresentationFlat,
                    SpatialMeasurement::CpuWall,{0,0,flatUs,0,0,0,0},sample)||
                   !calibration.record(workload,SpatialBackend::CpuCompact,
                    SpatialMeasurement::CpuWall,{0,0,treeUs,0,0,0,build},sample))return 2;
            }
            // Isolated presentation decision with no finite memory/work cap.
            // Unknown peak allocation/work is represented by UINT64_MAX,
            // not by pretending the logical node/entry payload is peak usage.
            const std::array candidates{
                SpatialCandidate{SpatialBackend::CpuPresentationFlat,true,true,true,UINT64_MAX,0,UINT64_MAX},
                SpatialCandidate{SpatialBackend::CpuCompact,true,true,true,UINT64_MAX,0,UINT64_MAX}};
            SpatialRoutePolicy policy{};
            policy.fallback=SpatialBackend::CpuPresentationFlat;
            policy.maxCpuBytes=policy.maxWork=UINT64_MAX;
            policy.minDwell=0;
            const auto route=chooseSpatialRoute(workload,candidates,calibration,policy,
                SpatialBackend::CpuPresentationFlat,repeats,0);
            if(!route.valid())return 4;
            const auto selected=route.backend==SpatialBackend::CpuCompact?"compact":"flat";
            const auto median=[](std::vector<double>& v){std::sort(v.begin(),v.end());return v[v.size()/2];};
            std::cout<<count<<','<<layout<<','<<median(flatTimes)<<','<<median(treeTimes)<<','
                     <<median(buildTimes)<<','<<nodeBytes<<','<<entryBytes<<','<<selected<<" checksum="<<checksum<<'\n';
            if(!calibration.find(workload,SpatialBackend::CpuCompact,repeats,3,100))return 3;
        }
    }
    std::cout<<"SPATIUM CPU presentation benchmark parity PASS (logical buffers, not peak memory)\n";
}
