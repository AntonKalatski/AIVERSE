#include "engine/spatial/Bvh.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <tuple>
using namespace aiverse::lib::algorithms;

static void check(bool ok){if(!ok){std::cerr<<"SPATIUM water BVH visitor parity failure\n";std::exit(1);}}
template<size_t Width> static size_t parity(){
    using Tree=Bvh<2,uint64_t,Width>;
    using Entry=typename Tree::Entry;
    using Point=typename Tree::Point;
    using Bounds=typename Tree::Bounds;
    struct Payload {int priority=0,surface=0;};
    std::map<uint64_t,Payload> data;
    std::vector<Entry> rows;
    constexpr int64_t unit=65536;
    for(uint64_t i=0;i<257;++i){
        const uint64_t id=((1+i%3)<<32u)|i;
        const int64_t x=(int64_t(i%17)-8)*unit,z=(int64_t(i%13)-6)*unit;
        const int64_t e=int64_t(i%5+1)*unit;
        rows.push_back({id,{{x-e,z-e},{x+e,z+e}}});
        data.emplace(id,Payload{int(i%4),int(i%6)});
    }
    const auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
    rows.push_back({UINT64_MAX,{{lo,lo},{hi,hi}}});
    data.emplace(UINT64_MAX,Payload{-1,-1});
    std::reverse(rows.begin(),rows.end());
    Tree tree;
    tree.build(rows,4);
    size_t queries=0;
    auto verify=[&](Point p){
        std::vector<uint64_t> expected,sorted,visited;
        uint64_t reference=0,winner=0;
        auto consider=[&](uint64_t id,uint64_t& best){
            const auto v=data.at(id);
            if(!best||std::tuple{v.priority,v.surface,UINT64_MAX-id}>
                std::tuple{data.at(best).priority,data.at(best).surface,UINT64_MAX-best})
                best=id;
        };
        for(const auto& row:rows)
            if(row.bounds.min[0]<=p[0]&&p[0]<=row.bounds.max[0]&&
               row.bounds.min[1]<=p[1]&&p[1]<=row.bounds.max[1]){
                expected.push_back(row.id);consider(row.id,reference);
            }
        tree.visitPoint(p,[&](uint64_t id){visited.push_back(id);consider(id,winner);});
        tree.queryPoint(p,sorted);
        std::sort(visited.begin(),visited.end());std::sort(expected.begin(),expected.end());
        check(visited==expected&&sorted==expected&&winner==reference);
        std::vector<uint64_t> overlap;
        tree.visitOverlapping(Bounds{p,p},[&](uint64_t id){overlap.push_back(id);});
        std::sort(overlap.begin(),overlap.end());check(overlap==expected);
        ++queries;
    };
    for(int64_t x=-14;x<=14;++x)for(int64_t z=-14;z<=14;++z)
        verify({x*unit,z*unit});
    verify({lo,hi});verify({hi,lo});verify({unit-1,-unit+1});
    auto change=rows[1];change.bounds={{-unit,-unit},{unit,unit}};
    rows[1]=change;
    tree.refitChanged(std::span<const Entry>(&change,1));
    verify({0,0});verify({unit,unit});
    bool rejected=false;
    try{tree.visitOverlapping(Bounds{{1,0},{0,1}},[](uint64_t){});}
    catch(const std::invalid_argument&){rejected=true;}
    check(rejected);
    Tree empty;empty.build(std::span<const Entry>{});
    empty.visitPoint({0,0},[](uint64_t){check(false);});
    return queries;
}
int main(){
    const auto queries=parity<2>()+parity<4>()+parity<8>();
    std::cout<<"SPATIUM water BVH visitor parity PASS queries="<<queries<<"\n";
}
