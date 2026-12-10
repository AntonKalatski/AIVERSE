#pragma once
#include <array>
#include <cstddef>

namespace aiverse::spatial {

// Bounded sorted candidate reduction. Caller owns metric, validity, identity
// and tie policies. Equal-ranked entries retain arrival order. Duplicates
// already retained are ignored; an evicted identity may be considered again.
// No allocation, no ECS dependency and no change to authoritative state.
template<class T,std::size_t Capacity>
class BoundedRanking {
public:
    explicit BoundedRanking(std::size_t limit):limit_(limit>Capacity?Capacity:limit){}
    template<class Before,class Same>
    void consider(const T& value,Before before,Same same){
        if(!limit_)return;
        for(std::size_t i=0;i<count_;++i)if(same(items_[i],value))return;
        std::size_t at=0;
        while(at<count_&&!before(value,items_[at]))++at;
        if(at>=limit_)return;
        if(count_<limit_)++count_;
        for(std::size_t i=count_-1;i>at;--i)items_[i]=items_[i-1];
        items_[at]=value;
    }
    const T* begin()const{return items_.data();}
    const T* end()const{return items_.data()+count_;}
    std::size_t size()const{return count_;}
private:
    static_assert(Capacity>0);
    std::array<T,Capacity> items_{};
    std::size_t limit_=0,count_=0;
};

} // namespace aiverse::spatial
