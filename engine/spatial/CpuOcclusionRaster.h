#pragma once
#include "HzbOcclusion.h"
#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace aiverse::spatial {

// CPU software occlusion (SPATIUM stage 42): rasterise occluder triangles
// into a conservative farthest-depth buffer, build an HZB with the halving
// convention, test boxes with hzbBoxHidden. Works without a GPU (server-side
// visibility, AI, low-end devices).
//
// Conservative by construction:
//  - a pixel is written only if all four of its corners are covered by the
//    occluder (union of its triangles), so partial coverage at silhouettes
//    never claims occlusion; occluders must not have sub-pixel holes;
//  - the written depth is the farthest vertex depth of the covering triangles;
//  - triangles touching the near plane or w<=eps are skipped (dropping an
//    occluder can only make more things visible).
// Clip space: GL convention (|xyz|<w), depth = z/w*0.5+0.5, 1 = far.
class CpuOcclusionRaster {
    uint32_t width_=0,height_=0;
    std::vector<float> depth_,corners_;
    struct V {double x,y,z;};
    static bool project(const std::array<float,16>& m,const std::array<float,3>& p,V& out){
        double q[4];
        for(int r=0;r<4;++r)q[r]=double(m[r])*p[0]+double(m[4+r])*p[1]+double(m[8+r])*p[2]+double(m[12+r]);
        if(!(q[3]>1e-5)||!std::isfinite(q[0])||!std::isfinite(q[1])||!std::isfinite(q[2]))return false;
        if(q[2]<=-q[3])return false; // at/behind the near plane
        out={q[0]/q[3],q[1]/q[3],q[2]/q[3]*0.5+0.5};
        return true;
    }
public:
    CpuOcclusionRaster(uint32_t w,uint32_t h):width_(w),height_(h),depth_(size_t(w)*h,1.f),corners_(size_t(w+1)*(h+1),-1.f){}
    uint32_t width()const{return width_;}
    uint32_t height()const{return height_;}
    const std::vector<float>& depth()const{return depth_;}
    void clear(){std::fill(depth_.begin(),depth_.end(),1.f);}
    // One occluder = one watertight-enough mesh (no sub-pixel holes).
    // positions: object-space vertices; indices: triangle list; m: column-
    // major clip-from-object. Coverage is sampled at pixel corners over the
    // union of this occluder's triangles (shared edges count for both), and a
    // pixel is written only if all four corners are covered, with the
    // farthest depth of the triangles covering them. Returns triangles used.
    size_t addOccluder(std::span<const std::array<float,3>> positions,std::span<const uint32_t> indices,
                       const std::array<float,16>& m){
        const uint32_t cw=width_+1,ch=height_+1;
        size_t drawn=0;
        int64_t bx0=cw,by0=ch,bx1=-1,by1=-1;
        for(size_t t=0;t+2<indices.size();t+=3){
            V v[3];bool ok=true;
            for(int k=0;k<3&&ok;++k){
                if(indices[t+k]>=positions.size()){ok=false;break;}
                ok=project(m,positions[indices[t+k]],v[k]);
            }
            if(!ok)continue;
            // Pixel space, y up (row 0 at NDC y=-1), matching the halving HZB.
            double px[3],py[3],zf=0;
            for(int k=0;k<3;++k){px[k]=(v[k].x*0.5+0.5)*width_;py[k]=(v[k].y*0.5+0.5)*height_;zf=std::max(zf,v[k].z);}
            if(zf>=1.0)continue;
            const double area=(px[1]-px[0])*(py[2]-py[0])-(px[2]-px[0])*(py[1]-py[0]);
            if(!(std::fabs(area)>1e-12))continue;
            const double sign=area>0?1:-1;
            auto edge=[&](int a,int b,double x,double y){return sign*((px[b]-px[a])*(y-py[a])-(py[b]-py[a])*(x-px[a]));};
            const double minX=std::min({px[0],px[1],px[2]}),maxX=std::max({px[0],px[1],px[2]});
            const double minY=std::min({py[0],py[1],py[2]}),maxY=std::max({py[0],py[1],py[2]});
            const int64_t x0=std::max<int64_t>(0,int64_t(std::ceil(minX))),x1=std::min<int64_t>(cw-1,int64_t(std::floor(maxX)));
            const int64_t y0=std::max<int64_t>(0,int64_t(std::ceil(minY))),y1=std::min<int64_t>(ch-1,int64_t(std::floor(maxY)));
            const float z=float(zf);
            for(int64_t y=y0;y<=y1;++y)for(int64_t x=x0;x<=x1;++x){
                const double cx=double(x),cy=double(y);
                if(edge(0,1,cx,cy)<0||edge(1,2,cx,cy)<0||edge(2,0,cx,cy)<0)continue;
                float& c=corners_[size_t(y)*cw+size_t(x)];
                c=std::max(c,z);
            }
            bx0=std::min(bx0,x0);by0=std::min(by0,y0);bx1=std::max(bx1,x1);by1=std::max(by1,y1);
            ++drawn;
        }
        for(int64_t y=std::max<int64_t>(by0,0);y<by1&&y<int64_t(height_);++y)
            for(int64_t x=std::max<int64_t>(bx0,0);x<bx1&&x<int64_t(width_);++x){
                const float c0=corners_[size_t(y)*cw+size_t(x)],c1=corners_[size_t(y)*cw+size_t(x+1)];
                const float c2=corners_[size_t(y+1)*cw+size_t(x)],c3=corners_[size_t(y+1)*cw+size_t(x+1)];
                if(c0<0||c1<0||c2<0||c3<0)continue;
                float& d=depth_[size_t(y)*width_+size_t(x)];
                d=std::min(d,std::max({c0,c1,c2,c3}));
            }
        for(int64_t y=std::max<int64_t>(by0,0);y<=by1;++y)
            std::fill_n(corners_.begin()+ptrdiff_t(size_t(y)*cw+size_t(bx0)),size_t(bx1-bx0+1),-1.f);
        return drawn;
    }
    HzbPyramid pyramid(uint32_t levels=kHzbMaxLevels)const{
        return buildHzbPyramid(depth_,width_,height_,HzbConvention::halving(),levels);
    }
};

} // namespace aiverse::spatial
