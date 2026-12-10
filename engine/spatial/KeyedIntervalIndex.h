#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::spatial {

// Static 2D AABB broad phase partitioned by an integer key: entries are
// sorted by (key, minX, index) and carry a running maximum of maxX within
// their key, so a query binary-searches the first entry whose prefix max
// reaches the query and stops at the first minX beyond it (a one-axis sweep,
// exact on both axes). Inclusive bounds; output in (minX, index) order.
// Entry needs minX, maxX, minZ, maxZ (double), index (size_t) and a
// writable prefixMaxX; KeyOf(entry) returns its uint64 key.
template<class Entry,class KeyOf>
class KeyedIntervalIndex {
    std::vector<Entry> entries_;
    bool valid_=true;
    static uint64_t key(const Entry& e){return KeyOf{}(e);}
public:
    // Non-finite or inverted bounds invalidate the whole index (query then
    // returns false so the caller can fall back to its exhaustive path).
    void rebuild(std::vector<Entry> entries){
        valid_=true;
        for(const auto& e:entries)
            if(!std::isfinite(e.minX)||!std::isfinite(e.maxX)||
               !std::isfinite(e.minZ)||!std::isfinite(e.maxZ)||
               e.minX>e.maxX||e.minZ>e.maxZ){valid_=false;break;}
        if(!valid_){entries_.clear();return;}
        std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){
            if(key(a)!=key(b))return key(a)<key(b);
            if(a.minX!=b.minX)return a.minX<b.minX;
            return a.index<b.index;
        });
        for(std::size_t i=0;i<entries.size();++i)
            entries[i].prefixMaxX=i&&key(entries[i-1])==key(entries[i])?
                std::max(entries[i-1].prefixMaxX,entries[i].maxX):entries[i].maxX;
        entries_=std::move(entries);
    }
    template<class Visit>
    bool query(uint64_t k,double minX,double maxX,double minZ,double maxZ,
               Visit&& visit,std::size_t& inspected)const{
        if(!valid_||!std::isfinite(minX)||!std::isfinite(maxX)||
           !std::isfinite(minZ)||!std::isfinite(maxZ)||minX>maxX||minZ>maxZ)return false;
        const auto first=std::lower_bound(entries_.begin(),entries_.end(),k,
            [](const Entry& e,uint64_t b){return key(e)<b;});
        const auto last=std::upper_bound(first,entries_.end(),k,
            [](uint64_t b,const Entry& e){return b<key(e);});
        auto it=std::lower_bound(first,last,minX,
            [](const Entry& e,double x){return e.prefixMaxX<x;});
        for(;it!=last&&it->minX<=maxX;++it){
            ++inspected;
            if(it->maxX>=minX&&it->minZ<=maxZ&&it->maxZ>=minZ)visit(it->index);
        }
        return true;
    }
    std::size_t size()const noexcept{return entries_.size();}
};

} // namespace aiverse::spatial
