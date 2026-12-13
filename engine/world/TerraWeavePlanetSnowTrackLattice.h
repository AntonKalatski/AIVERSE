#pragma once
// Sparse cell-centred relief on the existing spatial::CubeSphere basis. Integer
// half-grid nodes share the same incident bins on all face aliases.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>

namespace aiverse::terraweave {
constexpr int64_t planetTrackOne=65536;
constexpr int planetTrackMaxSide=1<<23;
constexpr uint32_t planetTrackMaxRaw=200*65536;
using PlanetTrackAxis=std::array<int,3>;
struct PlanetTrackFace {PlanetTrackAxis n,u,v;};
using PlanetTrackBasis=std::array<PlanetTrackFace,6>;
struct PlanetTrackKey {
    int face=0,x=0,y=0;
    bool operator==(const PlanetTrackKey&)const=default;
    bool operator<(const PlanetTrackKey& b)const noexcept{
        return std::tie(face,y,x)<std::tie(b.face,b.y,b.x);
    }
};
using PlanetTrackValues=std::map<PlanetTrackKey,uint32_t>;
// W,E,S,N in local chart axes; never assume the opposite face edge index.
using PlanetTrackMarks=std::map<PlanetTrackKey,std::array<bool,4>>;
inline int planetTrackSide(int faceSize,uint32_t scale)noexcept{
    return faceSize>0&&scale&&scale<=1024&&faceSize<=planetTrackMaxSide/int(scale)?faceSize*int(scale):0;
}
class PlanetTrackChart {
public:
    explicit PlanetTrackChart(PlanetTrackBasis basis):basis_(basis){
        const auto axis=[](const PlanetTrackAxis& a){
            int count=0;for(int x:a){if(x<-1||x>1)return false;count+=x!=0;}return count==1;
        };
        for(size_t f=0;f<basis_.size();++f){
            const auto& b=basis_[f];
            if(!axis(b.n)||!axis(b.u)||!axis(b.v)||dot(b.n,b.u)||dot(b.n,b.v)||dot(b.u,b.v))return;
            for(size_t g=0;g<f;++g)if(b.n==basis_[g].n)return;
        }
        valid_=true;
    }
    bool valid()const noexcept{return valid_;}
    // Coordinates i,j are in [0,2*side]. Odd coordinates denote bin
    // centres; even coordinates denote boundaries. At cube vertices the
    // incident count is three, not four and not an invented diagonal.
    template<class Visitor>
    bool incident(int side,int face,int i,int j,Visitor&& visit)const{
        if(!valid_||side<=0||side>planetTrackMaxSide||face<0||face>=6||
           i<0||j<0||i>2*side||j>2*side)return false;
        const auto& f=basis_[size_t(face)];PlanetTrackAxis p{};
        for(size_t k=0;k<3;++k)p[k]=f.n[k]*side+f.u[k]*(i-side)+f.v[k]*(j-side);
        for(int g=0;g<6;++g){
            const auto& h=basis_[size_t(g)];if(dot(p,h.n)!=side)continue;
            const int a=dot(p,h.u)+side,b=dot(p,h.v)+side;
            for(int y=(b-1)/2-(b==0);y<=b/2;++y)
                for(int x=(a-1)/2-(a==0);x<=a/2;++x)
                    if(x>=0&&y>=0&&x<side&&y<side)visit(PlanetTrackKey{g,x,y});
        }
        return true;
    }
    uint32_t node(const PlanetTrackValues& values,int side,int face,int i,int j)const{
        uint64_t sum=0,count=0;
        if(!incident(side,face,i,j,[&](PlanetTrackKey key){
            const auto it=values.find(key);if(it!=values.end())sum+=std::min(it->second,planetTrackMaxRaw);++count;
        })||!count)return 0;
        return uint32_t((sum+count/2)/count);
    }
    // aRaw,bRaw are exact Q16 coordinates in coarse face-cell units,
    // including the closed upper edge. Bilinear half-grid reconstruction
    // reproduces bin centres and shares both edge midpoints and corners.
    uint32_t sample(const PlanetTrackValues& values,int faceSize,uint32_t scale,
                    int face,int64_t aRaw,int64_t bRaw)const{
        const int side=planetTrackSide(faceSize,scale);
        if(!valid_||!side||face<0||face>=6||aRaw<0||bRaw<0||
           aRaw>int64_t(faceSize)*planetTrackOne||bRaw>int64_t(faceSize)*planetTrackOne||values.empty())return 0;
        const int64_t a=aRaw*scale*2,b=bRaw*scale*2;
        const int i=int(a/planetTrackOne),j=int(b/planetTrackOne);
        const int i1=std::min(i+1,2*side),j1=std::min(j+1,2*side);
        const uint64_t u=uint64_t(a%planetTrackOne),v=uint64_t(b%planetTrackOne),one=planetTrackOne;
        const uint64_t lo=node(values,side,face,i,j)*(one-u)+node(values,side,face,i1,j)*u;
        const uint64_t hi=node(values,side,face,i,j1)*(one-u)+node(values,side,face,i1,j1)*u;
        return uint32_t((lo*(one-v)+hi*v+one*one/2)/(one*one));
    }
    // Conservative support of the same interpolation: every incident
    // parent of a nonzero sample's four corners, including cube corners.
    // Means have a wider support than fine depressions. No observer input.
    std::optional<PlanetTrackMarks> plan(int faceSize,uint32_t scale,
            const PlanetTrackValues& depressions,const PlanetTrackValues& means,size_t cap=4096)const{
        if(!valid_||scale<2||!planetTrackSide(faceSize,scale)||!cap||cap>4096||
           depressions.size()>32768||means.size()>4096)return {};
        PlanetTrackMarks out;
        const auto mark=[&](const PlanetTrackValues& values,uint32_t factor){
            const int side=planetTrackSide(faceSize,factor);
            for(const auto& [key,depth]:values){
                if(!depth||depth>planetTrackMaxRaw||key.face<0||key.face>=6||key.x<0||key.y<0||key.x>=side||key.y>=side)return false;
                for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx){
                    if(!incident(side,key.face,2*(key.x+dx),2*(key.y+dy),[&](PlanetTrackKey k){
                        k.x/=int(factor);k.y/=int(factor);out.try_emplace(k);
                    })||out.size()>cap)return false;
                }
            }
            return true;
        };
        if(!mark(depressions,scale)||!mark(means,1))return {};
        for(auto& [key,edges]:out){
            const int x=2*key.x,y=2*key.y;
            const int i[4]={x,x+2,x+1,x+1},j[4]={y+1,y+1,y,y+2};
            for(size_t edge=0;edge<4;++edge){
                incident(faceSize,key.face,i[edge],j[edge],[&](PlanetTrackKey other){
                    if(other!=key&&out.contains(other))edges[edge]=true;
                });
            }
        }
        return out;
    }
private:
    static int dot(const PlanetTrackAxis& a,const PlanetTrackAxis& b)noexcept{
        return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
    }
    PlanetTrackBasis basis_{};bool valid_=false;
};
} // namespace aiverse::terraweave
