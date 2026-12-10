#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::spatial {

// Reusable flat (cell, id) membership list: push memberships, sort once,
// then visit one cell (ids ascending) or every run of equal cells in
// lexicographic cell order. The vector keeps its capacity across clear(),
// so per-substep solvers do not reallocate. Unlike SortedCellGrid this is a
// mutable scratch structure for float-keyed owners that compute their own
// integer cells (see floatCellCoord).
template<std::size_t N,class Id=std::size_t,class Coord=int>
class SortedCellEntries {
public:
    using Cell=std::array<Coord,N>;
    struct Entry {
        Cell cell{};
        Id id{};
        bool operator<(const Entry& b)const noexcept{
            if(cell!=b.cell)return cell<b.cell;
            return id<b.id;
        }
    };
    void clear()noexcept{entries_.clear();}
    void reserve(std::size_t n){entries_.reserve(n);}
    void push(const Cell& cell,Id id){entries_.push_back({cell,id});}
    void sort(){std::sort(entries_.begin(),entries_.end());}
    std::size_t size()const noexcept{return entries_.size();}
    bool empty()const noexcept{return entries_.empty();}
    std::size_t capacity()const noexcept{return entries_.capacity();}
    const Entry& operator[](std::size_t i)const noexcept{return entries_[i];}
    // Members of one cell after sort(), ids ascending. fn returns false to stop.
    template<class Fn>
    bool visitCell(const Cell& cell,Fn&& fn)const{
        auto it=std::lower_bound(entries_.begin(),entries_.end(),Entry{cell,Id{}},
            [](const Entry& a,const Entry& b){return a.cell<b.cell;});
        for(;it!=entries_.end()&&it->cell==cell;++it)if(!fn(it->id))return false;
        return true;
    }
    // fn(begin,end) for each run of equal cells, [begin,end) entry indices.
    // fn returns false to stop.
    template<class Fn>
    bool visitRuns(Fn&& fn)const{
        for(std::size_t begin=0;begin<entries_.size();){
            std::size_t end=begin+1;
            while(end<entries_.size()&&entries_[end].cell==entries_[begin].cell)++end;
            if(!fn(begin,end))return false;
            begin=end;
        }
        return true;
    }
private:
    std::vector<Entry> entries_;
};

// floor(p/size) as an integer cell when finite and |cell| <= limit.
template<class Coord=int>
inline bool floatCellCoord(float p,float size,float limit,Coord& out)noexcept{
    const float c=std::floor(p/size);
    if(!std::isfinite(c)||std::fabs(c)>limit)return false;
    out=Coord(c);return true;
}

} // namespace aiverse::spatial
